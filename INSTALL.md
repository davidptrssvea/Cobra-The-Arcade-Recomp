# Installing Cobra The Arcade RC7

Use Windows 10 or 11 x64, .NET Framework 4.8, a Direct3D 11 capable GPU and current graphics drivers. Use a short local NTFS path with write access. Allow at least 1 GiB of temporary space on the Windows drive and 5 GiB free at the destination for a compatible CHD. For the raw disk route, allow 50 GiB at the destination for conversion.

Both voice tracks are on the World disk. After installation, select **Settings > Voices (English subtitles) > Japanese** in the launcher and choose **Save settings**. English is the default.

## Three files, four fields

**Program card** is the original CBR2 World Ver. B arcade card. Click **File** to select it directly or **Folder** to scan the folder containing it. The installer accepts raw or gzip-compressed cards with ECC (8,650,752 bytes uncompressed). You can leave the filename and compression as they are.

### Example with a prepared disk

```text
NM00021/
    NM00021.ps2
    NM00021.chd
```

Choose **File → NM00021.ps2** or **Folder → NM00021**. Setup detects the CHD. Browse for your System 256 BIOS if it is stored elsewhere. Leave any `proverb.elf`, `sram.bin`, `title.txt` and `.acgame` files alone. You do not need to select them or create a player save.

### Example folder layout

```text
Arcade files/
    NM00021 CBR2, Ver.B a026081331195a.bin.gz
    r27v1602f.8g
    NM00021 CBR1-HA (HDD).img.gz
```

**Quick setup** — Put all three files in the same folder and select it with **Folder** next to **Program card**. Setup fills in the BIOS and hard disk paths automatically. Check the detected files, confirm the destination and click **Install**.

Setup looks in that folder only. It recognizes the BIOS by its name and looks for one disk image. If both formats or multiple disk images are present, choose the correct image manually. Changing the card folder refreshes automatically detected paths and preserves manual selections. Setup verifies the file contents during installation.

If you already have a compatible `cbr1-ha.chd` or `disk.chd`, use it in place of the `.img.gz` file. You need only one disk image. The BIOS and disk may also be in separate folders.

| Setup field | What to select |
| --- | --- |
| 1. Program card | Choose a `.ps2`, `.bin`, `.ps2.gz` or `.bin.gz` file, or the folder that contains it. You can also paste a path. |
| 2. System 256 BIOS file | Select `r27v1602f.8g` (2 MiB, uncompressed). |
| 3. Hard disk file | Select `NM00021 CBR1-HA (HDD).img.gz` or a compatible `cbr1-ha.chd` or `disk.chd`. Setup includes the converter. |
| 4. New installation folder | Keep the default or choose an existing parent directory. Setup creates a new `CBR2-World` folder. Leave that final folder uncreated. |

**CBR2 and CBR1-HA are the correct pairing.** The World Ver. B program card says **CBR2**. The compatible hard disk says **CBR1-HA**. A **CBR1** program card will not work. Renaming it or creating an empty folder cannot supply the missing program data.

### If Setup cannot find the card

- Check your own arcade backup for `NM00021 CBR2, Ver.B a026081331195a.bin.gz`. This is an example of a matching name. Setup checks the contents too.
- Leave the raw disk as `.img.gz`. If files came in a ZIP, extract the outer ZIP first.
- If there are multiple card files, use **File** to select the correct one directly.
- If your backup contains only the HDD and BIOS, you still need the program card dump from your own CBR2 World Ver. B arcade hardware. Setup cannot generate it.

## File verification

The SHA-256 of `r27v1602f.8g` is `5ec8cacdc07583691e12d8260be8359c43980429edd455878508faa5d0644ed0`.

### Can I use a MAME CHD?

Select your standalone **CBR1-HA CHD v5** directly, for example `cbr1-ha.chd`. Setup recognizes the disk by its data, regardless of filename. It copies the reference build directly or uses the bundled chdman to recompress a private copy into 64 KiB zlib blocks. No raw export or manual conversion is needed. Leave Setup open while it converts and verifies the disk. Your original stays unchanged.

Check **Data SHA1** in `chdman info -i cbr1-ha.chd`. It must be `4ed11baaef9ea51afba72390e363c19df21984d6` for the supported 40,060,403,712-byte image with 512-byte sectors. The overall CHD SHA1 and compressed file size can differ. The block size must divide 65,536 or be a multiple of it. Parent-dependent images, different disk contents and damaged files are unsupported. If conversion fails, check free space and run `chdman verify -i cbr1-ha.chd`. You can also use your matching original `.img.gz` instead.

## Run Setup

1. Extract the release ZIP. Verify the unsigned installer against SHA256SUMS.txt using PowerShell in the extracted folder with `Get-FileHash .\Cobra-The-Arcade-Windows-Setup.exe`. Run only a copy from a trusted source.
2. Open **Cobra-The-Arcade-Windows-Setup.exe** as a normal user. Choose the program card file or folder, check the detected paths and browse for any missing files.
3. Enter a **new folder name** under an existing directory. Do not create the final folder yourself. Setup will refuse to replace an existing installation.
4. Click **Install**. Leave Setup open while it compiles both game modules and checks the files. This can take several minutes. Raw conversion takes longer. No system Python or compiler installation is needed.
5. After completion, open **CobraLauncher.exe** in the new folder. See [README.md](README.md) for controls and virtual card setup.

The bundled converter is the unmodified Windows x64 `chdman.exe` from MAME 0.272. See `licenses/chdman` after installation or `CHDMAN-NOTICES.zip` in the release for copyright and license details. The complete corresponding source is available separately as `mame0272s.exe` in the same release. Neither file is required for installation.

## If installation stops

Check the revision and hashes above. Keep the raw disk compressed and the BIOS uncompressed. For build errors check disk space, the Microsoft Visual C++ x64 runtime and the installer checksum. Retry using a short path. Setup reads your original files and writes the installation separately.

To uninstall, close the launcher and game, back up your progress and remove only the installation folder. Keep your original dumps.


## Installation type

Choose **Portable installation** to start with a folder beside Setup, or browse to a writable local drive. Choose a new folder name. Portable mode leaves a portable.txt reminder in that folder and creates no shortcuts. Close the launcher and game before moving the entire installation. Open CobraLauncher.exe from the new location and rebind USB devices if necessary.

Standard mode defaults to your local application folder and lets you choose **Create a desktop shortcut**, **Create a Start menu shortcut**, both or neither. Both shortcuts open CobraLauncher.exe. Setup keeps existing shortcuts. It also keeps cards and settings beside the game. If you move a standard installation, recreate its shortcuts. Remove any shortcut manually when uninstalling.
