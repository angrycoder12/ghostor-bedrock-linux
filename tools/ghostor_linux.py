#!/usr/bin/env python3
"""Ghostor's Linux entry point. Uses only the Python standard library."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import select
import struct
import subprocess
import sys
import tempfile
from contextlib import contextmanager, nullcontext
import time

ROOT = Path(__file__).resolve().parent.parent
NATIVE = (0x6A8378BA, 0x12888000)
MENU_ONLY = (0x6AFA31EC, 0x1383E000)
INPUT_HUD = (0x6B1C57C1, 0x149EE000)
ARROW_FEATURES = 'AutoSprint, ArrayList, ArmorHUD, Speedometer and Triggerbot. Experimental modules include Freecam, Xray, 3D PlayerESP, Airjump, EntityReach, BlockReach, Ghost Hand, night-vision Fullbright and Criticals.'
FEATURES = {
    NATIVE: 'Legacy modules are unverified under Wine.',
    MENU_ONLY: ARROW_FEATURES,
    INPUT_HUD: ARROW_FEATURES,
}


class GhostorError(Exception):
    pass


def installation_root(override=None, env=None, home=None):
    env = os.environ if env is None else env
    home = Path.home() if home is None else Path(home)
    if override or env.get('BOL_HOME', '').strip():
        return Path(override or env['BOL_HOME']).expanduser().resolve()
    config = Path(env.get('XDG_CONFIG_HOME') or home / '.config')
    for pointer in dict.fromkeys([config/'bedrock-on-linux/install_location', home/'.config/bedrock-on-linux/install_location']):
        if pointer.is_file():
            value = pointer.read_text().strip()
            if value:
                return Path(value).expanduser().resolve()
    return Path(env.get('XDG_DATA_HOME') or home/'.local/share')/'bedrock-on-linux'


def pe_identity(path):
    with Path(path).open('rb') as stream:
        dos = stream.read(64)
        if len(dos) != 64 or dos[:2] != b'MZ':
            raise GhostorError(f'Invalid DOS header: {path}')
        offset, = struct.unpack_from('<I', dos, 60)
        if not 64 <= offset <= 0x100000:
            raise GhostorError('Invalid PE header offset')
        stream.seek(offset)
        nt = stream.read(264)
    if len(nt) != 264 or nt[:4] != b'PE\0\0' or struct.unpack_from('<H', nt, 4)[0] != 0x8664:
        raise GhostorError('Expected an x64 Windows executable')
    if struct.unpack_from('<H', nt, 20)[0] != 240 or struct.unpack_from('<H', nt, 24)[0] != 0x20B:
        raise GhostorError('Invalid x64 optional header')
    timestamp, = struct.unpack_from('<I', nt, 8)
    image_size, headers = struct.unpack_from('<II', nt, 80)
    if not offset+264 <= headers <= image_size:
        raise GhostorError('Invalid PE image/header bounds')
    return timestamp, image_size


def runtime(args):
    data = installation_root(args.data_dir)
    try:
        settings = json.loads((data/'settings.json').read_text())
    except (OSError, ValueError) as error:
        raise GhostorError(f'Cannot read BedrockOnLinux settings at {data}: {error}') from error
    if not isinstance(settings, dict):
        raise GhostorError('BedrockOnLinux settings.json must contain an object.')
    for key in ('proton', 'game_dir'):
        value = settings.get(key)
        if value is not None and not isinstance(value, str):
            raise GhostorError(f'BedrockOnLinux setting {key!r} must be a path string.')
    engine = Path(args.engine or settings.get('proton') or data/'proton/GDK-Proton-xuser').expanduser().resolve()
    prefix = Path(args.prefix or os.environ.get('BOL_WINEPREFIX') or data/'compatdata/pfx').expanduser().resolve()
    game = Path(settings.get('game_dir') or data/'content').expanduser().resolve()/'Minecraft.Windows.exe'
    wine = engine/'files/bin/wine'
    if platform.machine() not in ('x86_64', 'amd64'):
        raise GhostorError('This Ghostor package currently supports x86-64 Linux only.')
    if not wine.is_file() or not os.access(wine, os.X_OK):
        raise GhostorError(f'BedrockOnLinux Wine runtime missing: {wine}')
    if not (prefix/'system.reg').is_file():
        raise GhostorError(f'BedrockOnLinux Wine prefix is not initialized: {prefix}')
    if not game.is_file():
        raise GhostorError(f'Minecraft executable missing: {game}')
    return data, engine, prefix, game, wine


def minecraft_image(cmdline):
    """Recognize the program Wine is running, even with a packed Windows argv[0]."""
    # start.exe /wait /unix <game> lives as long as the game and uses the
    # same Wine loader and prefix. Its later arguments are never its image.
    first = cmdline.partition(b'\0')[0].strip()
    if first.startswith(b'"'):
        image, closing, suffix = first[1:].partition(b'"')
        if not closing or (suffix and not suffix[:1].isspace()):
            return False
    else:
        # An unquoted Windows path may contain spaces. End at the first
        # executable boundary, before any options or additional .exe paths.
        boundary = re.search(rb'\.exe(?=\s|$)', first, re.IGNORECASE)
        if not boundary:
            return False
        image = first[:boundary.end()]
    return image.replace(b'\\', b'/').rsplit(b'/', 1)[-1].lower() == b'minecraft.windows.exe'


def game_processes(prefix, proc=Path('/proc')):
    matches = []
    prefix = prefix.resolve()
    for directory in proc.iterdir():
        if not directory.name.isdigit():
            continue
        try:
            if directory.stat().st_uid != os.getuid():
                continue
            # umu/pressure-vessel wrappers also carry the game as an argument.
            # Only a Wine host can be the actual Windows process.
            executable = (directory/'exe').resolve(strict=True).name
            if executable not in ('wine', 'wine64', 'wine-preloader', 'wine64-preloader'):
                continue
            if not minecraft_image((directory/'cmdline').read_bytes()):
                continue
            environment = dict(item.split(b'=', 1) for item in (directory/'environ').read_bytes().split(b'\0') if b'=' in item)
            value = environment.get(b'WINEPREFIX')
            if value and Path(os.fsdecode(value)).resolve() == prefix:
                # Carry only runtime synchronization options, never auth values.
                sync = {os.fsdecode(k): os.fsdecode(v) for k, v in environment.items()
                        if k in (b'WINEESYNC', b'WINEFSYNC', b'WINENTSYNC')}
                matches.append((int(directory.name), sync))
        except (OSError, ValueError):
            continue
    return matches


def engine_environment(engine, prefix, sync=None):
    env = dict(os.environ)
    for key in ('WINELOADER', 'WINESERVER', 'WINEDLLPATH', 'WINEARCH', 'WINEDLLOVERRIDES'):
        env.pop(key, None)
    lib_dirs = [engine/'files/lib'/name for name in ('x86_64-linux-gnu', 'aarch64-linux-gnu', 'i386-linux-gnu')]
    env['LD_LIBRARY_PATH'] = ':'.join(map(str, lib_dirs)) + (':' + env['LD_LIBRARY_PATH'] if env.get('LD_LIBRARY_PATH') else '')
    env.update(WINEPREFIX=str(prefix), WINEDEBUG='-all', WINEESYNC='1', WINEFSYNC='1')
    if sync:
        env.update(sync)
    env['PATH'] = str(engine/'files/bin')+os.pathsep+env.get('PATH', '')
    return env


def verify_bundle(root=None):
    root = ROOT if root is None else Path(root)
    names = {'GhostorClient.dll', 'GhostorWineInjector.exe', 'GhostorInjectionHost.exe', 'ghostor-esp'}
    try:
        manifest = (ROOT/'dist/SHA256SUMS.txt').read_bytes()
        if root != ROOT and (root/'dist/SHA256SUMS.txt').read_bytes() != manifest:
            raise GhostorError('Staged package has a different checksum manifest. Reinstall from a complete build.')
        rows = manifest.decode('ascii').splitlines()
        hashes = dict((name, digest) for digest, name in (row.split() for row in rows))
        for name in names:
            if hashlib.sha256((root/'dist'/name).read_bytes()).hexdigest() != hashes.get(name):
                raise GhostorError(f'Bundle checksum mismatch: {name}. Rebuild the package.')
    except (OSError, ValueError) as error:
        raise GhostorError('Missing or malformed bundle. Run tools/build-bedrock-linux.sh first.') from error


def desktop_status(args):
    """Read-only status for the GUI. Never starts Wine or attaches to the game."""
    result = {'state': 'error', 'title': 'Setup needs attention', 'session': '', 'version': '—'}
    try:
        _, _, prefix, game, _ = runtime(args)
        result.update(version=game.parent.name, game=str(game), prefix=str(prefix))
        verify_bundle()
        layout = pe_identity(game)
        result['features'] = FEATURES.get(layout, '')
        if layout not in FEATURES:
            result.update(state='unsupported', title='Minecraft version not supported',
                          detail='This client needs a compatible Minecraft build. Injection is disabled.')
        else:
            matches = game_processes(prefix)
            if not matches:
                result.update(state='not_running', title='Waiting for Minecraft',
                              detail='Start Minecraft through BedrockOnLinux and leave it at the main menu.')
            elif len(matches) != 1:
                pids = ', '.join(str(pid) for pid, _ in sorted(matches))
                result.update(state='multiple', title='More than one game is open',
                              detail=f'Minecraft process IDs: {pids}. Close extra sessions, then refresh.')
            else:
                pid = matches[0][0]
                # PID plus kernel start time distinguishes a new game even if a PID is reused.
                stat = Path(f'/proc/{pid}/stat').read_text().rsplit(')', 1)[1].split()
                result['session'] = f'{pid}:{stat[19]}'
                mappings = Path(f'/proc/{pid}/maps').read_text().lower()
                if 'ghostorclient.dll' in mappings:
                    result.update(state='loaded', title='Client already loaded',
                                  detail='Enter a world and use the arrow keys. Restart Minecraft before loading a new build.')
                else:
                    result.update(state='ready', title='Minecraft is ready',
                                  detail='Leave the game at the main menu, then click Inject client.')
    except (GhostorError, OSError, ValueError, IndexError) as error:
        result['detail'] = str(error)
    print(json.dumps(result))
    return 0


def report(args):
    data, engine, prefix, game, wine = runtime(args)
    stamp, size = pe_identity(game)
    mode = FEATURES.get((stamp, size), 'UNSUPPORTED — injection refused')
    processes = game_processes(prefix)
    verify_bundle()
    for pid, _ in processes:
        try:
            mappings = Path(f'/proc/{pid}/maps').read_text()
            drivers = [name for name in ('winex11', 'winewayland') if name in mappings]
            print(f'Wine display driver for PID {pid}: {", ".join(drivers) or "unknown"}')
        except OSError:
            pass
    print(f'BedrockOnLinux: {data}\nWine: {wine}\nPrefix: {prefix}\nGame: {game}\nPE layout: {stamp:08x} / {size:08x}\nCompatibility: {mode}\nRunning game Linux PIDs: {", ".join(str(p) for p, _ in processes) or "none"}\nBundle checksums: OK')
    print(f'Client logs: {prefix}/drive_c/users/<Wine user>/AppData/Local/GhostorClient/framework.log')
    return 0 if (stamp, size) in FEATURES else 2


# Match EspFrame.hpp. The sparse mapping reserves room for all entity slots.
ESP_FRAME_BYTES = 4096 + (1 << 18) * 12 * 16 + 32768


def start_canvas(pid, stream, log):
    # The helper receives two descriptors, for screen-space drawing commands
    # and for notification when this particular game process exits.
    if not hasattr(os, 'pidfd_open'):
        raise OSError('Python lacks pidfd support.')
    lifetime = os.pidfd_open(pid)
    try:
        process = subprocess.Popen(
            [str(ROOT/'dist/ghostor-esp'), str(stream.fileno()), str(lifetime)],
            pass_fds=(stream.fileno(), lifetime), start_new_session=True,
            stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=log)
    finally:
        os.close(lifetime)
    with process.stdout as ready:
        if select.select([ready], [], [], 3)[0] and ready.read(1) == b'1':
            return process
    process.terminate()
    process.wait()
    raise OSError('Canvas did not report a usable transparent X11 visual.')


@contextmanager
def playeresp_canvas(pid, directory, *, web_hud=False):
    path = directory/'playeresp-v2.frame'
    # Serialize publication until the DLL has opened this particular inode.
    # An already running session keeps its own unlinked mapping.
    with (directory/'.playeresp.lock').open('a') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError as error:
            raise GhostorError('Ghostor is already starting. Wait for initialization to finish.') from error
        path.unlink(missing_ok=True)
        with (directory/'playeresp.log').open('w', buffering=1) as log, \
                tempfile.NamedTemporaryFile(dir=directory, delete=False) as stream:
            process = None
            connected = False
            try:
                try:
                    stream.truncate(ESP_FRAME_BYTES)
                    process = start_canvas(pid, stream, log)
                    os.replace(stream.name, path)
                except OSError as error:
                    print(f'PlayerESP unavailable: {error}', file=log, flush=True)
                    print('PlayerESP unavailable. See logs/playeresp.log. Other modules can still load.')
                yield
                if process is not None:
                    sequence = os.pread(stream.fileno(), 4, 0)
                    connected = process.poll() is None and len(sequence) == 4 and sequence != bytes(4)
                    if connected:
                        print('PlayerESP canvas connected to the Wine HUD.', file=log)
                        if web_hud and not os.environ.get('GHOSTOR_NATIVE_HUD'):
                            try:
                                lifetime = os.pidfd_open(pid)
                                try:
                                    subprocess.Popen(['/usr/bin/python3', str(ROOT/'tools/web_views.py'),
                                                      str(stream.fileno()), str(lifetime)],
                                                     pass_fds=(stream.fileno(), lifetime),
                                                     env=dict(os.environ, GDK_BACKEND='x11', GDK_SCALE='1'),
                                                     start_new_session=True, stdin=subprocess.DEVNULL,
                                                     stdout=log, stderr=log)
                                finally:
                                    os.close(lifetime)
                            except OSError as error:
                                print(f'Using Wine HUD: {error}', file=log)
                    else:
                        print('No connection from the Wine HUD.', file=log)
                        print('PlayerESP did not connect. See logs/playeresp.log.')
            finally:
                Path(stream.name).unlink(missing_ok=True)
                path.unlink(missing_ok=True)
                if process is not None and not connected:
                    process.terminate()
                    process.wait()


def inject(args):
    data, engine, prefix, game, wine = runtime(args)
    verify_bundle()
    layout = pe_identity(game)
    if layout not in FEATURES:
        raise GhostorError('This Minecraft executable is unsupported; run ./ghostor doctor.')
    matches = game_processes(prefix)
    if len(matches) != 1:
        raise GhostorError('Leave exactly one Minecraft session at the main menu in BedrockOnLinux before injecting.')
    z_drive = prefix/'dosdevices/z:'
    if not z_drive.exists() or z_drive.resolve() != Path('/'):
        raise GhostorError('The Wine Z: drive must map to / so the bundled DLL path is accessible.')
    env = engine_environment(engine, prefix, matches[0][1])
    log_dir = ROOT/'logs'; log_dir.mkdir(exist_ok=True)
    try:
        with playeresp_canvas(matches[0][0], log_dir, web_hud=True) if layout != NATIVE else nullcontext():
            result = subprocess.run([str(wine), str(ROOT/'dist/GhostorWineInjector.exe')], env=env,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=45)
    except subprocess.TimeoutExpired as error:
        output = error.stdout or ''
        if isinstance(output, bytes):
            output = output.decode('utf-8', errors='replace')
        (log_dir/'injector.log').write_text(output+'\nWine helper timed out.\n')
        raise GhostorError('Wine helper timed out. Restart Minecraft before trying again.') from error
    (log_dir/'injector.log').write_text(result.stdout)
    print(result.stdout, end='')
    if result.returncode:
        return result.returncode
    # Mapping and initialization can precede a crash; observe after readiness.
    for _ in range(30):
        if not any(pid == matches[0][0] for pid, _ in game_processes(prefix)):
            raise GhostorError('Minecraft exited shortly after injection. See logs/injector.log and the client log.')
        time.sleep(.1)
    print('Minecraft remained running after client initialization.')
    return 0


@contextmanager
def isolated_test_prefix(root=ROOT):
    # Each run owns its wineserver. Never share or reuse the game/test prefix.
    parent = root/'build/test-prefixes'
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='wine-', dir=parent) as name:
        yield Path(name).resolve()


def self_test(args):
    _, engine, game_prefix, _, wine = runtime(args)
    verify_bundle()
    with isolated_test_prefix() as prefix:
        if prefix == game_prefix:
            raise GhostorError('Refusing to run self-tests in the game prefix.')
        env = engine_environment(engine, prefix)
        try:
            result = subprocess.run([str(wine), str(ROOT/'dist/GhostorWineInjector.exe'), '--self-test'], env=env, timeout=100)
            if result.returncode:
                return result.returncode
            return subprocess.run(['ctest', '--test-dir', str(ROOT/'build/wine'), '--output-on-failure', '--timeout', '45'], env=env, timeout=240).returncode
        finally:
            subprocess.run([str(engine/'files/bin/wineserver'), '-k'], env=env, timeout=10, check=False)
            subprocess.run([str(engine/'files/bin/wineserver'), '-w'], env=env, timeout=10, check=False)


def preview(args):
    _, engine, prefix, _, wine = runtime(args)
    executable = ROOT/'build/wine/GhostorMenuPreview.exe'
    if not executable.is_file():
        raise GhostorError('Build the project before running the rendering preview.')
    return subprocess.run([str(wine),str(executable)],env=engine_environment(engine,prefix),timeout=90).returncode


def main(argv=None):
    parser = argparse.ArgumentParser(description='Ghostor for BedrockOnLinux. Start Minecraft normally, then run ./ghostor inject.')
    parser.add_argument('--data-dir', help='BedrockOnLinux data directory (also BOL_HOME)')
    parser.add_argument('--engine', help='Override the BedrockOnLinux Proton directory')
    parser.add_argument('--prefix', help='Override its Wine prefix (also BOL_WINEPREFIX)')
    parser.add_argument('command', choices=['doctor', 'inject', 'self-test', 'preview', 'status'], nargs='?', default='doctor')
    args = parser.parse_args(argv)
    try:
        return {'doctor': report, 'inject': inject, 'self-test': self_test, 'preview': preview, 'status': desktop_status}[args.command](args)
    except (GhostorError, OSError, subprocess.TimeoutExpired) as error:
        print(f'Ghostor: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
