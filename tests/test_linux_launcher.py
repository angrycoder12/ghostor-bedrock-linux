import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('ghostor_linux', Path(__file__).resolve().parents[1]/'tools/ghostor_linux.py')
ghostor = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ghostor)

class LauncherTests(unittest.TestCase):
    def test_relocation_and_override(self):
        with tempfile.TemporaryDirectory() as temp:
            home = Path(temp)
            pointer = home/'.config/bedrock-on-linux/install_location'
            pointer.parent.mkdir(parents=True)
            pointer.write_text('/relocated games/bedrock\n')
            self.assertEqual(ghostor.installation_root(env={}, home=home), Path('/relocated games/bedrock'))
            self.assertEqual(ghostor.installation_root(env={'BOL_HOME':'/env games'}, home=home), Path('/env games'))
            self.assertEqual(ghostor.installation_root('/explicit', env={'BOL_HOME':'/env'}, home=home), Path('/explicit'))

    def test_pe_validation(self):
        with tempfile.TemporaryDirectory() as temp:
            exe = Path(temp)/'Minecraft.Windows.exe'
            data = bytearray(1024); data[:2]=b'MZ';struct.pack_into('<I',data,60,128)
            data[128:132]=b'PE\0\0';struct.pack_into('<H',data,132,0x8664)
            struct.pack_into('<I',data,136,ghostor.MENU_ONLY[0]);struct.pack_into('<H',data,148,240)
            struct.pack_into('<H',data,152,0x20B);struct.pack_into('<II',data,208,ghostor.MENU_ONLY[1],1024)
            exe.write_bytes(data)
            self.assertEqual(ghostor.pe_identity(exe), ghostor.MENU_ONLY)
            struct.pack_into('<I',data,60,0xffffffff);exe.write_bytes(data)
            with self.assertRaises(ghostor.GhostorError): ghostor.pe_identity(exe)
            exe.write_bytes(b'MZ')
            with self.assertRaises(ghostor.GhostorError): ghostor.pe_identity(exe)

    def test_process_matching_is_prefix_scoped(self):
        with tempfile.TemporaryDirectory() as temp:
            proc=Path(temp); prefix=proc/'prefix with spaces'
            binary=proc/'wine-preloader';binary.touch()
            wrapper=proc/'python';wrapper.touch()
            for pid, cmd, pfx in [(11,b'Z:\\game\\Minecraft.Windows.exe',prefix),(12,b'/game/Minecraft.Windows.exe',proc/'other'),(13,b'echo\0Minecraft.Windows.exe.backup',prefix),(14,b'python\0/game/Minecraft.Windows.exe',prefix)]:
                directory=proc/str(pid);directory.mkdir()
                (directory/'exe').symlink_to(wrapper if pid==14 else binary)
                (directory/'cmdline').write_bytes(cmd+b'\0')
                (directory/'environ').write_bytes(b'WINEPREFIX='+str(pfx).encode()+b'\0WINEESYNC=0\0PRIVATE_TOKEN=secret\0')
            self.assertEqual(ghostor.game_processes(prefix,proc), [(11,{'WINEESYNC':'0'})])

    def test_wine_waiter_does_not_create_an_extra_session(self):
        with tempfile.TemporaryDirectory() as temp:
            proc = Path(temp)
            prefix = proc/'prefix'
            loader = proc/'wine'
            loader.touch()
            game = b'/Games/Bedrock Release/Minecraft.Windows.exe'
            start = b'C:\\windows\\system32\\start.exe'

            def host(pid, *argv):
                directory = proc/str(pid)
                directory.mkdir()
                (directory/'exe').symlink_to(loader)
                (directory/'cmdline').write_bytes(b'\0'.join(argv)+b'\0')
                (directory/'environ').write_bytes(b'WINEPREFIX='+str(prefix).encode()+b'\0')

            host(201, start, b'/wait', b'/unix', game)
            host(202, b'"'+start+b'" /wait /unix "'+game+b'"')
            host(203, b'C:\\windows\\system32\\cmd.exe /c '+game)
            self.assertEqual(ghostor.game_processes(prefix, proc), [])
            host(204, b'"Z:\\Games\\Bedrock Release\\Minecraft.Windows.exe" -windowed')
            self.assertEqual(ghostor.game_processes(prefix, proc), [(204, {})])
            host(205, game, b'-windowed')
            self.assertCountEqual(ghostor.game_processes(prefix, proc), [(204, {}), (205, {})])

    def test_environment_uses_matching_engine(self):
        env=ghostor.engine_environment(Path('/engine path'),Path('/isolated prefix'),{'WINEESYNC':'0'})
        self.assertEqual(env['WINEPREFIX'],'/isolated prefix')
        self.assertEqual(env['WINEESYNC'],'0')
        self.assertTrue(env['LD_LIBRARY_PATH'].startswith('/engine path/files/lib/x86_64-linux-gnu'))


class FailureHandlingTests(unittest.TestCase):
    def test_settings_types_report_errors(self):
        from argparse import Namespace
        with tempfile.TemporaryDirectory() as temp:
            data=Path(temp)
            args=Namespace(data_dir=str(data),engine=None,prefix=None)
            for contents in ('[]','null','{"proton":42}','{"game_dir":[]}'):
                (data/'settings.json').write_text(contents)
                with self.assertRaises(ghostor.GhostorError): ghostor.runtime(args)

    def test_test_runs_have_separate_prefixes(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp)
            with ghostor.isolated_test_prefix(root) as first:
                with ghostor.isolated_test_prefix(root) as second:
                    self.assertNotEqual(first,second)
                    self.assertTrue(first.is_dir() and second.is_dir())
                self.assertTrue(first.is_dir())
                self.assertFalse(second.exists())
            self.assertFalse(first.exists())

    def test_canvas_is_private_and_unlinked_after_connection(self):
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as temp, patch.object(ghostor, 'start_canvas') as start:
            folder = Path(temp)
            frame = folder/'playeresp-v2.frame'
            canvas = start.return_value
            canvas.poll.return_value = None
            with ghostor.playeresp_canvas(1, folder):
                self.assertEqual(frame.stat().st_size, ghostor.ESP_FRAME_BYTES)
                self.assertEqual(frame.stat().st_mode & 0o077, 0)
                with self.assertRaises(ghostor.GhostorError):
                    with ghostor.playeresp_canvas(1, folder):
                        self.fail('Two simultaneous publishers')
                with frame.open('r+b') as f:
                    f.write(struct.pack('<I', 2))
            self.assertFalse(frame.exists())
            canvas.terminate.assert_not_called()

    def test_canvas_ends_if_client_never_connects(self):
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as temp, patch.object(ghostor, 'start_canvas') as start:
            folder = Path(temp)
            start.return_value.poll.return_value = None
            with ghostor.playeresp_canvas(1, folder):
                pass
            start.return_value.terminate.assert_called_once()
            self.assertFalse((folder/'playeresp-v2.frame').exists())

    def test_canvas_failure_leaves_other_modules_available(self):
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as temp, patch.object(ghostor, 'start_canvas', side_effect=OSError('No display')):
            folder = Path(temp)
            with ghostor.playeresp_canvas(1, folder):
                self.assertFalse((folder/'playeresp-v2.frame').exists())
            self.assertIn('No display', (folder/'playeresp.log').read_text())

    def test_timeout_diagnostics_are_saved(self):
        from argparse import Namespace
        from unittest.mock import patch
        import subprocess
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); prefix=root/'prefix'; (prefix/'dosdevices').mkdir(parents=True)
            (prefix/'dosdevices/z:').symlink_to('/')
            args=Namespace()
            with patch.object(ghostor,'ROOT',root), patch.object(ghostor,'runtime',return_value=(root,root,prefix,root/'game.exe',root/'wine')), patch.object(ghostor,'verify_bundle'), patch.object(ghostor,'pe_identity',return_value=ghostor.MENU_ONLY), patch.object(ghostor,'game_processes',return_value=[(123,{})]), patch.object(ghostor.subprocess,'run',side_effect=subprocess.TimeoutExpired('wine',45,output=b'loader started')):
                with patch.object(ghostor, 'start_canvas'), self.assertRaises(ghostor.GhostorError):
                    ghostor.inject(args)
            self.assertIn('loader started',(root/'logs/injector.log').read_text())
            self.assertIn('timed out',(root/'logs/injector.log').read_text())

if __name__=='__main__': unittest.main()
