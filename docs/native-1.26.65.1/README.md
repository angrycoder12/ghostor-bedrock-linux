# Wine input and HUD compatibility

The arrow HUD is the only in-game navigation enabled in this build. Ctrl + Right opens the selected module and Ctrl + Left collapses it. Tab passes through. Insert passes through unless assigned as a module key. The popup and its mouse guard are retained in source for later work. The client omits the mouse guard from its build. AutoSprint uses the mapped Left Ctrl scan code after a configurable forward movement delay (50 ms by default), with physical Ctrl taking priority. The earlier raw-input diagnostic required the popup, so it has been removed. The user reports that AutoSprint and the separated ArrayList HUD work.

## Airjump and profile compatibility

Both builds pass a 19-argument jump callback to the movement system. The adapter checks the callback selection, target, component identifiers, first four argument positions, movement and delay loads, and the native cooldown check. The existing crosshair adapter supplies a recent local movement identity even with both reach toggles off. Airjump compares that identity to callback argument 17 and only accepts a fresh Space press. It follows the original module's use of a temporary ground argument and restores the previous delay if the game leaves it zero.

The first Linux port consumed the request during prediction alone. For single-player the integrated simulation gets a second independent copy. The previous build looked up the registry through the wrong iterator argument. On both supported builds, callback argument 18 originates in the iterator's fifth argument, at the system's jump request pool field. The registry view immediately follows that field. The adapter checks the separate registry, matching player pool, server-player tag and shared identity before consuming the second copy. Any conflicting ID rejects the match. The original native jump routine handles motion without position writes. Remote servers retain authority over movement.

The framework log records the first integrated player match and the first observed native cooldown separately. A match alone does not establish that the extra jump was accepted.

The press/release behavior was compared with [Horion AirJump](https://github.com/horionclient/Horion/blob/master/Horion/Module/Modules/AirJump.cpp) and [Borion AirJump](https://github.com/Borion-Updated/Borion-OSS/blob/master/Horion/Module/Modules/AirJump.cpp). The component-based approach follows Ghostor's existing implementation.

| Bedrock version | Callback selection | Jump routine | Ground lookup | Cooldown check | Local movement offset |
| --- | --- | --- | --- | --- | --- |
| 1.26.71.1 | C35B058 | C33E070 | C35AD7A | C33E5A4 | 248 |
| 1.26.65.1 | AD6A098 | AD36B90 | AD69DC9 | AD37066 | 240 |

The profile is versioned and bounded to 64 KiB. Version 3 stores named options, module states, shortcuts and navigation by name. Previous versions migrate on the next change. Writes use the overlay message thread, outside the low-level input callback. Wine flushes the temporary file before a same-directory replacement. The normal shutdown path never saves the transient all-off state.

## Speed and Jetpack

The current builds use a paired local crosshair callback. No additional game hook is installed. Startup checks the horizontal speed calculation and all three velocity stores in each executable. The local motion structure contains current position, previous position and velocity in that order. Only the velocity fields are changed. The callback checks its local ray, movement sample, world generation, fresh controls and writable memory. The HUD thread never receives an actor pointer.

| Version | Horizontal speed RVA | XYZ assignment RVA | Motion member |
| --- | --- | --- | --- |
| 1.26.71.1 | 1BDF083 | 1C0EEB4 | 248 |
| 1.26.65.1 | BA4C33 | BD4974 | 240 |

Speed retains the original 1.35 multiplier and 0.22 cap. Jetpack derives pitch and yaw from the local aim and uses the original controller. Duplicate display samples do not advance acceleration. A stationary Jetpack can still start at a 50 ms interval. Losing focus, detaching the camera, changing player or a long gap resets steering. This port operates on the client only. It does not apply thrust to a server replica.

## World entry and speed display

The existing local crosshair callback reports a new world generation when the local registry, actor or entity changes, or after a long break between observations. The renderer recreates an enabled ArrayList on entry and refreshes it after 300 ms and 1.2 seconds without changing the profile. Its window stays separate from navigation and the PlayerESP canvas.

Speedometer samples the local position at intervals of at least 150 ms. It calculates the XZ distance and signed Y displacement over the actual elapsed time. A sample older than 500 ms, a new world or an implausible movement invalidates the reading. No additional game hook is required.

## Freecam, Xray and Criticals

The [AMML camera writer](https://github.com/Alaydriem/amml/blob/master/loader/dll/src/adapters/camera_writer.rs), [input layout](https://github.com/Alaydriem/amml/blob/master/loader/dll/src/adapters/move_layout.rs), [chunk coordinator](https://github.com/Alaydriem/amml/blob/master/loader/dll/src/adapters/coordinator_walk.rs) and matching build data for [1.26.65.1](https://github.com/Alaydriem/amml/blob/master/data/6afa31ec-6f4b2f38c1f772e3.hcl) and [1.26.71.1](https://github.com/Alaydriem/amml/blob/master/data/6b1c57c1-68a616ef3d913448.hcl) informed the port. Build checks use the locally installed images. The package has no AMML runtime dependency.

Freecam uses two pre-render calls, the view builder and the local input system registration. Load at the main menu before world creation. The original handlers run first. Movement from the raw component drives the detached view. Its movement fields are cleared for the player while the module is active. The camera keeps the game's look direction and the renderer uses the same detached origin for PlayerESP. Speed is normalized on diagonals and long frame intervals are clamped to 100 ms.

Anchoring the area at the player also leaves the normal section visibility search centered on the original eye. During Freecam, the player’s prepare call temporarily switches the frame-local traversal byte at +0x4d from mode 3 or 5 to mode 0. The built-in traversal walks X and Z and advances through the grid’s Y layers. The call restores the original byte on return and leaves the neighboring shadow setting alone. Both supported layouts check the caller, selector, factory dispatch and grid loop before opting in. A mismatch preserves normal visibility. The first observed selection of mode 0 during flight writes `Freecam confirmed full-grid section traversal.` to the log. The selection alone cannot confirm that all meshes have finished building or that a server retained the data.

Xray uses the original Ghostor ore and liquid policy. The graphics vector, object constructor, dirty-region routine and two render calls are checked before use. The render thread saves vanilla shapes, changes hidden shapes to the game's invisible value, and verifies current object identities before restoring them. It requests mesh rebuilds outward to 96 chunks. Appearance of fully enclosed ores, resource reloads, water and lava still need in-game validation.

[Horion](https://github.com/horionclient/Horion/blob/master/Horion/Module/Modules/Criticals.cpp) changes outgoing movement flags. The jump modes in [Meteor](https://github.com/MeteorDevelopment/meteor-client/blob/master/src/main/java/meteordevelopment/meteorclient/systems/modules/combat/Criticals.java) and [LiquidBounce](https://github.com/CCBlueX/LiquidBounce/blob/nextgen/src/main/kotlin/net/ccbluex/liquidbounce/features/module/modules/combat/criticals/modes/CriticalsJump.kt) consider the peak or descent of a jump. Ghostor uses observed descent to cue a manual attack. The optional local damage patch described below is off by default.

## PlayerESP

The game callback validates each player ID against the current registry and copies the player's world-space bounds. It reads page tables once per sample and retains no game pointers in the renderer. Samples are matched by entity ID and generation. A repeated sample keeps its original interpolation time. World changes, teleports and respawns discard interpolation history. The camera requires orthogonal axes and consistent frustum normals. A bad sample leaves the previous camera in place for up to 175 ms, avoiding a jump to an assumed FOV.

[Horion](https://github.com/horionclient/Horion/blob/master/Horion/DrawUtils.cpp) and [Borion](https://github.com/Borion-Updated/Borion-OSS/blob/master/Horion/DrawUtils.cpp) were consulted for interpolating player bounds and projecting them relative to the game camera. Ghostor projects eight shared corners and clips the twelve edges against the near plane and viewport before perspective division. It processes all tracked players with valid bounds except the local player. Neither reach module needs to be enabled.

The launcher passes a private sparse file and a game lifetime descriptor to the native canvas. Wine maps the frame file during startup. The launcher removes the file name after initialization. Shared data consists of screen-space lines, game window geometry and the two HUD rectangles. The mapping covers the complete 18-bit entity index space. An odd or changed sequence number means a frame is incomplete, so the reader skips it.

The Linux helper uses one transparent X11 window with an empty input region. Cairo draws to a pixmap and X11 copies the completed frame in one operation. Round line caps close the joints. Navigation and ArrayList remain separate, with their areas excluded from the canvas. The helper hides on focus loss, on an empty frame or after 200 ms without a frame. It exits when the game or client shuts down. This path requires composited X11 or XWayland. Native Wayland-only rendering is unverified.

## 1.26.71.1 port

The selected game has PE timestamp `6B1C57C1`, image size `149EE000` and current SHA-256 `d449bb0c1ed45ba81956c093d9a6ee62f94c010994846a5c5d957b3b55b68648`. The engine reports GE-Proton10-32. The following addresses are RVAs. These findings come from offline inspection of the installed executable. Gameplay validation is pending.

- EntityReach and BlockReach use the ray call at `E86E3A` to `35D0860`, which dispatches GameMode slot `50` to `3A9FED0`. The two cap loads at `E87BEE` and `E87BF8` reference 3.0 and 7.0. The final call at `E881FA` reaches `29EF5B0`, where the squared-distance check can reject the hit by writing type 3 at offset 24. Calls at `32D7E25`, `32D7E3B` and `32D7F8F` use maximum range `3A9FF70`.
- Ghost Hand uses the branch at `E87C21` to `E87C96`. The skipped calculation ends in a square root at `E87C91`. The range cap remains after the destination.
- Fullbright checks eight effect-16 queries in four renderer routines against the getter at `1C0B610`. The getter uses a 168-byte stride. The render paths test presence and read duration at offset 4, treating −1 as infinite. The actual player effect list stays unchanged.
- Criticals uses eight checked branches in `33AD750..33AE4D0`. The guard at `33AD91C` stays in place. The first seven branches converge at `33ADABE`. The final branch targets `33AE36E`, with the native 1.5 multiplier at `33AE49C`. This routine is shared across players.

The following notes describe the earlier 1.26.65.1 implementation. Mouse-capture notes are historical and refer to the disabled popup.

## Native adapter evidence — 1.26.65.1

These are static findings from the installed `Minecraft.Windows.exe`, PE timestamp `6AFA31EC`, image size `1383E000`. `reach-evidence.json` records its SHA-256 and exact instruction spans. All addresses below are RVAs. No live process inspection or gameplay tests were performed for this port.

| Operation | Installed build | Evidence |
| --- | --- | --- |
| GameMode pick range | `376EF80` | Unique matching old pick prologue; input-mode branch, owner at +8, Survival/Creative float return. Pointers at `F1AAEB0` / `F1AAF50`. |
| Native ray wrapper | `6DA5260` | Resolves player input mode, dispatches GameMode slot +50, returns float. |
| Crosshair ray call | `4E09C87` | Calls wrapper; result becomes xmm6, the ray length. |
| Entity caps | `4E0A275` / `4E0A27F` | Load 3.0 / 7.0 into xmm7; picker compares/mins occlusion distance against this cap. |
| Final validation call | `4E0A86C` → `21524D0` | rcx hit, rdx actor, xmm2 ray length, r9b adjustment. Hit type at +18; squared-distance check changes rejected hits to type 3. |
| Server block validation | `3F8429C`, `3F842B2`, `3F84406` → `376F020` | Vanilla maximum range calls surrounding block-distance validation and placement adjustment. |
| Ghost Hand branch | `4E0A2A8` → `4E0A31D` | xmm8 starts at ray length; conditional block computes distance to obstructing hit. Changing JA to JMP skips only that distance replacement. |

Reach uses five direct-call redirects, not overwritten function prologues or shared virtual-table entries. Small nearby RX tail-jump relays preserve each original function. Only the picker's two cap loads point to new RW float storage; shared game constants remain untouched. Disabled callbacks use the original functions and original cap values. A thread-local ray snapshot keeps block and entity distances separate, with a conservative entity limit when the camera's actor differs from the local player. VR-specific behavior remains untested.

All patch bytes and surrounding semantic checks must match before registration. The patch transaction opens/enumerates threads and changes page protection before pausing them, rechecks signatures and instruction pointers, writes all seven sites together, and restores protection in reverse order. A failed precondition leaves the instructions unchanged. Relay storage and callback state live until process exit, so shutdown toggles behavior off without freeing code that a game thread might still reach. No legacy player/inventory offsets are used.

Ghost Hand changes one opcode atomically and restores it on disable. Its player-only filter is deliberately absent from this adapter; it selects all native entity candidates. The old filter uses incompatible Level, Actor and resolver layouts.

## Menu mouse guard, night vision and Criticals (2026-12-12)

The installed build's `MouseDevice::feed` at `427530` has a 16-byte prologue containing only register pushes and stack adjustment. Its argument handling and action queue were inspected in `mouse-feed.asm`; raw-input dispatch is in `mouse-input.asm`. The menu guard uses the checked prologue to suppress native movement and presses, while forwarding button releases with a stationary pointer. This hook retains no actor or renderer pointer. Published relay/state storage stays alive until process exit and the client is pinned.

Wine's GameInput redistributable uses a background raw-input watcher, so moving focus or just showing a cursor is insufficient. The installed x64 `GameInputRedist.dll` imports `GetRawInputData`, `GetRawInputBuffer` and `GetCursorPos`. The guard replaces only matching import slots in Minecraft, GameInputRedist and Wine's gameinput shim, leaving user32 exports and the overlay's own imports unchanged. Size queries, API errors, raw-input record sizes/alignment, keyboard and HID records are preserved. Mouse records retain button-up flags but no movement/press/wheel payload. Game cursor polling is frozen and capture/warp requests are suppressed while the menu is open. A blocked ClipCursor call releases clipping on its calling thread only while this process is foreground; it does not clear another application's clip. SetCapture imports are also guarded. The compact menu is activatable, and creation/opening transfers focus once without stealing focus on each paint. This supersedes the no-activate popup. Opening also sends a bounded WM_CANCELMODE request to the game window to release capture owned by its window thread; releasing capture on the overlay thread alone does not release another thread's capture. Closing restores input before destroying the popup, so Wine's game-focus transition can recapture normally. Old clipping rectangles are never restored. Import slots are atomically published after their pages become writable; an atomic **load**, not compare-exchange, reads read-only slots.

The guard is rescanned on each menu opening to handle GameInput loading after injection. It remains active while a workspace transition hides the menu presentation. Closing disables it, optionally restoring a previously hidden cursor only while the game remains foreground and its window geometry is unchanged. Keyboard/controller movement is outside this mouse-only guard. Absolute devices, alternate GameInput versions, buffered events at the close boundary and device changes need manual validation.

Fullbright now redirects only eight `Actor::getEffect(16)` call sites in four render functions (`5390460`, `53E63C0`, `5AED350`, `71010F0`). Their checked instructions request effect ID 16 and call `BD10D0`. When enabled, these renderer-only queries receive a process-lifetime read-only effect view with duration -1, which selects the native full-strength, non-flashing night-vision branch. These callers only test the pointer and read duration at +4; they never insert, copy, destroy or call methods on the view. Effect ID 26 (Conduit Power), effect mutations and all non-render callers remain native. Disabling atomically restores real query results. No real potion is deleted or replaced, and no effect is sent to a server. This is client-side night-vision rendering, not a new entry/icon in the player's active status effects.

The gamma-entry patch and slider from the previous build have been removed. A game restart is required to replace that already-loaded DLL. The older gamma disassembly/evidence files remain historical records. Four current renderer disassemblies and `nightvision-critical-evidence.json` record the adopted query sites. Static review and compilation do not establish rendering-mode coverage.

Criticals relocates the original module's eight prerequisite branches into Player attack `2D2CF0..2D3AB2`. The first seven replacements remove prerequisite branches to `2D315E`; the last redirects to the original critical event at `2D3A0C`, which rejoins the native 1.5x multiplier at `2D3A79`. The positive-damage guard is unchanged. All site bytes, critical-event instructions and multiplier instructions are checked. One transaction publishes/restores all sites; it refuses current instruction pointers anywhere in the attack routine and retries at most three times. This check does not inspect call stacks suspended inside helper functions. Restore failure is logged and requires restart. Like the original global branch patch, this affects the shared Player attack routine, not just a captured local actor. Remote server validation is unchanged. `player-attack.asm` records the inspected current code.

An Anti-Knockback candidate was rejected during static review: a matching stack prologue at `3CB8E20` uses pointer arguments rather than the original knockback ABI. Anti-Knockback remains N/A; that prologue alone is not sufficient evidence for enabling it.

Reference material used for behavior and ABI, with each adopted address independently checked against the installed executable:

- [Original Ghostor Fullbright](<../../Source/Mod/src/modules/FullbrightModule.cpp>) and Xray/TerrainLighting code (read only).
- [BedrockOnLinux input notes](https://github.com/Wyze3306/BedrockOnLinux/blob/main/docs/BEDROCKMCP.md) and [BedrockMCP input companion](https://github.com/Wyze3306/BedrockMCP/blob/main/companion/bedrock_input.c) explain background GameInput input delivery. No MCP transport or synthetic-input feature was copied.
- [LeviLamina MouseDevice declaration](https://docs.levimc.org/LeviLamina/api/d2/d61/src-client_2mc_2deps_2input_2MouseDevice_8h_source.html) for the feed ABI.
- Historical gamma reference: [BedrockDynamicSDK current Camera profile](https://github.com/gamelist1990/BedrockDynamicSDK/blob/main/data/1.26.65.1/windows-x64/classes/Camera.json) for the gamma getter candidate. Upstream runtime claims concern other builds; they are not validation of this port.
- [BedrockDynamicSDK MobEffect profile](https://github.com/gamelist1990/BedrockDynamicSDK/blob/main/data/1.26.65.1/windows-x64/classes/MobEffect.json) for the effect-instance layout reference; renderer queries and duration handling were independently inspected.
- [Original Ghostor Criticals](<../../Source/Mod/src/modules/CriticalsModule.cpp>) for the eight prerequisite changes; original source remains read only.
- [Wine X11 mouse driver](https://github.com/wine-mirror/wine/blob/master/dlls/winex11.drv/mouse.c) for clipping/warp behavior; the installed Proton variant still needs manual validation.
- Microsoft [WM_CANCELMODE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-cancelmode) for releasing window-owned capture.
- Microsoft [GetRawInputData](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getrawinputdata) and [GetRawInputBuffer](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getrawinputbuffer) contracts.

Manual acceptance steps are in the root README. Build success and static instruction matches are not evidence of in-game correctness. Remaining movement and combat modules, mob ESP, inventory, navigation, chat and splash hooks still require separate ports.
