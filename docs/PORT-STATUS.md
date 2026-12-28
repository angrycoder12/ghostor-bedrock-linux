# Port status — 2026-12-27

Implemented:

- Separate Linux source/build/package; original `ghostor bedrock` remains untouched.
- BedrockOnLinux runtime/prefix discovery, pinned package hashes, compatible-process filtering, native Wine injector, startup acknowledgement, duplicate rejection and diagnostic logging.
- Session discovery checks the program in Wine's first argument, including quoted paths and packed Windows command lines. This excludes the [BedrockOnLinux start.exe waiter](https://github.com/Wyze3306/BedrockOnLinux/blob/main/bol/prefix.py) while keeping separate Minecraft processes distinct. The multiple-session message lists the matching Linux process IDs.
- The arrow HUD is active in-world on 1.26.65.1 and 1.26.71.1. The click menu and its mouse guard are temporarily disabled. Ctrl + Right expands one module inline and Ctrl + Left collapses it. Right changes the selected setting or module. Every module has a saved toggle key. ArrayList can show the assigned keys. Left returns to the category list. WebKit draws the menu text, selection and ArrayList. Cairo paints the rounded background behind the text on each frame and clears the gaps without changing the X11 window’s shape. Scrolling stays inside the rounded outline. Wine applies its own outline before showing or resizing its fallback menu.
- ArrayList and navigation have dedicated non-activating HUD windows. World entry refreshes the saved list and retries its placement while the game finishes loading. PlayerESP leaves both HUD rectangles clear.
- On Resume Game the HUD rebuilds its contents and acknowledges a fresh frame after painting. Two delayed restacks reuse the existing rows. Wine keeps its own panels until then.
- Gui → HideChat filters the chat panel visibility binding. On combat uses the local player attack action and checks player membership. Duration ranges from 1 to 30 seconds and defaults to 10. Each new player hit restarts the timer. Changing the duration preserves the last hit time while the timer is active. Custom HUD packs that replace this binding may ignore HideChat.
- Movement → Speed and Jetpack share the checked local movement callback. Jetpack takes precedence and follows the local aim. Freecam suspends both. Older profiles that selected Speedometer skip the new Jetpack setting when restored.
- Gui → ArmorHUD reads only local equipment, with per-slot percentage or bar settings. It uses the existing player observation callback. A version check gates layout access, and the game thread publishes only display data. The slot order and item representation were compared with LeviLamina’s [armor slots](https://docs.levimc.org/LeviLamina/api/d5/d78/ArmorSlot_8h_source.html), [equipment component](https://levimc.org/LeviLamina/api/d6/d68/ActorEquipmentComponent_8h_source.html) and [item stack](https://levimc.org/LeviLamina/api/d3/de7/ItemStackBase_8h_source.html). Each executable was checked separately. Durability uses the remaining fraction of the maximum, consistent with the [Bedrock durability API](https://learn.microsoft.com/en-us/minecraft/creator/scriptapi/minecraft/server/itemdurabilitycomponent). The Wine test uses synthetic equipment. Live in-game readings still need confirmation.
- Speedometer displays horizontal speed and optional vertical speed in the arrow HUD. It resets on world changes and discards stale samples.
- EntityReach, BlockReach and Ghost Hand use separate checked layouts on both builds. Ghost Hand applies to all entities.
- Fullbright now supplies night vision to eight checked rendering queries across four render functions. Gamma and real player effects are untouched; disabling returns to real effect queries without restoring code. The previous gamma slider is removed.
- Freecam moves the render camera using local movement input, preserves normal mouse look, and saves speed and keybind. The default toggle is backslash/pipe. The camera setup holds the initial eye, target and inverse offset during chunk and vertical section preparation. It supplies the negative flying position before the renderer copies its transforms. The draw pass and PlayerESP use the same eye. During flight the player camera uses Bedrock’s full section grid when the installed build passes the traversal checks. Native mesh scheduling and server unloads still apply.
- Xray filters vanilla terrain shapes on the render thread. Ores and liquids keep their own geometry and textures. Night vision and an ore-only ambient occlusion override brighten the ore faces. Redraws start at the loaded area during Freecam.
- Criticals shows a descent cue using actual player movement and crosshair information. The original eight branch changes are optional under Local damage. Remote damage is server-controlled.
- AutoSprint sends the mapped Left Ctrl scan code after a configurable delay of 0 to 250 ms of eligible forward movement, with 50 ms as the default. The old raw-input diagnostic depended on the click menu and is disabled.
- The previous Airjump build still snapped back in single-player. The integrated simulation lookup now follows the jump request context to the correct registry in both builds. Logs distinguish player matching from observing a native jump cooldown. Single-player behavior still needs in-game confirmation.
- PlayerESP projects all twelve edges of each tracked player’s 3D bounds on both supported builds. A single click-through X11 canvas draws all boxes together without an extra player-count or distance limit. The first-person view uses the native camera FOV. A new world or a detected teleport clears interpolation and refreshes the X11 canvas with the next valid projection.
- Arrow HUD changes persist per Wine prefix, including module on/off states, numeric options, switches, shortcuts and navigation position. Version 3 saves the selected module and option by name. Shutdown cleanup does not overwrite the profile.
- Final reach checks restore the normal distance for disabled categories. Ghost Hand and Criticals remain marked active if restoring native behavior fails, so users can retry.
- Input cleanup now runs outside gameplay and while modules are disabled; generated sprint input bypasses Ghostor keybind processing. Failed cursor queries clear stale gameplay readiness.
- HTML launcher and arrow HUD rendered on Linux with WebKitGTK, with PyQt6 and Wine fallbacks. Triggerbot shows CPS and sends the press and release on separate input frames after a final entity pick. Source rebuilds are delivered through the existing desktop installer.
- A native patch transaction that rejects incomplete thread enumeration or unsafe instruction pointers, prepares protections before suspension, publishes all sites together and retains callback storage for process lifetime.
- Unavailable wrappers for all other current-version gameplay modules; old layouts are not enabled by widening the host allowlist.

Validation:

- Current movement adapters use separate layout checks for each installed executable. The Wine checks use private samples in a disposable prefix. Gameplay remains unverified.
- Earlier launcher/injector/menu builds passed seven Python tests and twenty C++ tests. Those results do not validate the new gameplay adapters or latest compact GUI. Historical logs remain in `validation/`.
- The click menu is excluded from normal use after the user reported problems on opening it.

Remaining:

- Check Freecam by flying sideways past a player mining a block with PlayerESP on. Compare the model, block cracks and wireframe against stationary landmarks. Descend several sections into a cave within the starting render distance, then ascend and repeat. Watch the lower layers and frame times. Fly beyond the initial view distance, look back and return. Check camera reset after changing worlds and toggling the module.
- Check ore shading underground with Fullbright off and on. Toggle Xray during flight and compare the same ore and surrounding terrain after the chunks redraw.

- Manual acceptance of EntityReach/BlockReach, separation of their ranges, restoration on disable, Survival/Creative, world transitions and Ghost Hand occlusion behavior.
- Manual acceptance of night-vision Fullbright, Criticals, and cycling module settings in the arrow HUD.
- Manual acceptance of AutoSprint with default bindings, sneak, physical Ctrl ownership, module disable, inventory/chat and workspace changes. Remapped bindings and controllers remain unsupported.
- Manual acceptance of Airjump in a local world, loss of focus, holding Space, and changing worlds. Confirm the saved module states, values, switches and selected row survive restarting Minecraft.
- Check ArrayList after switching worlds with the same Minecraft window and when PlayerESP is enabled. Verify that leaving it off also persists. Check the Speedometer readout while standing, running, jumping and landing.
- Check PlayerESP in first person with more than twelve players in view. Inspect connected corners, close passes, screen edges and alignment while sprinting, resizing or changing FOV. Confirm that switching worlds clears the old boxes.
- Anti-Knockback, Phase, mob ESP, ChestESP, Autotool, deathposition and Baritone ports.
- Ghost Hand player-only filtering; native AutoTotem adapter (absent upstream); chat and splash hooks.
- GUI refinement, Flatpak attachment and ARM hosting.

See `native-1.26.65.1/README.md` for exact relocation evidence. This remains an incomplete client port; do not interpret an available menu toggle or successful compilation as in-game validation.
