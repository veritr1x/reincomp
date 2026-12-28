# Optional local Ryujinx profile for Switch homebrew

Use the emulator NRO and the launcher below to play with the original Bunker web UI. The Ryujinx browser applet exits immediately. A separate, muted Chromium process draws the NRO's own pages through loopback. No desktop Bunker installation or server is needed for those pages. This extension lets repeat launches prepare the game's dynamically loaded modules and gives homebrew its own location for the emulator's shader cache. The emulator and all its caches stay on the PC.

## Build

Use the Ryubing 1.4.0 tree at `a2b812725bc48c27f7bab7cf45b3c41a127f1019`, its usual .NET 10 build prerequisites, a .NET 10 runtime at 10.0.16 or later, and Python 3.10 or newer. From the reincomp root, run the following PowerShell command with your own paths.

```powershell
python switch/tools/ryujinx/build.py E:/source/Ryubing E:/local/Ryujinx-nx
```

The script checks the five files it adapts, supplies temporary source files to MSBuild and puts a Windows x64 development build in an empty output directory. It leaves the checked-out sources alone. MSBuild uses its usual intermediate files. It pins Microsoft.Bcl.Cryptography to 10.0.16 to address [GHSA-jhxf-6qff-p2jg](https://github.com/advisories/GHSA-jhxf-6qff-p2jg). A source tree restored with the extension can use `--no-restore`. The build also supports nonblocking socket polling and a clean headless exit when a directly launched homebrew game shuts down.

## Run with a private profile on Windows

Create a separate root with a Ryujinx 1.4.0 `ryujinx-data/Config.json`. Put the emulator NRO and `revision/0` under `ryujinx-data/sdcard/switch/BunkerJP/` or `BunkerGlobal/`. The NRO name must match its folder. Use the emulator build of the Switch web builder for this profile. Install Playwright and Chromium in the Python environment used by the launcher. Use Chromium 135 or newer so [select menus render inside the streamed page](https://developer.chrome.com/blog/a-customizable-select). From PowerShell 7 run

```powershell
python -m pip install playwright
python -m playwright install chromium
./switch/tools/ryujinx/launch.ps1 -Root E:/local/standalone -Edition JP -Executable E:/local/Ryujinx-nx/Ryujinx.exe
```

The launcher uses `--backend-threading Off` to reduce the cost of frequent small graphics buffer updates. It passes the profile path explicitly, separates Global and JP code and shader caches, and keeps a lock until the emulator exits. It checks for the NRO and local asset list before launch. Pass `-Runtime` to use a private .NET 10 installation. Pass `-BrowserPython` to select the Python executable with Playwright. The default `-BrowserScript` resolves to `switch/tools/bunker_view.py`, which also needs `pods/launcher.py` alongside it. The launcher passes `--audio-volume 0`, selects the [SDL dummy driver](https://github.com/libsdl-org/SDL/blob/main/src/audio/dummy/SDL_dummyaudio.c) for the emulator process and mutes Chromium. It leaves system audio alone. Keep the launcher open until the game closes. Each launch replaces the previous edition's host logs. These local diagnostic files may contain game data. Keep them private.

On a Ryzen 7 7800X3D with SMT and all 16 logical processors available, `-Pin7800X3D` places the main game, worker, renderer, graphics and clock threads on separate physical cores and requests high priority for this process. It uses the thread names and first frame 120 marker recorded by the emulator NRO with default logging. Omit the flag to use the OS scheduler. It has no effect on other processor models.

## Manual launch

For a manual launch, also start `python switch/tools/bunker_view.py --resident --sd "$root/data/sdcard/switch/BunkerJP" --port 0` in a separate shell after setting its root. End that process after the game closes. Use a dedicated emulator data directory and separate local cache folders for each trusted application. For example, with BunkerJP and its extracted resources already under the emulator SD card directory, run this in a fresh PowerShell session.

```powershell
$root = "E:/local/jp"
$env:SDL_AUDIO_DRIVER = "dummy"
$env:NX_EXIT_ON_GUEST_END = "1"
$env:NX_PROFILE_ROOT = "$root/code-profile"
$env:NX_SHADER_DIRECTORY = "$root/shaders"
New-Item -ItemType Directory -Force $env:NX_PROFILE_ROOT, $env:NX_SHADER_DIRECTORY | Out-Null
& E:/local/Ryujinx-nx/Ryujinx.exe --no-gui --backend-threading Off --audio-volume 0 --profile Ryujinx --enable-keyboard `
  --vsync-mode Unbounded --ignore-controller-applet --root-data-dir "$root/data" `
  "$root/data/sdcard/switch/BunkerJP/BunkerJP.nro"
```

The emulator NRO defaults to 60 FPS. Selecting Unlimited in Pod Programs → Display and restarting removes its 60 FPS wait. Leave the emulator's VSync mode unbounded to measure the result. For Global, change both occurrences of `BunkerJP` to `BunkerGlobal` and use a different root.

The CPU profile records aligned entry offsets into each executable mapping. Its file name identifies the mapped bytes. A first load or a new image starts with an empty profile. On repeat visits a few background threads ask the normal AArch64 translator to prepare previously used functions. Native code is never stored in the offset file. The file checksum detects accidental damage. Use only your own private profiles. Invalidations pause that work, and unmapping retires the associated image.

The graphics option routes the existing Ryujinx shader cache to the specified directory only when a title ID is missing and shader caching is enabled. These are separate from the game's SD-card caches. Leave both variables unset to disable the extensions. To regenerate the profiles, close the emulator and rename the two cache directories, keeping the game data intact.

Upstream Ryujinx is MIT licensed by the Ryujinx Team and Contributors. Preserve its LICENSE.txt and third-party notices with any local build you distribute.
