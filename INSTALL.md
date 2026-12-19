# Installing Cobra The Arcade RC2

Use Windows 10 or 11 x64, .NET Framework 4.8, a Direct3D 11 capable GPU and current graphics drivers. Use a short local NTFS path with write access. Allow at least 1 GiB of temporary space on the Windows drive and 5 GiB free at the destination for a prepared CHD. For the raw disk route, allow 50 GiB at the destination for conversion.

## Gather your own files

1. Put exactly one World Ver. B card dump matching **\*CBR2\*.bin.gz** in the source folder. Keep it compressed. An example filename is `NM00021 CBR2, Ver.B a026081331195a.bin.gz`.
2. Locate your uncompressed 2 MiB System 256 BIOS **r27v1602f.8g**. Its SHA-256 is `5ec8cacdc07583691e12d8260be8359c43980429edd455878508faa5d0644ed0`.
3. Choose one disk method below. Both require the CBR1-HA hard disk for this revision.

| Disk method | What to select in Setup |
| --- | --- |
| Prepared CHD | Select your matching **disk.chd**. No disk converter is needed. |
| Compressed raw dump | Select the compressed **.img.gz** file directly. Setup verifies and runs the included converter offline. |

The supported CHD v5 is 2,093,274,714 bytes with SHA-256 `4adb9af30fb9b39cb94c9784f1f01285fc93dcd51f37996e1494ea9b0dcd4a55`. A different compression layout may have a different hash. In that case use the raw route. The decompressed raw disk is 40,060,403,712 bytes with SHA-1 `4ed11baaef9ea51afba72390e363c19df21984d6`.

## Run Setup

1. Extract the release ZIP. Verify the unsigned installer against SHA256SUMS.txt using PowerShell in the extracted folder with `Get-FileHash .\Cobra-The-Arcade-Windows-Setup.exe`. Run only a copy from a trusted source.
2. Open **Cobra-The-Arcade-Windows-Setup.exe** as a normal user. Select the card folder, BIOS and disk image.
3. Enter a **new folder name** under an existing directory. Do not create the final folder yourself. Setup will refuse to replace an existing installation.
4. Click **Install**. Leave Setup open while it compiles both game modules and checks the files. This can take several minutes. Raw conversion takes longer. No system Python or compiler installation is needed.
5. After completion, open **CobraLauncher.exe** in the new folder. See [README.md](README.md) for controls and virtual card setup.

The bundled converter is the unmodified Windows x64 `chdman.exe` from MAME 0.272. See `licenses/chdman` after installation or `CHDMAN-NOTICES.zip` in the release for copyright and license details. The complete corresponding source is available separately as `mame0272s.exe` in the same release. Neither file is required for installation.

## If installation stops

Check the revision and hashes above. Keep the card and raw disk compressed and the BIOS uncompressed. For build errors check disk space, the Microsoft Visual C++ x64 runtime and the installer checksum. Retry using a short path. Setup reads your original files and writes the installation separately.

To uninstall, close the launcher and game, back up your progress and remove only the installation folder. Keep your original dumps.


## Installation type

Choose **Portable installation** to start with a folder beside Setup, or browse to a writable local drive. Choose a new folder name. Portable mode leaves a portable.txt reminder in that folder and creates no shortcuts. Close the launcher and game before moving the entire installation. Open CobraLauncher.exe from the new location and rebind USB devices if necessary.

Standard mode defaults to your local application folder and lets you choose **Create a desktop shortcut**, **Create a Start menu shortcut**, both or neither. Both shortcuts open CobraLauncher.exe. Setup keeps existing shortcuts. It also keeps cards and settings beside the game. If you move a standard installation, recreate its shortcuts. Remove any shortcut manually when uninstalling.
