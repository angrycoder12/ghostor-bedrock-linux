"""Desktop launcher. The local page can choose only these fixed operations."""
import json
from pathlib import Path
import subprocess
import sys
import threading

from PyQt6.QtCore import QLockFile, QSettings, QStandardPaths
from web_views import Gdk, GLib, Gtk, ROOT, WebKit, page, send

APP_ID = 'dev.ghostor.BedrockLinux'


class Launcher:
    def __init__(self):
        self.settings = QSettings('Ghostor', 'BedrockLinux')
        self.directory = str(self.settings.value('bedrockDataDirectory', ''))
        self.installed = (ROOT/'installed-files.json').is_file()
        self.action = self.outcome = None
        self.checking = self.ready = self.closed = False
        self.snapshot = {}
        self.details = ''
        self.win = Gtk.Window(title='Ghostor Bedrock Linux')
        self.win.set_default_size(588, 612)
        self.win.set_size_request(360, 410)
        self.win.set_icon_from_file(str(ROOT/'assets/ghostor.svg'))
        self.win.connect('delete-event', self.close)
        self.view, uri = page('launcher.html', self.handle)
        self.view.set_background_color(Gdk.RGBA(.059, .067, .106, 1))
        self.view.connect('load-changed', self.loaded)
        self.view.connect('web-process-terminated', self.failed)
        self.win.add(self.view)
        self.win.show_all()
        self.view.load_uri(uri)
        GLib.timeout_add_seconds(3, self.refresh)
        self.refresh()

    def loaded(self, _, event):
        self.ready = event == WebKit.LoadEvent.FINISHED
        if self.ready:
            self.present()
            if ('--uninstall' in sys.argv and self.installed) or ('--install' in sys.argv and not self.installed):
                sys.argv[:] = sys.argv[:1]
                GLib.idle_add(self.setup)

    def failed(self, *_):
        self.ready = False
        self.message('The web view stopped. Reopen Ghostor or use GHOSTOR_NATIVE_GUI=1.')
        if not self.action:
            self.close()

    def close(self, *_):
        if self.action:
            self.message('Please wait for the current operation to finish.')
            return True
        self.closed = True
        Gtk.main_quit()
        return False

    def message(self, text, confirm=False):
        dialog = Gtk.MessageDialog(transient_for=self.win, modal=True,
            message_type=Gtk.MessageType.QUESTION if confirm else Gtk.MessageType.INFO,
            buttons=Gtk.ButtonsType.YES_NO if confirm else Gtk.ButtonsType.OK, text=text)
        if confirm:
            dialog.set_default_response(Gtk.ResponseType.NO)
        result = dialog.run()
        dialog.destroy()
        return result == Gtk.ResponseType.YES

    def run(self, task):
        directory = self.directory
        cmd = [sys.executable, '-u']
        if task in ('inject', 'status'):
            cmd += [str(ROOT/'tools/ghostor_linux.py')]
            if directory:
                cmd += ['--data-dir', directory]
            cmd += [task]
        else:
            cmd += [str(ROOT/'tools/install-desktop.py')]
            if task == 'uninstall':
                cmd += ['--uninstall']

        def worker():
            try:
                result = subprocess.run(cmd, capture_output=True, text=True, errors='replace',
                                        timeout=12 if task == 'status' else None)
                ok = result.returncode == 0
                text = result.stdout if task == 'status' and ok else result.stdout + result.stderr
            except (OSError, subprocess.TimeoutExpired) as error:
                ok, text = False, str(error)
            GLib.idle_add(self.finished, task, directory, ok, text.strip())
        threading.Thread(target=worker, daemon=(task == 'status')).start()

    def refresh(self):
        if not self.checking and not self.action and not self.closed:
            self.checking = True
            self.run('status')
        return not self.closed

    def finished(self, task, directory, ok, text):
        if self.closed:
            return False
        if task == 'status':
            self.checking = False
            if self.action:
                return False
            if directory != self.directory:
                self.refresh()
                return False
            try:
                data = json.loads(text) if ok else None
                if not isinstance(data, dict) or not {'state','title','detail','session'} <= data.keys():
                    raise ValueError()
                self.snapshot = data
            except ValueError:
                self.snapshot = dict(state='error', title='Could not check Minecraft', detail=text[:500])
            session = self.snapshot.get('session')
            if self.outcome and (self.snapshot['state']=='not_running' or (session and session != self.outcome[0])):
                self.outcome = None
                self.details = ''
        else:
            self.action = None
            self.details = text[-64000:]
            if task == 'inject':
                self.outcome = (self.snapshot.get('session'), ok)
            else:
                self.message(text or 'Setup finished.')
                if task=='uninstall' and ok:
                    return self.close()
            self.refresh()
        self.present()
        return False

    def can_inject(self):
        return bool(self.snapshot.get('state')=='ready' and self.snapshot.get('session')
                    and not self.action and not self.outcome)

    def present(self):
        if self.ready:
            send(self.view, dict(snapshot=self.snapshot, action=self.action, details=self.details,
                                 installed=self.installed, enabled=self.can_inject(),
                                 outcome=self.outcome[1] if self.outcome else None))

    def begin(self, task):
        if self.action:
            return
        self.action = task
        self.details = ''
        self.present()
        self.run(task)

    def setup(self):
        if not self.installed:
            self.begin('install')
        elif self.message('Remove the installed Ghostor launcher and menu shortcut? Minecraft and source files will stay unchanged.', True):
            self.begin('uninstall')
        return False

    def handle(self, action):
        if not self.ready or self.action:
            return
        if action == 'inject' and self.can_inject():
            self.begin('inject')
        elif action == 'refresh':
            self.refresh()
        elif action == 'setup':
            self.setup()
        elif action == 'logs':
            logs = ROOT/'logs'
            logs.mkdir(exist_ok=True)
            Gtk.show_uri_on_window(self.win, logs.as_uri(), Gdk.CURRENT_TIME)
        elif action == 'locate':
            dialog = Gtk.FileChooserDialog(title='Choose the BedrockOnLinux data folder',
                    transient_for=self.win, action=Gtk.FileChooserAction.SELECT_FOLDER)
            dialog.add_buttons('Cancel', Gtk.ResponseType.CANCEL, 'Select', Gtk.ResponseType.OK)
            dialog.set_current_folder(self.directory or str(Path.home()/'.local/share'))
            path = dialog.get_filename() if dialog.run()==Gtk.ResponseType.OK else None
            dialog.destroy()
            if path and (Path(path)/'settings.json').is_file():
                self.directory = path
                self.settings.setValue('bedrockDataDirectory', path)
                self.snapshot = {}
                self.details = ''
                self.present()
                self.refresh()
            elif path:
                self.message('Choose the BedrockOnLinux folder that contains settings.json.')


def main():
    GLib.set_prgname(APP_ID)
    GLib.set_application_name('Ghostor Bedrock Linux')
    runtime = Path(QStandardPaths.writableLocation(QStandardPaths.StandardLocation.RuntimeLocation))
    lock = QLockFile(str(runtime/(APP_ID+'.lock')))
    lock.setStaleLockTime(0)
    if not lock.tryLock(0):
        dialog = Gtk.MessageDialog(text='Ghostor is already open.', buttons=Gtk.ButtonsType.OK)
        dialog.run()
        dialog.destroy()
        return
    launcher = Launcher()
    Gtk.main()


if __name__ == '__main__':
    main()
