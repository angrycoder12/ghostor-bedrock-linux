# Ghostor Bedrock Linux user guide

## Open the installed app

Search **Ghostor Bedrock Linux** in your application menu. Start Minecraft through BedrockOnLinux, leave it at the main menu, then click **Inject client**. Enter a world to see the HUD. Tab passes through to Minecraft. Insert also passes through unless assigned to a module. The click menu is temporarily disabled.

The Linux launcher detects your game, checks compatibility and package integrity, and shows injection progress and errors. It disables injection when Minecraft is absent, multiple sessions are open, the build is unsupported, or a Ghostor DLL is already loaded. Restart Minecraft before loading an updated client. **Details** displays status or injector output; **Open logs** opens the installed package's log folder. **Locate installation** supports a relocated BedrockOnLinux data folder.

The desktop launcher uses system Python, GTK 3, PyGObject and WebKitGTK 4.1. PyQt6 provides settings and the fallback launcher. The visible layout, styles and scripts live in the web folder. See [GUI development](DESKTOP-GUI.md). Its installed copy lives at `~/.local/share/ghostor-bedrock-linux` (or your XDG data directory), independently of this source folder. It does not modify Minecraft or the original Ghostor Bedrock project.

To install or update, run `python3 tools/install-desktop.py` in the project folder. Reinstall after rebuilding to update the installed copy; already running Minecraft sessions retain the previous DLL until restarted. The installed GUI has an **Uninstall…** button, also available as a launcher-menu action. Uninstall keeps logs and modified files.

### Arrow menu

Use **↑ / ↓** to select a row. On a selected module, **OFF** is peach and **ON** is cyan. **→** enters a category, toggles a module or changes an indented setting. **←** returns to the categories. Reach distances cycle from 3 to 7 blocks in half-block steps, then wrap to 3.

Press **Ctrl + →** on a module to expand its settings. Only one module opens at a time. **Ctrl + ←** collapses the settings, including from a child row. The panel grows and shrinks with the rows, scrolling on short windows. The counter tracks modules.

Every module has a **Keybind** row. Select it, press **→** and tap an unused letter, digit, function key or punctuation key. **Esc** cancels and **Backspace** removes the binding. A duplicate shows the module that already owns the key. Pick a free key in your Minecraft controls too. N/A modules save their bindings without using the keys until available. Freecam keeps its default backslash key unless changed or cleared.

Under **Gui → ArrayList**, turn on **Left** to place the list below the menu or **Show keys** to display each assigned key in a small shaded box beside the module name. Unbound modules show the name alone. Both settings default to off.

The arrow HUD and ArrayList use separate panels in a transparent, click-through WebKit window on X11 or XWayland. They hide when Minecraft loses focus or shows its cursor. After Resume Game, both widgets redraw. The Linux HUD draws the rounded menu background on every repaint, including when only the selection or status changes. The space around the menu and individual ArrayList entries stays transparent. The Wine fallback applies its rounded outline before showing the menu. Wine keeps its fallback visible until the web HUD has painted a frame from the current session. The ArrayList may move to the right when there is too little space beneath the menu.

### Automatic settings

Changes save automatically, including enabled modules, values, switches, keybinds, the open module and the selected row. The client reads version 1 and 2 profiles and writes version 3 on the next change. Earlier builds cannot read version 3. The next load restores the settings before enabling modules. Saved settings for unavailable modules remain in the file. The profile is shared across worlds and servers in this Wine prefix, so review enabled modules before joining another world.

The file lives at `%LOCALAPPDATA%\GhostorClient\linux.cfg` inside Wine, alongside `framework.log`. Ghostor writes a temporary file and replaces the profile only after the write succeeds. A malformed profile starts with defaults and is backed up on the next save. To reset settings, close Minecraft and rename `linux.cfg`. The original legacy layout has a separate `legacy.cfg`.

### ArmorHUD

Open **Gui → ArmorHUD** and press **→** to turn it on. The strip at the lower left follows your helmet, chestplate or Elytra, leggings and boots. Each equipped piece has a material label, an icon, and a durability indicator underneath. You will see a violet glint and a small sparkle on enchanted pieces. Leather uses the stored dye color when available. ArmorHUD reads the vanilla item icons from the running Bedrock installation. If a texture is missing or unreadable, a built-in icon takes its place. Custom resource packs and armor trims are not shown.

Press **Ctrl + →** on ArmorHUD, highlight a slot, and press **→** to switch between **%** and **Bar**. All four slots start in percentage mode. The chestplate preference also applies to Elytra. Settings and the optional shortcut save automatically. Green means above 45%, amber means 21–45% and red means 20% or less.

Empty slots and items without measurable durability are omitted. The strip hides when all four slots are empty, gameplay loses focus, or readings expire. If your game reports an unfamiliar material, the standard slot icon can still show its durability.

### Airjump

Under **Movement**, turn on **Airjump**. Jump, release Space and press Space again while airborne. Each extra jump requires a new press. The default keyboard binding is required. Pending presses expire after 250 ms and are discarded on loss of gameplay input or a local movement component change. In single-player, the client and the integrated simulation can each use the press once for the same player. A remote server can still reject the movement or move you back.

### Speed and Jetpack

Both modules start off. Under **Movement**, use **→** on the module name to toggle it. Ghostor saves both toggles and Jetpack’s speed in the existing profile.

- **Speed** boosts horizontal movement by up to 35% while you hold WASD. It stops boosting at 0.22 blocks per tick and leaves vertical velocity and faster movement alone. A sprint already over the cap may feel unchanged.
- **Jetpack** flies continuously in the direction you look, including up and down. Press **→** on its indented Speed row to cycle from 4.3 to 100 blocks per second. The default is 10. Toggle Jetpack off to stop thrust. Gravity and fall damage still apply.

Jetpack takes priority over Speed. Freecam, pausing and loss of gameplay focus suspend both. Both use local movement prediction. The integrated simulation or a multiplayer server can correct movement, so try them in a safe local world first.

### Speedometer

Enable **Movement → Speedometer** to show speed at the bottom of the arrow HUD. **XZ** is horizontal speed in blocks per second. **Y** is vertical speed, positive while rising and negative while falling. Turn off **Vertical speed** for a horizontal-only readout. Speedometer measures changes in your position and leaves movement controls alone. The readout shows dashes while waiting for fresh samples after a pause, a world change or a large position correction.

### Freecam

Load Ghostor at the main menu before joining a world. Under **Visual → Freecam**, use **→** to toggle the camera or press the backslash/pipe key (`\|`, no Shift required). Use the mouse to look, **WASD** to fly, **Space** to ascend and **Shift** to descend with default controls. The view uses the game's normal look direction, so the player can still turn. Freecam redirects movement input and pauses AutoSprint and Airjump. It does not freeze gravity or protect the player from damage. Toggling off returns the view to the player. Losing gameplay focus resets the detached position.

Freecam keeps the loaded area centered on the starting position. During flight it asks Bedrock to consider every section of that area, including layers below the player. This can increase frame times at long render distances. The terrain, players, block effects and PlayerESP use a shared flying viewpoint. Flying beyond the loaded area can reveal empty space. Bedrock can still discard data on a server update, render distance change or world transition. The camera does not request extra chunks from a server.

- **Speed** cycles from 1 through 40 blocks per second. The default is 6.
- Use **Keybind** to change or clear the camera shortcut.

### Xray

Toggle **Visual → Xray** to hide ordinary terrain while retaining native ore shapes and textures, flowing and still water, and lava. The game redraws nearby loaded chunks first, even during Freecam. Xray uses night vision and removes ambient occlusion on all 21 recognized ore variants, including ancient debris. This brightens the ore surfaces without adding light sources to the world. Turning Xray off restores the original shading and your saved Fullbright preference. Collision and the actual blocks are unchanged. A server can withhold or replace block data. Custom block definitions and separately rendered objects may remain visible. If the graphics registry fails validation the HUD reports **Waiting for terrain**.

### HideChat

Enable **Gui → HideChat** to hide the chat panel during gameplay. Turn on **On combat** to hide chat after attacking another player. This reveals **Duration**, which defaults to 10 seconds and cycles from 1 to 30 seconds. Each new player attack restarts the timer. Empty swings and mob attacks do not count. The timer uses the local attack recorded by Bedrock, so a server can still reject the hit. Opening chat to type or read history still works. Both switches save automatically. The timer starts fresh when you enable the module.

### Triggerbot

Under **Combat → Triggerbot**, turn the module on and use **Click rate** to cycle from 5 through 40 in steps of 5. The default is 30 CPS. A fresh entity hit under the crosshair triggers repeated left clicks. Any entity picked by Bedrock can trigger it, including non-hostile targets. There is no friend or team filter. The module pauses when a mouse button is held, in Freecam, outside gameplay or when focus leaves Minecraft. Each click spans separate press and release frames. The actual rate is limited to half the HUD frame rate. The first target detection, successful Wine click and any initial input failure are recorded in `framework.log`. The game or server determines which attacks count.

### Criticals

Enable **Combat → Criticals** and jump normally. The arrow HUD shows **Rising** or **Falling** and highlights **Hit now** in green when you are descending and targeting an entity. Click to attack. This is a timing suggestion. It does not guarantee damage or detect every condition a server might check. It never queues a click or reports a fabricated movement state.

The previous single-player damage modification is now the **Local damage** switch, off by default. Enable it explicitly for the old behavior. It affects the shared local attack routine. Remote servers calculate damage independently.

### PlayerESP

Enable **Visual → PlayerESP** with the arrow keys. In first person, a cyan 3D wireframe follows each other player's bounding box. Ghostor draws the visible portions of the twelve edges, including for players behind cover when Bedrock supplies their positions. It excludes your own player and mobs. There is no Ghostor player-count or distance cutoff. The server and game still control which players are loaded. The setting saves automatically and works independently of both reach modules. When enabled, PlayerESP discards old boxes and raises its canvas again after entering a world, switching servers or detecting a teleport. It detects abrupt changes in player position and resets of the previous tick position. Very short or gradual moves can look like ordinary movement.

The Linux launcher starts one click-through canvas on composited X11 or XWayland. It needs a 32-bit alpha visual and the X Shape extension. If the canvas cannot start, PlayerESP shows **N/A** and your other modules remain available. Check **logs/playeresp.log** in the active release for startup issues. The client logs the first valid camera, other player and projected wireframe in **framework.log**. The canvas hides when the game loses focus or tracking data expires.

## Terminal commands

```bash
cd ghostor-bedrock-linux
./ghostor inject
```

Run `./ghostor doctor` to check installation paths, the executable layout, package checksums and running game processes. No administrator/root access is needed when running these commands from your normal desktop terminal. Do not run Ghostor with sudo.

To specify another installation location, use the following options.

```bash
./ghostor --data-dir '/path/to/bedrock-on-linux' doctor
./ghostor --engine '/path/to/GDK-Proton' --prefix '/path/to/pfx' inject
```

The launcher also understands `BOL_HOME`, `BOL_WINEPREFIX`, XDG data/config locations, and BedrockOnLinux's `install_location` pointer. It uses the configured engine, its library paths and the running game's synchronization settings. It never launches the installed game executable directly, alters launcher settings, or copies DLLs into the game directory. Flatpak sandbox attachment is not implemented.

Restart Minecraft before reinjecting or loading a rebuilt DLL. Closing Ghostor's menu does not unload its DLL. The injector rejects duplicate loads, including an existing GhostorClient.dll from another directory. Rebuilds atomically replace the packaged DLL; an already running session still needs to exit to use the update.

## Compatibility

| Executable PE timestamp / image size | Behavior |
| --- | --- |
| `6B1C57C1 / 149EE000` (1.26.71.1) | Arrow HUD, autosave, AutoSprint, ArrayList, HideChat, Speedometer, experimental Speed, Jetpack, Triggerbot, Airjump, Freecam, Xray, PlayerESP, reach, Ghost Hand, night-vision Fullbright and Criticals |
| `6AFA31EC / 1383E000` (1.26.65.1) | Same features with separate build checks |
| `6A8378BA / 12888000` (original layout) | Original hooks retained; gameplay under Linux has not been validated |
| Anything else | Injection refused |

The helper checks the **running process's** headers as well as the launcher's on-disk preflight. Do not broaden these checks to enable unported gameplay code. A real gameplay port requires version-specific function addresses, signatures and object layouts, followed by validation in a disposable local world.

The native helper needs no .NET/Mono. It pins and locks the bundled DLL, resolves the remote loader using the owning module's address, waits for a DLL-exported initialization result, and refuses ambiguous target sessions. A Wine load succeeding is not reported as a working menu unless client initialization also succeeds. Timeout paths retain memory that a remote thread may still use.

## Manual gameplay checks

Restart Minecraft to load this build, inject, and enter a disposable local world. Check that Insert and Tab leave the click menu closed. Expand a module with Ctrl + Right and collapse it with Ctrl + Left. Check both sets of corners as the menu changes height. Test a shortcut, save it, and confirm that it returns after a restart. Use a shortcut to toggle a module in a different category. Confirm the title, selection and list remain visible. Try both ArrayList alignments. The space between the two widgets should show the game.

Try both reach modules off, then EntityReach and BlockReach separately and together. Check that changing one distance leaves the other alone. Disable both to restore normal range. Check Ghost Hand with an entity behind a block, then disable it and confirm that the block obstructs selection again. Try Survival and Creative. Remote servers retain their own validation.


For Fullbright: enable it in a dark area, then disable it. This now uses the game's **night-vision rendering effect**, at full strength without duration flashing. The gamma slider has been removed. Gamma, potion inventory, and the player's actual effect list are untouched. Disable it while a real night-vision potion is active and confirm that the potion continues normally. Repeat after world/dimension changes and in your graphics mode; rendering modes remain unverified.

For Criticals, compare rising and falling attacks with Local damage off. Compare grounded hits with Local damage enabled only in a disposable local world. If the log reports a restoration failure, restart Minecraft before continuing.

The inline settings update was checked with simulated inputs in an isolated Wine prefix and HUD replays on a virtual display. Live gameplay testing is left to the user by request. See [native port notes](native-1.26.65.1/README.md) for implementation evidence and limits.

AutoSprint uses the default **W forward / Left Ctrl sprint / Shift sneak** keyboard bindings. **Start delay** cycles from 0 to 250 ms in 25 ms steps and defaults to 50 ms. AutoSprint can resume with W held after sneaking or switching focus. Manual Ctrl takes priority. Remapped controls and controllers are unsupported.

## Logs and tests

- `logs/injector.log`: latest attachment output.
- Client log in the game's Wine prefix: `drive_c/users/<Wine user>/AppData/Local/GhostorClient/framework.log`.
- `dist/SHA256SUMS.txt`: matching binary checksums.

```bash
python3 -m unittest discover -s tests -v
xvfb-run -a ./ghostor self-test
```

Each self-test creates its own temporary prefix under `build/test-prefixes` and removes it after stopping its own Wine server. It loads the real client into a disposable process, checks startup reporting, confirms that unsupported hosts stay inert, checks duplicate/concurrent injection and checksum rejection, and runs the C++ regression suite. These checks do not validate gameplay hooks on a new game version.

See [BUILDING.md](../BUILDING.md) for rebuild instructions and [docs/PORT-STATUS.md](PORT-STATUS.md) for the remaining work.

## Credits

Adapted from Ghostor Bedrock, itself based on [jb1384/Pegasus-Client-MCBE](https://github.com/jb1384/Pegasus-Client-MCBE), upstream commit `6a1780e1d28f5ade8f31dd7ea03d204897e39359`. Original project information is preserved in [docs/WINDOWS-UPSTREAM.md](WINDOWS-UPSTREAM.md). Runtime integration was checked against [BedrockOnLinux](https://github.com/Wyze3306/BedrockOnLinux), particularly `bol/inject.py`, `bol/winehelper.py`, and `bol/config.py`.
