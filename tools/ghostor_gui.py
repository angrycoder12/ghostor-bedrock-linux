#!/usr/bin/env python3
"""Native desktop front end. Injection happens only after an explicit click."""
import json
import os
from pathlib import Path
import sys

from PyQt6.QtCore import QLockFile, QProcess, QSettings, QStandardPaths, Qt, QTimer, QUrl
from PyQt6.QtGui import QDesktopServices, QFont, QIcon
from PyQt6.QtWidgets import (
    QApplication, QFileDialog, QFrame, QHBoxLayout, QLabel, QMainWindow,
    QMessageBox, QPlainTextEdit, QProgressBar, QPushButton, QVBoxLayout, QWidget,
)

ROOT = Path(__file__).resolve().parent.parent
APP_ID = 'dev.ghostor.BedrockLinux'
STYLE = '''
QWidget { background: #0f111b; color: #f5f4fa; font-size: 14px; }
QLabel { background: transparent; }
QLabel#title { font-size: 36px; font-weight: 700; }
QLabel#eyebrow { color: #bca9fc; font-size: 12px; font-weight: 600; }
QLabel#muted { color: #b6b8cc; }
QLabel#statusTitle { font-size: 21px; font-weight: 600; }
QFrame#session { background: #202333; border: 1px solid #34374b; border-radius: 12px; }
QLabel#badge { color: #bca9fc; font-size: 12px; font-weight: 600; }
QPushButton { background: #292b3d; border: 2px solid transparent; border-radius: 7px;
              padding: 10px 15px; font-weight: 600; }
QPushButton:hover { background: #35384f; }
QPushButton:focus { border: 2px solid #c7b7ff; }
QPushButton:pressed { background: #41455e; }
QPushButton:disabled { background: #242634; color: #9496aa; }
QPushButton#inject { background: #754edb; color: white; font-size: 17px; padding: 15px; }
QPushButton#inject:hover { background: #865eea; }
QPushButton#inject:pressed { background: #6340c0; }
QPushButton#inject:disabled { background: #322a4c; color: #b6a6db; }
QPushButton#link { background: transparent; color: #c7b7ff; padding: 7px; }
QPushButton#link:hover { background: #292b3d; }
QPlainTextEdit { background: #181b28; border: 1px solid #34374b; border-radius: 6px; padding: 10px; }
QProgressBar { background: #202333; border: none; border-radius: 2px; max-height: 4px; }
QProgressBar::chunk { background: #bca9fc; }
QMessageBox QLabel { min-width: 300px; }
'''


def label(text, name=None):
    widget = QLabel(text)
    widget.setTextFormat(Qt.TextFormat.PlainText)
    widget.setWordWrap(True)
    if name:
        widget.setObjectName(name)
    return widget


class Launcher(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle('Ghostor Bedrock Linux')
        self.setWindowIcon(QIcon(str(ROOT/'assets/ghostor.svg')))
        self.setMinimumSize(560, 560)
        self.resize(620, 650)
        self.settings = QSettings('Ghostor', 'BedrockLinux')
        self.data_dir = str(self.settings.value('bedrockDataDirectory', ''))
        self.snapshot = {}
        self.busy = False
        self.action = ''
        self.session_outcome = None
        self.installed = (ROOT/'installed-files.json').is_file()

        content = QWidget()
        self.setCentralWidget(content)
        layout = QVBoxLayout(content)
        layout.setContentsMargins(32, 28, 32, 24)
        layout.setSpacing(18)
        heading = QHBoxLayout()
        titles = QVBoxLayout()
        titles.setSpacing(5)
        titles.addWidget(label('Ghostor Client', 'title'))
        titles.addWidget(label('BEDROCK ON LINUX  /  EXPERIMENTAL', 'eyebrow'))
        heading.addLayout(titles, 1)
        logo = QLabel()
        logo.setPixmap(self.windowIcon().pixmap(64, 64))
        heading.addWidget(logo)
        layout.addLayout(heading)
        layout.addWidget(label('Open Minecraft through BedrockOnLinux. Leave it at the main menu, then load your client.', 'muted'))

        card = QFrame()
        card.setObjectName('session')
        card_layout = QVBoxLayout(card)
        card_layout.setContentsMargins(20, 18, 20, 20)
        card_layout.setSpacing(10)
        row = QHBoxLayout()
        row.addWidget(label('GAME SESSION', 'eyebrow'), 1)
        self.version = label('Checking…', 'badge')
        row.addWidget(self.version)
        card_layout.addLayout(row)
        self.status_title = label('Checking Minecraft…', 'statusTitle')
        self.status_detail = label('Looking for your BedrockOnLinux installation.', 'muted')
        card_layout.addWidget(self.status_title)
        card_layout.addWidget(self.status_detail)
        layout.addWidget(card)

        self.inject_button = QPushButton('Inject client  →')
        self.inject_button.setObjectName('inject')
        self.inject_button.setEnabled(False)
        self.inject_button.clicked.connect(self.inject)
        layout.addWidget(self.inject_button)
        self.progress = QProgressBar()
        self.progress.setTextVisible(False)
        self.progress.setRange(0, 0)
        self.progress.hide()
        layout.addWidget(self.progress)
        layout.addWidget(label('↑ ↓ select, → opens or changes, ← goes back.\nCtrl + → expands settings. Ctrl + ← collapses them.\nOn Keybind, press → then a key. Esc cancels. Backspace clears.', 'muted'))
        self.features = label('', 'muted')
        layout.addWidget(self.features)

        controls = QHBoxLayout()
        self.refresh_button = QPushButton('Refresh')
        self.refresh_button.clicked.connect(self.refresh)
        controls.addWidget(self.refresh_button)
        self.locate_button = QPushButton('Locate installation…')
        self.locate_button.clicked.connect(self.locate)
        controls.addWidget(self.locate_button)
        self.details_button = QPushButton('Show details')
        self.details_button.clicked.connect(self.toggle_details)
        controls.addWidget(self.details_button)
        layout.addLayout(controls)
        self.details = QPlainTextEdit()
        self.details.setReadOnly(True)
        self.details.setMaximumBlockCount(1000)
        self.details.setMinimumHeight(150)
        self.details.hide()
        layout.addWidget(self.details)
        layout.addStretch(1)
        footer = QHBoxLayout()
        self.setup_button = QPushButton('Uninstall…' if self.installed else 'Install to application menu')
        self.setup_button.setObjectName('link')
        self.setup_button.clicked.connect(self.setup)
        footer.addWidget(self.setup_button)
        footer.addStretch(1)
        help_button = QPushButton('Help')
        help_button.setObjectName('link')
        help_button.clicked.connect(self.help)
        footer.addWidget(help_button)
        logs_button = QPushButton('Open logs')
        logs_button.setObjectName('link')
        logs_button.clicked.connect(self.open_logs)
        footer.addWidget(logs_button)
        layout.addLayout(footer)

        self.check = QProcess(self)
        self.check.finished.connect(self.checked)
        self.check.errorOccurred.connect(self.check_error)
        self.operation = QProcess(self)
        self.operation.setProcessChannelMode(QProcess.ProcessChannelMode.MergedChannels)
        self.operation.readyReadStandardOutput.connect(self.read_output)
        self.operation.finished.connect(self.completed)
        self.operation.errorOccurred.connect(self.operation_error)
        self.timer = QTimer(self)
        self.timer.setInterval(3000)
        self.timer.timeout.connect(self.refresh)
        self.timer.start()
        QTimer.singleShot(0, self.refresh)

    def cli_args(self, command):
        args = ['-u', str(ROOT/'tools/ghostor_linux.py')]
        if self.data_dir:
            args += ['--data-dir', self.data_dir]
        return args + [command]

    def refresh(self):
        if self.busy or self.check.state() != QProcess.ProcessState.NotRunning:
            return
        self.check.start(sys.executable, self.cli_args('status'))

    def checked(self, code, exit_status):
        output = bytes(self.check.readAllStandardOutput()).decode('utf-8', errors='replace')
        errors = bytes(self.check.readAllStandardError()).decode('utf-8', errors='replace')
        if self.busy:
            return
        try:
            if code or exit_status != QProcess.ExitStatus.NormalExit:
                raise ValueError(errors or 'Status check did not complete.')
            snapshot = json.loads(output)
            if not isinstance(snapshot, dict) or not all(k in snapshot for k in ('state', 'title', 'detail', 'session')):
                raise ValueError('The launcher returned an incomplete status.')
            self.snapshot = snapshot
        except (ValueError, TypeError) as error:
            self.snapshot = {'state': 'error', 'title': 'Could not check Minecraft', 'detail': str(error), 'session': ''}
        self.present()

    def check_error(self, error):
        if error == QProcess.ProcessError.FailedToStart and not self.busy:
            self.snapshot = {'state': 'error', 'title': 'Could not start status check',
                             'detail': self.check.errorString(), 'session': ''}
            self.present()

    def present(self):
        snapshot = self.snapshot
        session = snapshot.get('session', '')
        # Preserve the result until a new game starts. Failed/timeout injection
        # can still leave a DLL mapped; never invite a blind retry in that session.
        if self.session_outcome and (snapshot.get('state') == 'not_running' or
                                     (session and self.session_outcome[0] != session)):
            self.session_outcome = None
        self.version.setText('BEDROCK '+snapshot.get('version', '—'))
        self.features.setText(snapshot.get('features', ''))
        self.status_title.setText(snapshot.get('title', 'Checking…'))
        self.status_detail.setText(snapshot.get('detail', ''))
        self.inject_button.setEnabled(snapshot.get('state') == 'ready' and not self.busy and not self.session_outcome)
        self.inject_button.setText('Inject client  →')
        if self.session_outcome:
            success = self.session_outcome[1]
            self.status_title.setText('Client injected' if success else 'Restart Minecraft before retrying')
            self.status_detail.setText('Enter a world to use the arrow-key HUD.' if success else
                                      'The previous attempt did not finish successfully. Details contain the injector output.')
            self.inject_button.setText('Injected' if success else 'Restart required')
        elif snapshot.get('state') == 'loaded':
            self.inject_button.setText('Already loaded')

    def inject(self):
        if self.busy or not self.inject_button.isEnabled():
            return
        self.start_action('inject', self.cli_args('inject'))

    def start_action(self, action, arguments):
        self.busy = True
        self.action = action
        self.action_session = self.snapshot.get('session', '')
        self.timer.stop()
        self.check.kill()  # Read-only check only; never terminate an injection.
        self.details.clear()
        self.inject_button.setEnabled(False)
        for button in (self.refresh_button, self.locate_button, self.setup_button):
            button.setEnabled(False)
        self.progress.show()
        self.status_title.setText({'inject': 'Loading Ghostor…', 'install': 'Installing Ghostor…', 'uninstall': 'Uninstalling Ghostor…'}[action])
        self.status_detail.setText('Please keep this window open until the operation finishes.')
        self.operation.start(sys.executable, arguments)

    def read_output(self):
        output = bytes(self.operation.readAllStandardOutput()).decode('utf-8', errors='replace')
        if output:
            self.details.appendPlainText(output.rstrip())

    def operation_error(self, error):
        if error == QProcess.ProcessError.FailedToStart:
            self.details.appendPlainText(self.operation.errorString())
            self.completed(1, QProcess.ExitStatus.CrashExit)

    def completed(self, code, exit_status):
        if not self.busy:
            return
        self.read_output()
        success = code == 0 and exit_status == QProcess.ExitStatus.NormalExit
        action = self.action
        self.busy = False
        self.progress.hide()
        for button in (self.refresh_button, self.locate_button, self.setup_button):
            button.setEnabled(True)
        if action == 'inject':
            self.session_outcome = (self.action_session, success)
            self.present()
            if not success:
                self.details.show()
                self.details_button.setText('Hide details')
        elif success:
            QMessageBox.information(self, 'Ghostor Bedrock Linux', self.details.toPlainText())
            if action == 'uninstall':
                self.close()
                return
        else:
            self.details.show()
            self.details_button.setText('Hide details')
            QMessageBox.warning(self, 'Could not finish setup', self.details.toPlainText())
        self.timer.start()
        self.refresh()

    def toggle_details(self):
        visible = not self.details.isVisible()
        if visible and not self.details.toPlainText():
            self.details.setPlainText(json.dumps(self.snapshot, indent=2))
        self.details.setVisible(visible)
        self.details_button.setText('Hide details' if visible else 'Show details')

    def locate(self):
        path = QFileDialog.getExistingDirectory(self, 'Select the BedrockOnLinux folder containing settings.json', self.data_dir or str(Path.home()/'.local/share'))
        if path:
            if not (Path(path)/'settings.json').is_file():
                QMessageBox.warning(self, 'Choose the data folder', 'This folder does not contain BedrockOnLinux settings.json.')
                return
            self.data_dir = path
            self.settings.setValue('bedrockDataDirectory', path)
            self.refresh()

    def setup(self):
        if self.busy:
            return
        arguments = ['-u', str(ROOT/'tools/install-desktop.py')]
        action = 'install'
        if self.installed:
            if QMessageBox.question(self, 'Uninstall Ghostor?', 'Remove the installed Linux launcher and its application-menu entry? Minecraft and your source projects will stay unchanged.',
                                    QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
                                    QMessageBox.StandardButton.No) != QMessageBox.StandardButton.Yes:
                return
            arguments.append('--uninstall')
            action = 'uninstall'
        self.start_action(action, arguments)

    def help(self):
        QMessageBox.information(self, 'Using Ghostor',
            '1. Start Minecraft through BedrockOnLinux.\n2. Leave Minecraft at the main menu.\n3. Click Inject client.\n4. Enter a world. Use ↑ ↓ to select, → to open or toggle, and ← to go back. On a setting, → cycles the value.\n5. Highlight a module. Ctrl + → expands its settings and Ctrl + ← collapses them.\n6. Select Keybind and press →, then the new key. Esc cancels and Backspace clears the binding. Use Gui → ArrayList → Show keys to display shortcuts.\n\n'
            'Restart Minecraft before loading a rebuilt client. Closing this launcher does not unload Ghostor.\n\n'
            + (self.snapshot.get('features') or 'Available features depend on the detected Minecraft build.'))

    def open_logs(self):
        directory = ROOT/'logs'
        directory.mkdir(exist_ok=True)
        if not QDesktopServices.openUrl(QUrl.fromLocalFile(str(directory))):
            QMessageBox.information(self, 'Logs', str(directory))

    def closeEvent(self, event):
        if self.busy:
            QMessageBox.information(self, 'Please wait', 'Let the current operation finish before closing Ghostor.')
            event.ignore()
            return
        self.timer.stop()
        self.check.kill()
        self.check.waitForFinished(1000)
        event.accept()


def main():
    app = QApplication(sys.argv)
    app.setApplicationName('Ghostor Bedrock Linux')
    app.setDesktopFileName(APP_ID)
    app.setStyle('Fusion')
    app.setFont(QFont('Sans Serif', 10))
    app.setStyleSheet(STYLE)
    runtime = Path(QStandardPaths.writableLocation(QStandardPaths.StandardLocation.RuntimeLocation))
    lock = QLockFile(str(runtime/(APP_ID+'.lock')))
    lock.setStaleLockTime(0)
    if not lock.tryLock(0):
        QMessageBox.information(None, 'Ghostor is already open', 'Use the Ghostor Bedrock Linux window already open on your desktop.')
        return 0
    window = Launcher()
    window.show()
    if '--uninstall' in sys.argv:
        if window.installed:
            QTimer.singleShot(100, window.setup)
    elif '--install' in sys.argv and not window.installed:
        QTimer.singleShot(100, window.setup)
    return app.exec()


if __name__ == '__main__':
    raise SystemExit(main())
