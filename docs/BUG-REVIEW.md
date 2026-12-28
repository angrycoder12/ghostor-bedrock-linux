# Linux integration bug review — 2026-12-07

Scope: the Linux launcher, native Wine injector, host-version gate and menu renderer. This is not a claim that all inherited gameplay code has been audited or ported.

## Current rendering investigation

The December 6 live captures show nine mapped X11 panels while only some appear in the image. Hyprland also reports individual Ghostor panels as independent floating desktop windows. Recreating those popups did not resolve the user's missing-panel report. The follow-up implementation uses `WS_CHILD` panels parented to Minecraft, with client-relative coordinates; the actual-desktop preview showed all seven categories after three hide/restore cycles. The child-window package passed all 20 C++ tests and the desktop preview exited cleanly, but live Minecraft testing exposed flashing as game frames overwrite the GDI child content. It is superseded by a single compact, opaque menu surface outside the game presentation surface; validation is pending. The tests now check the actual parent/child relationship as well as visibility and input.

The workspace and focus fixes below address real code paths, but their earlier passing tests did not establish correct compositor rendering. The previous recovery build is therefore not considered a confirmed visual fix.

## Fixed code defects

- **Child-window shutdown hang:** parent notifications are disabled for the panels, and shutdown dispatches GUI messages while joining the renderer thread. The regression host now pumps its event queue during focus transitions instead of sleeping with a blocked GUI thread.

- **Partial menus after workspace changes:** rendering now requires an active, foreground overlay. A queued paint after close/focus loss cannot reopen the compact HUD. Losing focus suspends the open Linux menu and releases its cursor/capture state; returning restores the menu. Panel windows are recreated on resume to avoid reusing compositor surfaces that were unmapped. Regression coverage repeatedly changes focus, forces paints while hidden, and checks all nine windows (seven categories plus header/footer) return. All 20 C++ tests passed (`validation/wine-tests-workspace.log`). The actual-desktop preview repeatedly lost foreground while Minecraft was running, so it did not validate the visual result; live-game validation is pending.

- **Menu dismissed by pointer movement:** panel windows now use `WS_EX_NOACTIVATE` and return `MA_NOACTIVATE`. While the menu is open, an absent/desktop Wine foreground may fall back to the actual window under the pointer; another known foreground application suspends the menu. The standalone preview no longer bypasses the focus logic. All 20 C++ tests passed after this change, including panel mouse activation/movement checks. Live confirmation of this follow-up fix is pending.

- **Black/pink backdrop and white panel artifacts:** color-key, alpha and shaped full-size windows failed on this desktop. The current-version renderer now displays separate ordinary popup windows for panels, header, footer and HUD cards; its full-size controller remains hidden. A standalone preview was visually checked on the actual desktop. The final build initialized in the live game without an immediate process exit; the user confirmed opening/closing with Insert but reported dismissal on mouse movement, addressed by the follow-up focus change above.
- **Scrolling into the fixed header:** category drawing and hit targets are clipped below the header and above the footer. The split-menu test compares header pixels before/after scrolling.
- **Lost panels after window destruction:** `WM_NCDESTROY` clears stored handles; presentation recreates missing panels. Game-window discovery excludes the client's own panel windows.
- **Excess CPU when Wine's DwmFlush returns immediately:** the render loop now enforces a minimum frame interval.
- **Concurrent duplicate attachment:** a per-target named mutex protects the entire injection transaction, in addition to detecting an already mapped client. The disposable self-test verifies contention rejection.
- **Silent module-enumeration failure:** the injector refuses attachment when the initial module snapshot cannot be read.
- **Partial build publication:** all binaries and their pinned hashes are built in staging before replacing the distribution; a build lock serializes publishers. Individual files are atomically replaced, with the manifest last. An attachment racing publication can fail checksum validation and should be retried after the build finishes.
- **Shared test-prefix collisions:** each self-test owns a unique temporary prefix and stops only that prefix's Wine server.
- **Malformed launcher settings:** invalid object/path types now produce an actionable error rather than a traceback.
- **Lost timeout diagnostics:** partial injector output is saved before reporting a helper timeout.
- **Toolchain paths containing spaces:** Windows SDK compiler/linker flags are quoted; the SDK now lives under the project rather than temporary storage.

## Validation and remaining limits

Seven Python tests cover discovery, PE validation, process filtering, runtime environment, settings failures, prefix isolation and timeout logging. Twenty Windows C++ tests cover inherited policies and the new compatibility/menu boundaries. The native self-test covers remote loading, startup reporting, unsupported-host rejection, checksum mismatch and duplicate/concurrent attachment. Logs are in `validation/`.

The installed build now has separate experimental reach and Ghost Hand adapters. Other gameplay callbacks, chat and splash hooks remain disabled because their original native addresses and object layouts target a different executable. The old-layout renderer and original gameplay hooks have not been validated on this Linux desktop. Fullscreen transitions, display scaling changes and game-window recreation still need live coverage beyond the automated tests.

All 239 files recorded in the original project's baseline were checked and remain unchanged. Changes are confined to `ghostor bedrock linux`.

Focus API references: [GetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getforegroundwindow) documents a possible null foreground during activation changes; [WM_MOUSEACTIVATE](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-mouseactivate) documents preserving mouse messages without activating the window.


## Native port follow-up — 2026-12-07

Static review found legacy reach failure paths that publish vtable callbacks before all patches succeed, free a trampoline without draining callbacks on those failures, and omit freeing the final trampoline on several exits. Several old suspension helpers also silently skip threads they cannot open. Those legacy implementations remain disabled on 1.26.65.1. The new reach adapter avoids their installation path: it prepares all seven call/cap changes before one checked transaction, refuses inaccessible threads, never retains Module pointers in callbacks, and keeps published storage alive. It also handles zero slider direction without decrementing. No runtime tests were run by request.
