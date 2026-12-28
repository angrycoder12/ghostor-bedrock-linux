#!/usr/bin/env python3
"""Install Ghostor for the current user. Does not launch or modify Minecraft."""
import argparse
import fcntl
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import uuid

from ghostor_linux import ROOT, verify_bundle, GhostorError

APP_ID = 'dev.ghostor.BedrockLinux'
PAYLOAD = (
    'launch-ghostor', 'ghostor', 'README.md', 'BUILDING.md',
    'assets/ghostor.svg', 'tools/ghostor_gui.py', 'tools/ghostor_linux.py',
    'tools/web_launcher.py', 'tools/web_views.py',
    'web/launcher.html', 'web/launcher.css', 'web/launcher.js',
    'web/hud.html', 'web/hud.css', 'web/hud.js',
    'tools/install-desktop.py', 'docs/CLIENT-GUIDE.md', 'docs/DESKTOP-GUI.md', 'docs/PORT-STATUS.md', 'docs/native-1.26.65.1/README.md',
    'dist/GhostorClient.dll', 'dist/GhostorWineInjector.exe',
    'dist/GhostorInjectionHost.exe', 'dist/ghostor-esp', 'dist/SHA256SUMS.txt',
)


def locations():
    data = Path(os.environ.get('XDG_DATA_HOME') or Path.home()/'.local/share').expanduser().resolve()
    return data/'ghostor-bedrock-linux', data/'applications'/f'{APP_ID}.desktop'


def desktop_quote(value):
    value = str(value)
    if any(c in value for c in '\n\r\x00'):
        raise GhostorError('Desktop shortcut paths cannot contain control characters.')
    value = value.replace('%', '%%')
    value = ''.join('\\'+c if c in '\\"`$' else c for c in value)
    return '"'+value.replace('\\', '\\\\')+'"'


def desktop_entry(app):
    executable = app/'current/launch-ghostor'
    icon = str(app/'current/assets/ghostor.svg').replace('\\', '\\\\')
    return f'''[Desktop Entry]
Type=Application
Version=1.0
Name=Ghostor Bedrock Linux
Comment=Load Ghostor into Minecraft with BedrockOnLinux
Exec={desktop_quote(executable)}
Icon={icon}
Terminal=false
Categories=Game;
Keywords=Minecraft;Bedrock;Ghostor;Injector;
StartupNotify=true
StartupWMClass={APP_ID}
Actions=Uninstall;

[Desktop Action Uninstall]
Name=Uninstall Ghostor Bedrock Linux
Exec={desktop_quote(executable)} --uninstall
'''


def atomic_write(path, contents):
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, temporary = tempfile.mkstemp(prefix='.'+path.name, dir=path.parent)
    try:
        with os.fdopen(fd, 'w') as stream:
            stream.write(contents)
        os.chmod(temporary, 0o644)
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)


def refresh_desktop(directory):
    command = shutil.which('update-desktop-database')
    if command:
        subprocess.run([command, str(directory)], stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL, timeout=15, check=False)


def install():
    if os.getuid() == 0:
        raise GhostorError('Run the installer as your normal desktop user, without sudo.')
    if importlib.util.find_spec('PyQt6') is None:
        raise GhostorError('Python PyQt6 is required. Install python-pyqt6 using your Linux package manager.')
    verify_bundle()
    app, desktop = locations()
    if app.is_symlink():
        raise GhostorError('The application folder is a symbolic link; refusing to replace it.')
    app.mkdir(parents=True, exist_ok=True)
    with (app/'.install.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        releases = app/'releases'
        releases.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='.stage-', dir=app) as stage_path:
            stage = Path(stage_path)
            for name in PAYLOAD:
                target = stage/name
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(ROOT/name, target)
            verify_bundle(stage)
            for name in ('launch-ghostor', 'ghostor', 'dist/ghostor-esp'):
                (stage/name).chmod(0o755)
            inventory = {name: hashlib.sha256((stage/name).read_bytes()).hexdigest() for name in PAYLOAD}
            (stage/'installed-files.json').write_text(json.dumps(inventory, indent=2)+'\n')
            release = releases/uuid.uuid4().hex
            os.replace(stage, release)
        # Keep older releases: an open launcher or game may still reference one.
        # The stable entry changes only when the entire new package is present.
        link = app/('.current-'+uuid.uuid4().hex)
        link.symlink_to(release.relative_to(app), target_is_directory=True)
        desktop_text = desktop_entry(app)
        try:
            atomic_write(desktop, desktop_text)
            os.replace(link, app/'current')
        finally:
            link.unlink(missing_ok=True)
        atomic_write(app/'install.json', json.dumps({'app_id': APP_ID, 'source': str(ROOT)}, indent=2)+'\n')
    refresh_desktop(desktop.parent)
    print(f'Installed Ghostor Bedrock Linux.\nApplication: {app}\nMenu shortcut: {desktop}\nOpen it from your application menu.')


def uninstall():
    app, desktop = locations()
    marker = app/'install.json'
    if not marker.is_file() or json.loads(marker.read_text()).get('app_id') != APP_ID or app.is_symlink():
        raise GhostorError('No recognized Ghostor Bedrock Linux installation was found.')
    with (app/'.install.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        # Only remove our own registration. Retain logs and unknown/user-added files.
        if desktop.is_file() and desktop.read_text() == desktop_entry(app):
            desktop.unlink()
        current = app/'current'
        if current.is_symlink():
            current.unlink()
        for release in (app/'releases').iterdir():
            manifest = release/'installed-files.json'
            if release.is_symlink() or not release.is_dir() or not manifest.is_file():
                continue
            inventory = json.loads(manifest.read_text())
            # Use our fixed allowlist, never paths supplied by an edited manifest.
            for name in PAYLOAD:
                path = release/name
                if (path.is_file() and not path.is_symlink() and path.resolve().is_relative_to(release.resolve())
                        and hashlib.sha256(path.read_bytes()).hexdigest() == inventory.get(name)):
                    path.unlink()
            manifest.unlink()
            for directory in sorted((p for p in release.rglob('*') if p.is_dir() and not p.is_symlink()),
                                    key=lambda p: len(p.parts), reverse=True):
                try: directory.rmdir()
                except OSError: pass
            try: release.rmdir()
            except OSError: pass
        marker.unlink()
    refresh_desktop(desktop.parent)
    print(f'Ghostor Bedrock Linux was uninstalled.\nLogs and modified files, if any, remain in {app}.\nMinecraft and the source projects were not changed.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--uninstall', action='store_true')
    args = parser.parse_args()
    try:
        uninstall() if args.uninstall else install()
    except (OSError, ValueError, GhostorError, subprocess.SubprocessError) as error:
        print(f'Installation failed: {error}')
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
