# Cobra The Arcade RC7 | Windows source

This archive builds the Windows host, input transport, local translator, launcher and offline installer. Read README.md and INSTALL.md for the player workflow. Building the tools needs no dump, disk, BIOS or previous game installation.

## Prerequisites

Use Windows x64, Visual Studio 2022 Build Tools with Desktop development with C++, MSVC v143, the Windows SDK, .NET Framework 4.8 and Windows PowerShell. Put Python 3.12 or newer, CMake and Ninja on PATH. Extract to a short writable path with at least 8 GiB free. Use an x64 Native Tools Command Prompt at the source root.

The complete release archive includes dependencies/windows.zip. For a Git checkout, copy that file and `chdman.exe` from the matching source release into dependencies and keep it compressed. It supplies portable Python, LLVM-MinGW and runtime libraries. The included SDL source archive builds the static sensor backend.

The source bundle includes dependencies/chdman.exe from the official 0.272 x64 distribution. Keep it unmodified. See installer/app/licenses/chdman/README.md. Distribute the complete mame0272s.exe source archive alongside all packages containing the utility.

## Build and verify

```bat
python -B verify_source.py
python -B build_native.py -j 3
python -B installer\package.py
```

The last step builds the launcher and unsigned setup, embeds the offline tools, and runs the installer self-check. Output goes to out. Use a fresh extraction after changing headers. The optional --resume flag only tracks individual compilation units and flags.

## Source layout

- native and system256 contain the runtime, input transport, graphics, audio and translation code. Some internal module names refer to earlier projects that share this implementation.
- cobra contains the input, timing, display and vector helpers. Vector recognition uses fingerprints. The original guest routines stay in the local build.
- installer contains the desktop UI, installer, notices, generic fonts, shaders, compatibility headers and local build scripts.
- SOURCE-SHA256.txt covers the distributed files except the manifest itself. Verify the outer archive with its separate SHA-256 file before extracting.

Builds from different toolchains may have different checksums. Setup verifies generated modules and rejects unsupported output. Keep dumps, locally generated modules, installed folders and build output outside version control. Review compiler paths in locally built binaries before distributing them. See LICENSE and installer/app/licenses for licensing and third-party notices.
