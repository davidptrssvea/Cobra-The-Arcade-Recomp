# Cobra The Arcade | CBR2 World Ver. B
**Windows x64 · Release Candidate 2 · Unofficial community project**

Start with [INSTALL.md](INSTALL.md). Setup builds a private, standalone installation from your own arcade card, hard disk and System 256 BIOS. It includes the build tools and runs offline. No previous installation is required.

## First game

Open **CobraLauncher.exe**, pick a player card and start solo. The default controls are:

| Action | Input |
| --- | --- |
| Insert one credit | 5 |
| Start | Enter |
| Aim and fire | Move the mouse and left-click |
| Leave cover | Hold the right mouse button |
| Return to cover | Release the right mouse button |
| Pause or resume | Esc |

Press **5 twice** to add the initial credits. On your first visit, choose **NO** when asked if you already have a card. At **Purchase**, press **5 twice more** to issue the virtual card. This uses arcade credits only. If you already have a card, select it in the launcher and follow the existing-card prompt instead.

## Display and controls

Start at 60 FPS. Higher output targets of 90, 120 and 144 FPS require sufficient GPU headroom and an appropriate display. Unlimited is experimental. The arcade simulation keeps its original timing. Low Latency and the latency display can help with tuning. Software timing does not measure the full delay to the screen.

Use the pause menu to test inputs, calibrate aim and set each player's crosshair. Check aim at the corners after changing aspect ratio. Leave recoil outputs off until you have configured compatible hardware. Two-player and LAN modes are beta. Use LAN only on a trusted local network.

With HD HUD enabled, the renderer builds higher-resolution versions of supported interface elements in memory as they appear. These use your local game textures. The launcher draws its own abstract background. Setup contains no game artwork, replacement texture packs, prebuilt game modules, BIOS, disk image, player cards or shader cache.

## Keep your progress

Use **Player Cards** to manage cards and backups. Before upgrading, close the game and launcher and make a separate backup of your cards folder, cobra.ini, launcher-presets.ini, cabinet.ini, sram.bin and any second-player data you use. Keep the old installation until you have verified your progress in the new one. RC2 has no public update feed.

Share only the original release package. Your installed directory contains private game data. For bug reports include the RC number, Windows version, GPU and driver, display mode, refresh rate, input device, stage and steps to reproduce. Remove personal paths and never attach game data or saves.

Third-party notices are in the installed licenses folder. All game names and trademarks belong to their respective owners.

## Arcade setup

Open **Settings > Arcade setup**. Light, Balanced and High set 720p, 1080p and 4K respectively. Each starts at 60 FPS. Change the frame cap afterwards if needed. The first run builds common pixel shaders and FXAA locally. Other shader variants compile as required. Keep the cache folder writable.

Select a profile for each gun. Sinden enables its frame by default. Choose Off, 100% or 150% independently per player. Gun4IR, AimTrak, Retro Shooter and OpenFIRE use the same Windows absolute mouse interface. Configure the gun in its vendor software first. Use left click for trigger and right click for pedal. For two players select the two light guns or two Sindens option at launch. Bind each gun to a distinct device if possible. Reconnect it to the same USB port. Reopen Arcade setup to refresh the list after changing hardware. Use X and Y trim for fine adjustments, then check the corners in Input Test.

Recoil tests require MAME / HOTR to be enabled. Each confirmed test generates a single 35 ms pulse for the selected player under the game name cobrata. Test one player at a time. The launcher cannot tell whether an external application or physical gun received the pulse.

Cabinet mode starts solo play in borderless mode with a black backdrop. Hold **Shift** when starting CobraLauncher.exe to edit settings again. Select an unused exit key. The launcher does not change Windows startup, Explorer or system power settings.

Both installation types store saves, settings and shader caches beside the game. Close both programs and move the entire installed folder to a writable local drive. Keep this folder private. To move only one card, select it before opening Arcade setup and export a .cbrpack file. Import validates the saved card and each version and uses a new slot. Keep your original archive. Card transfers take effect immediately.


## Installation type

Choose **Portable installation** to start with a folder beside Setup, or browse to a writable local drive. Choose a new folder name. Portable mode leaves a portable.txt reminder in that folder and never adds a Start menu shortcut. Close the launcher and game before moving the entire installation. Open CobraLauncher.exe from the new location and rebind USB devices if necessary.

Standard mode defaults to your local application folder and offers an optional Start menu shortcut. It also keeps cards and settings beside the game. If you move a standard installation, recreate its shortcut. Remove any shortcut manually when uninstalling.
