# Optional local Ryujinx profile for Switch homebrew

The standalone NRO runs in normal Ryujinx. This extension lets repeat launches prepare the game's dynamically loaded modules and gives homebrew its own location for the emulator's shader cache. The emulator and all its caches stay on the PC.

## Build

Use the Ryubing 1.4.0 tree at `a2b812725bc48c27f7bab7cf45b3c41a127f1019`, its usual .NET 10 build prerequisites, a .NET 10 runtime at 10.0.16 or later, and Python 3.10 or newer. From the reincomp root, run the following PowerShell command with your own paths.

```powershell
python switch/tools/ryujinx/build.py E:/source/Ryubing E:/local/Ryujinx-nx
```

The script checks the three files it adapts, supplies temporary source files to MSBuild and puts a Windows x64 development build in an empty output directory. It leaves the checked-out sources alone. MSBuild uses its usual intermediate files. It pins Microsoft.Bcl.Cryptography to 10.0.16 to address [GHSA-jhxf-6qff-p2jg](https://github.com/advisories/GHSA-jhxf-6qff-p2jg). A source tree restored with the extension can use `--no-restore`.

## Run

Use a dedicated emulator data directory and separate local cache folders for each trusted application. For example, with BunkerJP and its extracted resources already under the emulator SD card directory, run this in a fresh PowerShell session.

```powershell
$root = "E:/local/jp"
$env:NX_PROFILE_ROOT = "$root/code-profile"
$env:NX_SHADER_DIRECTORY = "$root/shaders"
New-Item -ItemType Directory -Force $env:NX_PROFILE_ROOT, $env:NX_SHADER_DIRECTORY | Out-Null
& E:/local/Ryujinx-nx/Ryujinx.exe --no-gui --profile Ryujinx --enable-keyboard `
  --vsync-mode Unbounded --ignore-controller-applet --root-data-dir "$root/data" `
  "$root/data/sdcard/switch/BunkerJP/BunkerJP.nro"
```

The emulator NRO paces its own 60 Hz presentation. For Global, change both occurrences of `BunkerJP` to `BunkerGlobal` and use a different root.

The CPU profile records aligned entry offsets into each executable mapping. Its file name identifies the mapped bytes. A first load or a new image starts with an empty profile. On repeat visits a few background threads ask the normal AArch64 translator to prepare previously used functions. Native code is never stored in the offset file. The file checksum detects accidental damage. Use only your own private profiles. Invalidations pause that work, and unmapping retires the associated image.

The graphics option routes the existing Ryujinx shader cache to the specified directory only when a title ID is missing and shader caching is enabled. These are separate from the game's SD-card caches. Leave both variables unset to disable the extensions. To regenerate the profiles, close the emulator and rename the two cache directories, keeping the game data intact.

Upstream Ryujinx is MIT licensed by the Ryujinx Team and Contributors. Preserve its LICENSE.txt and third-party notices with any local build you distribute.
