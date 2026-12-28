# Ghostor interface development

The launcher and in-game HUD are local web pages. Edit the matching files in the Linux project’s web folder. Run the desktop installer again to copy changes into a new release, then reopen the launcher. Restart Minecraft and reload Ghostor to pick up the new HUD. Changing HTML, CSS or JavaScript does not require a C++ rebuild.

| Interface | Files in web | Host |
|---|---|---|
| Desktop | launcher.html, launcher.css, launcher.js | tools/web_launcher.py |
| Arrow HUD and ArrayList | hud.html, hud.css, hud.js | tools/web_views.py |

The launcher keeps Ghostor’s purple action, ghost icon and game-session hierarchy. The HUD keeps its dark background, cyan selection and compact rows. The Refero typography and focus references informed the text scale and keyboard focus rings. CSS variables at the top of each stylesheet control the shared colors, spacing and sizing for that page.

## Desktop

The launcher reads the same settings and uses the same single-instance lock as the previous launcher. Status refreshes every three seconds while idle. Only the fixed commands for refresh, injection, folder selection, logs and setup cross the script bridge. The native host checks eligibility before starting a single operation. Setup requires a native confirmation before uninstalling. JavaScript handles the details and help panels locally. The page has no network dependency.

## In game

The Windows client handles keyboard input, settings and persistence. The HUD receives a bounded JSON snapshot with title, selected row index, rows, status lines, active names and left alignment. Each row contains its label, value, a setting flag and an optional fourth field. Zero or absent means a plain row, 1 means a collapsed module and 2 means an expanded module. Settings follow their parent. The counter includes only parent rows. Ctrl + Right and Ctrl + Left expand and collapse the group. Key capture adds a temporary footer. Both surfaces resize to fit these changes. The page returns its viewport, panel color, corner radius, menu rectangle and separate ArrayList rectangles after layout. A standalone browser preview uses the same CSS color and radius. The helper leaves the X11 window rectangular, with an empty input region for click-through. It clears the transparent background before drawing. A partial WebKit repaint can lose the background above the header and below the last row. In the desktop HUD, WebKit draws the foreground on a transparent panel. Cairo clears the gaps and four corner squares, then paints the rounded background behind the foreground on every draw. Header and footer text are inset to stay outside those squares. The delayed restacks after a remap reuse the existing rows. Avoid setting a bounding shape on this window. It can prevent GTK from clearing the area between the controls on XWayland, leaving a dark layer over the game. It waits for a matching viewport and a paint after remapping before acknowledging the restored HUD. When acknowledgement stops, Wine automatically resumes drawing its own panels. PlayerESP uses a separate native canvas. Both helpers follow the Minecraft process lifetime.

The client sends a new revision on keyboard input, including shortcuts that leave the selected row unchanged. WebKit refreshes the title, rows, status and ArrayList together on each revision or change to the active list. This keeps the foreground visible when a partial update clears another part of the window. Each active entry is either a name or a pair containing the name and the displayed key. The latter renders with a separate shaded key box. ArrayList sorts by measured width, including the key box. The replay checks actual title, label and key pixels alongside the rounded background.

ArmorHUD receives an array of pieces in equipment order. Each includes the durability percentage, display mode, durability color, material name, glint flag and a 16 × 16 RGBA icon encoded as hexadecimal. The Wine renderer and WebKit draw the same pixels at twice their original size. The overlay reads vanilla item archives once from the active game directory and applies leather dye and an enchantment highlight in memory. No Minecraft textures ship with Ghostor. The strip has its own display rectangle so the space between it and the menu stays transparent. The replay includes partial equipment, enchantments, an empty strip and a short window.

The game window keeps the mouse and keyboard. Arrow navigation stays active. Insert passes through unless assigned as a module key. Logs for both in-game display helpers are in logs/playeresp.log in the active release.

Set GHOSTOR_NATIVE_GUI=1 before starting Ghostor for the PyQt6 launcher. Set GHOSTOR_NATIVE_HUD=1 before launching or injecting to use the Wine HUD. Either preference works independently.

The web views use GTK 3 and WebKitGTK 4.1. The HUD also requires Pycairo and composited X11 or XWayland. The isolated overlay check in `tests/hud_offscreen.py` reads alpha values from a virtual X display without starting Minecraft. It covers delayed redraws, a changing footer, remapping, scrolling and resizing. In-game checks are left to the user.
