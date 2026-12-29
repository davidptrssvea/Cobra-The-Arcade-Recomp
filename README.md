# Cobra The Arcade Recomp

CBR2 World Ver. B · Windows x64 · Release Candidate 9 · Unofficial community project

**Our most advanced and feature-complete arcade recomp yet.**

Step out of cover, line up a Psycho-Gun shot and duck back just before the return fire hits. Play at your desk with a mouse, give a friend a second screen, or build a two-gun cabinet with independent aim calibration and recoil.

**4K · 144 FPS solo output · 21:9 Solo · Fullscreen split-screen · HD HUD · Virtual Psycho-Gun Cards**

## Verifying Windows downloads

Microsoft Defender SmartScreen may warn about a new or unsigned build. Download from [this project's Releases](https://github.com/davidptrssvea/Cobra-The-Arcade-Recomp/releases). In PowerShell, run `Get-FileHash .\YOUR-FILE -Algorithm SHA256` with the actual filename and compare it with the matching SHA-256 entry. If it differs, do not run the file.

For files with a GitHub build attestation, use `gh attestation verify .\YOUR-FILE -R davidptrssvea/Cobra-The-Arcade-Recomp` and check the reported workflow and revision. Older releases may have checksums only. Neither check is a Windows publisher signature or a guarantee of safety.

## v0.2.0-rc9 | Local co-op keyboard pedals

Open **Settings > Arcade setup > Local co-op pedals** to assign a keyboard key to each player. Save the settings before starting Two Players. This update requires both the RC9 launcher and the RC9 game executable. Install into a new folder and back up your cards and settings before upgrading.

## Disk compatibility · MAME CHD support

Setup supports the original 40,060,403,712-byte layout and checks the 41,110,142,976-byte layout automatically. Select your compatible standalone `cbr1-ha.chd` directly. Setup checks the disk data and automatically recompresses a private copy if needed. The original stays untouched. See [CHD requirements](INSTALL.md#can-i-use-a-mame-chd). The RC9 game executable recognizes both disk layouts.

## v0.2.0-rc7 · Windowed launcher and settings artwork

The launcher and settings now share a centered, regular window. You can bring other apps in front of it. Your in-game display mode stays independent.

Use **Artwork** on the home screen to change the launcher background. You can also choose and reset a separate settings image. Restoring the default artwork keeps your gameplay settings.

For an existing RC6 installation, close the game and launcher, then extract **Cobra-RC6-to-RC7-Launcher.zip** beside CobraWorld.exe and replace CobraLauncher.exe. Use the full setup for a new folder.

Game files are not included.

## Portable installation

Setup remembers your Start menu and desktop shortcut choices while you switch between portable and standard installation. Portable mode leaves both shortcuts off. To move the game, close it and copy the entire installation folder to a writable location.

![Cobra launcher background](https://raw.githubusercontent.com/davidptrssvea/Cobra-The-Arcade-Recomp/v0.2.0-rc7/installer/launcher/orbit.png)

## Dual audio

**Hear Cobra in Japanese and follow the story in English.** Open **Settings → Voices (English subtitles)**, choose **Japanese**, then **Save settings** and start a new session. Switch back to **English** the same way. Your choice is saved locally and in your settings profiles.

Both tracks come from your own **CBR2 World Ver. B** disk. No separate Japanese dump or voice pack is needed. The game keeps the World video, menus and existing English captions while matching their timing to the Japanese dialogue.

**Experimental.** All 38 movies with timed dialogue were checked against the Japanese tracks. A few English captions span short pauses between Japanese lines. Scenes without original captions remain uncaptioned. Some gameplay callouts may still be in English. The in-game check covered Story 1-1. A full live playthrough is still pending.

## Widescreen and local co-op

**See more of the fight.** In Story 2-2, watch enemies come into view on either side of the cockpit. The experimental **21:9 Solo** camera opens up the sides of the 3D scene while keeping the same vertical field of view. Menus and movies stay centered in 16:9.

**Put two players on one big screen.** Choose **Two Players → Display layout** on a shared display. **Fill** stretches each view to cover its half without cropping. **Fit** keeps the original proportions with bars where needed. **Windowed** opens two separate windows. The launcher remembers your choice. Player 1 is on the left and Player 2 is on the right.

**Two fixes for widescreen players.** In 16:9 and 21:9, the cockpit frame in Story 2-2 now reaches the edges. The instruments appear wider, especially in 21:9. During the Ironhead fight in Story 3-1, brief gaps in camera or HUD updates no longer immediately switch the view back to a narrower format.

**Already using RC2?** This update changes both the launcher and the game runtime. Back up your cards and settings before installing into a new folder. Keep the old folder until you have checked your progress. Setup still detects the BIOS and disk image next to the program card when there is a single matching image.

[Install RC9](INSTALL.md) · [First game](#first-game) · [Set up a cabinet](#arcade-setup) · [Build from source](https://github.com/davidptrssvea/Cobra-The-Arcade-Recomp/blob/main/BUILD.md)

## Give Player 2 a screen of their own

Put both views side by side on one monitor, give each player a display, or link two PCs over **LAN**. Pair two light guns, two mice or two XInput controllers. Playing with one mouse and one gamepad? There's a preset for that too. Local two-player and LAN play are in **beta**.

For keyboard pedals, open **Arcade setup → Local co-op pedals**, select a different key for each player and click **Save arcade settings** before starting Two Players. D0–D9 refer to the top row and NumPad keys use the numeric keypad. Mouse button 2 and controller pedals still work. With mouse and keyboard, choosing a P2 key replaces Right Shift and Space. Choose **Default** to restore the previous controls. Esc pauses both players. Solo and LAN bindings are unchanged.

Select **Start both**, then follow the on-screen instructions to enter **Link Play** on both sides. The shared-screen layout leaves dual-monitor and LAN play unchanged. Check both players' aim in **Input Test** after switching layouts.

## Ultrawide solo play (experimental)

In **Settings**, choose **21:9 Solo** under **Aspect ratio**, save and start a solo game. The camera widens during supported gameplay. Menus and videos keep the 16:9 presentation with side bars on an ultrawide display. On a 16:9 monitor, expect bars above and below the wider gameplay view. Check aim after switching. If you see objects appear late at the edges or unexpected aspect changes, switch back to **16:9 Safe**.

An automated 3440 × 1440 test reached the ranking screen after all ten areas. We then retested the cockpit and Ironhead fixes in 2560 × 1440 and 3440 × 1440. These accelerated checks covered gameplay and framing. Performance and physical light gun alignment depend on your setup.

## Dual Audio (experimental)

In **Settings**, choose **Voices (English subtitles)**, select **English** (default) or **Japanese**, then choose **Save settings**. Start a new session to apply the change. The launcher remembers the choice in cobra.ini and in saved profiles.

Japanese mode uses the voice bank and movie audio on your own CBR2 World Ver. B disk. The picture, menus and existing captions stay in English. Subtitle timing follows the Japanese dialogue. Some English captions cover two shorter Japanese lines. Clips without captions in the World release still have no subtitles. Shared effects and unverified arcade callouts may sound the same in either mode. The original disk is read-only.

## From a 4:3 CRT to a 4K display

Go for the original **4:3** look with one of six CRT filters, or fill a modern screen with **16:9 Safe**. Turn on **HD HUD** and RC9 builds sharper interface elements from your own game textures as you play, preserving transparent edges.

In solo play, choose **60, 90, 120 or 144 FPS** or try experimental **Unlimited**. Generated frames above 60 FPS keep motion smooth while the arcade simulation runs at its original 60 Hz. Switch on **Low Latency** and use the built-in meter to compare settings.

> **RC2 in action — Story 4 at 4K**
>
> **144.00 FPS** average output · **13.68 ms** longest presentation interval · **0** audio buffer underruns
>
> Measured over 103 seconds on one PC with a warm shader cache, Low Latency and VSync. This was a targeted test of software output.

## Build your own light gun cabinet

- **Five gun profiles** — Sinden, Gun4IR, AimTrak, Retro Shooter and OpenFIRE, with adjustable Sinden borders and USB reconnection support.
- **Two independent sights** — Bind and calibrate each gun separately. Adjust crosshair style, size and thickness, or hide the cursor and crosshair completely for either player.
- **Per-player recoil tests** — Send a single pulse to P1 or P2 through MAME / HOTR using the `cobrata` identifier. Physical compatibility still needs testing across gun and recoil setups.
- **Cabinet Mode** — Boot straight into borderless solo play with a black backdrop and your choice of exit key. Open the arcade Test Menu with **F8**, use **F9** for Service and **F10** to confirm. Select **EXIT** to save.
- **Controller options** — Play with a gamepad or try experimental gyro aiming on a compatible controller.

## Keep your unlocks and practice any story

Save progress and unlocks to a **virtual Psycho-Gun Card**. Each card keeps up to **20 automatic backup versions** alongside your manual copies. Restore an earlier version into a new slot or export the whole history to take it to another PC.

Want another shot at Story 5? **Practice** gives you a temporary card with **all five stories** open. Pick Cobra or Lady, jump straight into the fight and keep your regular card untouched.

## Take the arcade with you

Choose **Portable installation** to keep the game, cards, settings and shader cache together in one movable folder. Start with a Light, Balanced or High graphics preset, then fine-tune the picture in Window, Borderless or Fullscreen mode.

## Support the project

The optional **Buy me a coffee** button in the launcher opens the project’s Ko-fi page in your browser.

Enjoying Cobra The Arcade? If you'd like to help me keep testing light guns, chasing down frame drops and bringing more arcade games to PC, you can [buy me a coffee on Ko-fi](https://ko-fi.com/sveakungen). Every contribution is optional. Thanks for playing and sharing your feedback!

## Get started

See [the three required files and all four Setup fields](INSTALL.md#three-files-four-fields). Under **Program card**, choose **File** for `NM00021.ps2` or `NM00021 CBR2, Ver.B a026081331195a.bin.gz`, or **Folder** to scan the containing directory. Setup accepts raw and gzip-compressed cards. Player cards are created in the game. Keep the BIOS and one disk image beside the program card and Setup will fill in both paths when you select the folder. Setup builds a private, standalone installation from your own arcade card, hard disk and System 256 BIOS. It includes the build tools and runs offline. No previous installation is required. Setup includes the offline disk converter. Select your CBR1-HA `.chd` or `.img.gz` file directly. No separate converter download is needed.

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

To insert a saved card manually, select it in the launcher and start solo. Press **F7** at the title screen before adding credits to stop automatic insertion. Press **F6** when you want to insert the card. F7 cannot remove a card already in use. After Game Over, wait for the game to eject it before pressing F6 again.

## Display and controls

Start at 60 FPS. Higher output targets of 90, 120 and 144 FPS require sufficient GPU headroom and an appropriate display. Unlimited is experimental. The arcade simulation keeps its original timing. Low Latency and the latency display can help with tuning. Software timing does not measure the full delay to the screen.

Use the pause menu to test inputs, calibrate aim and set each player's crosshair. Check aim at the corners after changing aspect ratio. Leave recoil outputs off until you have configured compatible hardware. Two-player and LAN modes are beta. Use LAN only on a trusted local network.

With HD HUD enabled, the renderer builds higher-resolution versions of supported interface elements in memory as they appear. These use your local game textures. The launcher draws its own abstract background. Setup contains no game artwork, replacement texture packs, prebuilt game modules, BIOS, disk image, player cards or shader cache.

## Keep your progress

Use **Player Cards** to manage cards and backups. Before upgrading, close the game and launcher and make a separate backup of your cards folder, cobra.ini, launcher-presets.ini, cabinet.ini, sram.bin and any second-player data you use. Keep the old installation until you have verified your progress in the new one. RC9 has no public update feed.

Share only the original release package. Your installed directory contains private game data. For bug reports include the RC number, Windows version, GPU and driver, display mode, refresh rate, input device, stage and steps to reproduce. Remove personal paths and never attach game data or saves.

The bundled converter is the unmodified Windows x64 `chdman.exe` from MAME 0.272. See `licenses/chdman` after installation or `CHDMAN-NOTICES.zip` in the release for copyright and license details. The complete corresponding source is available separately as `mame0272s.exe` in the same release. Neither file is required for installation. Third-party notices are in the installed licenses folder. All game names and trademarks belong to their respective owners.

## Arcade setup

Open **Settings > Arcade setup**. Light, Balanced and High set 720p, 1080p and 4K respectively. Each starts at 60 FPS. Change the frame cap afterwards if needed. The first run builds common pixel shaders and FXAA locally. Other shader variants compile as required. Keep the cache folder writable.

Select a profile for each gun. Sinden enables its frame by default. Choose Off, 100% or 150% independently per player. Gun4IR, AimTrak, Retro Shooter and OpenFIRE use the same Windows absolute mouse interface. Configure the gun in its vendor software first. Use left click for trigger and right click for pedal. For two players select the two light guns or two Sindens option at launch. Bind each gun to a distinct device if possible. Reconnect it to the same USB port. Reopen Arcade setup to refresh the list after changing hardware. Use X and Y trim for fine adjustments, then check the corners in Input Test.

Recoil tests require MAME / HOTR to be enabled. Each confirmed test generates a single 35 ms pulse for the selected player under the game name cobrata. Test one player at a time. The launcher cannot tell whether an external application or physical gun received the pulse.

Cabinet mode starts solo play in borderless mode with a black backdrop. Hold **Shift** when starting CobraLauncher.exe to edit settings again. Select an unused exit key. The launcher does not change Windows startup, Explorer or system power settings.

Both installation types store saves, settings and shader caches beside the game. Close both programs and move the entire installed folder to a writable local drive. Keep this folder private. To move only one card, select it before opening Arcade setup and export a .cbrpack file. Import validates the saved card and each version and uses a new slot. Keep your original archive. Card transfers take effect immediately.


## Installation type

Choose **Portable installation** to start with a folder beside Setup, or browse to a writable local drive. Choose a new folder name. Portable mode leaves a portable.txt reminder in that folder and creates no shortcuts. Close the launcher and game before moving the entire installation. Open CobraLauncher.exe from the new location and rebind USB devices if necessary.

Standard mode defaults to your local application folder and lets you choose **Create a desktop shortcut**, **Create a Start menu shortcut**, both or neither. Both shortcuts open CobraLauncher.exe. Setup keeps existing shortcuts. It also keeps cards and settings beside the game. If you move a standard installation, recreate its shortcuts. Remove any shortcut manually when uninstalling.
