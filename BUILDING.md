# Build the BedrockOnLinux package

Use clang-cl, lld-link, llvm-lib, llvm-rc, CMake, Ninja, Python 3, and an xwin Windows SDK/CRT splat. The client DLL and Wine helpers are Windows x64 PE files. The PlayerESP canvas is a native Linux executable. Building it requires g++ with C++20 support, pkg-config and the development files for X11, Xext, Xrender and Cairo. Running it requires Python with os.pidfd_open, a Linux kernel supporting pidfds and composited X11 or XWayland.

```bash
xwin --accept-license --cache-dir build/toolchain/cache splat --output build/toolchain/winsdk
bash tools/build-bedrock-linux.sh
python3 -m unittest discover -s tests -v
xvfb-run -a ./ghostor self-test
```

This builds the copied client from source, the Wine injector, the disposable host and the Linux PlayerESP canvas, then generates pinned SHA-256 hashes and `dist/SHA256SUMS.txt`. Builds are serialized with `flock`; binaries are staged before publication, so a compile failure leaves the previous distribution intact. Only distribute the matching set. The Windows C++ runtime is statically linked; no .NET launcher or installer is used. The original Windows launcher sources and build scripts are preserved as inherited source, but `build-bedrock-linux.sh` is the build entry point for this adaptation.

The self-test uses BedrockOnLinux's configured Wine engine in a separate prefix under this project. Xvfb provides an isolated display for GUI regression tests. Tests keep assertions enabled in Release. Wine requires local Unix sockets; restricted sandboxes may need permission to run it. The SDK is stored at `build/toolchain/winsdk`; `GHOSTOR_WINSDK` can override that path. The downloaded xwin executable is under `build/toolchain/xwin-0.10.0-x86_64-unknown-linux-musl`. Paths containing spaces are supported.

After a rebuild, restart Minecraft before running `./ghostor inject`. Overwriting a DLL does not update code already loaded in a process.


## Desktop package

Both interfaces use local HTML, CSS and JavaScript through GTK 3 and WebKitGTK 4.1 with system Python 3, PyGObject and Pycairo. PyQt6 is used for the shared settings, launcher lock and fallback UI. No Node build is needed. For web-only changes run the installer again without rebuilding C++. The HUD shares a versioned frame layout with the ESP canvas, so install the complete bundle together. No Electron, .NET, or background service is needed. After building the native bundle, run `python3 tools/install-desktop.py` or open the local Install desktop shortcut. This copies an independent, complete release into the user's XDG data directory and registers `dev.ghostor.BedrockLinux.desktop`. It validates the copied DLL/helper hashes before switching the active release. Old releases remain available to running clients; no in-use DLL is overwritten. Install again after a rebuild to update the application-menu copy.

`launch-ghostor` opens the GUI; `ghostor` retains the command-line interface. The `status` command emits read-only JSON for the GUI and never launches Wine. Desktop registration follows the [Desktop Entry specification](https://specifications.freedesktop.org/desktop-entry/1.4/exec-variables.html), and the GUI uses [QProcess signals](https://doc.qt.io/qt-6/qprocess.html) for background status and injection work.
