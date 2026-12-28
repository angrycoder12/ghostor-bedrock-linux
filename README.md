# Ghostor Bedrock Linux

Ghostor adds a keyboard-controlled HUD to Minecraft Bedrock on Linux. It runs with the Windows x64 edition through [BedrockOnLinux](https://github.com/Wyze3306/BedrockOnLinux) and its configured Wine or Proton runtime.

This experimental port supports **1.26.71.1** and **1.26.65.1**. The launcher checks the game build and the package before loading the client. A module marked **N/A** is unavailable in the current session. Use a local world or a server where you have permission to use these features.

## Get started

Install and launch Minecraft once through BedrockOnLinux. The desktop app uses Python 3, GTK 3, WebKitGTK 4.1, PyGObject, Pycairo and PyQt6. The transparent HUD needs a composited X11 or XWayland session.

The repository includes a matching x86-64 build in `dist/`. To verify it and register the application for your user account, run these commands from the project root.

```sh
(cd dist && sha256sum -c SHA256SUMS.txt)
python3 tools/install-desktop.py
```

1. Start Minecraft through BedrockOnLinux and leave it at the main menu.
2. Open **Ghostor Bedrock Linux** from the application menu. You can also run `./launch-ghostor` from the project directory.
3. Choose **Inject client** and enter a world. The HUD appears when the game captures the cursor.

After an update, restart Minecraft and reopen the launcher. Closing the launcher leaves the loaded client active until Minecraft exits.

## Keyboard controls

| Key | Action |
| --- | --- |
| ↑ or ↓ | Select a category, module or setting |
| → | Open a category, toggle a module or change a setting |
| ← | Return to the categories |
| Ctrl + → | Expand the selected module’s settings |
| Ctrl + ← | Collapse the settings |
| → on Keybind | Press the next key to assign it |
| Esc or Backspace during assignment | Cancel or clear the shortcut |

**Gui → ArrayList → Show keys** places each shortcut in its own shaded box. Ghostor saves enabled modules, settings, shortcuts and the selected row in `%LOCALAPPDATA%\GhostorClient\linux.cfg` inside the Wine prefix. Settings are shared across worlds.

## Features and troubleshooting

- **ArmorHUD** displays equipped armor at the lower left. Enable it in **Gui**, then press **Ctrl + →** to choose **%** or **Bar** separately for each piece. The material appears above the vanilla item icon from your Bedrock installation. Enchanted items have a purple glint.
- **HUD** also includes ArrayList, Speedometer and HideChat with a configurable combat timer.
- **Movement and visuals** include AutoSprint, Airjump, Speed, Jetpack, Freecam, Fullbright, Xray and PlayerESP. The [user guide](docs/CLIENT-GUIDE.md) covers additional modules, defaults and limitations.
- **Diagnostics** are available under **Details** and **Open logs** in the launcher. Run `./ghostor doctor` to check paths, versions and running sessions. Run the launcher as your normal desktop user.

## Development

See [build instructions](BUILDING.md), [interface development](docs/DESKTOP-GUI.md) and [port status](docs/PORT-STATUS.md). Keep the client, Wine helpers, native canvas and checksum manifest together when installing a build.

```sh
python3 -m unittest discover -s tests -v
xvfb-run -a -s '-screen 0 2048x1200x24 -nolisten tcp' env GHOSTOR_VIRTUAL_DISPLAY=yes python3 -B tests/hud_offscreen.py
```

The HUD replay uses simulated input on a private virtual display. It checks foreground text, shortcut boxes, rounded corners and resizing without opening the game.

## Credits

Adapted from [Ghostor Bedrock](https://github.com/angrycoder12/ghostor-bedrock), based on [Pegasus Client MCBE](https://github.com/jb1384/Pegasus-Client-MCBE) at `6a1780e1d28f5ade8f31dd7ea03d204897e39359`. See the [upstream notes](docs/WINDOWS-UPSTREAM.md).
