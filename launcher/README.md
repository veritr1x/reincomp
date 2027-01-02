# The launcher (`reincomp.exe`)

The Go launcher starts the packaged Windows player, Bunker's Lunar Tear
server and Pod Programs. Closing the game stops the local services.

The portable player uses `.bunker-player` on Windows and `.reincomp` on Linux.
[Japanese builds](../docs/japanese-desktop.md) use `.bunker-player-jp` and
`.reincomp-jp` for the same paths. Their Go build tag is `reincomp_jp`.
Each launcher accepts updates for its own edition only.

## Release folder

```
reincomp/
  reincomp.exe
  game/     WindowsPlayer.exe, UnityPlayer.dll, GameAssembly.dll,
            GuestRuntime.dll, EngineCalls.dll, WindowsPlayer_Data/ and runtime dependencies
  server/   bunker-server.exe, the file pinned in ../bunker.lock.json
  pods/     embedded Python, Bunker's pages and WebView2Loader.dll
  data/     APK-derived game files, original master data, imported assets and saves
  licenses/
```

Supply the APK, master data and asset archive to `build/from_apk.py`. Run
the resulting `reincomp.exe`. The JP installation under `reincomp-jp`
stores the folders listed above in `.bunker-player-jp` beside the EXE and PAK.
Use `-render 3840x2160 -fullscreen` to start
fullscreen at 4K. Alt+Enter toggles the mode while playing.

## Importing the game files

The launcher looks for an installed revision and master data beside the player.
Use `-assets <folder>` to point it at an existing Bunker installation elsewhere.
When resources are missing, Windows opens Bunker's System, Play and Programs
screen. Select **Choose** under **Game files** to copy an extracted
Android folder, use it in place, open a `.7z` or `.zip`, or enter an HTTP or
HTTPS link to the archive. Using a local folder in place saves disk space.
Keep that folder on its drive while playing. The launcher can also pick up
a resource archive placed beside the EXE. Once the files pass verification,
**Deploy** opens the game in the same window. Use **Change** to select new
resources from a launcher that already has a verified installation.

A two-file Windows download needs both the EXE and the matching PAK
in the same writable folder. On first launch the EXE verifies and expands its
contents into `.bunker-player` there and prepares the game assets from the APK.
A progress window shows verification, asset conversion and installation.
Subsequent starts skip these steps while the installed package matches.
The resource archive can sit beside the downloaded EXE.

If the download includes the offline compiler, this window also shows
compilation of Unity and IL2CPP. The EXE builds `game/GuestRuntime.dll`
locally. You can close the browser once both downloads have finished.
If setup is interrupted, run the EXE again in the same folder. Completed
work is cached in `.bunker-player/.shards`, with timings and diagnostics
in `.bunker-player/compiler.log`.

On first launch, compatible Global offline packages offer two choices.

* **Compile in background** starts the game sooner. Keep the compiler folder
  with the game. The launcher builds the rest at low priority, stops on exit
  and resumes next time. A new area may pause while a module finishes.
* **Compile everything first** takes longer upfront. The game runs without
  a background compiler.

For an unattended first installation use `-prepare -compile background`
or `-prepare -compile all` on Windows. The experimental Linux kit accepts
`./Play.sh --prepare-only --compile background` or `--compile all`.
Unattended setup defaults to background mode. An installed player keeps its
choice on subsequent launches. See `compiler.log` and `background-compiler.log`
in the installation state folder. Prepared downloads skip the choice entirely.

With resources installed and auto-deploy on, the EXE starts the game directly.
With auto-deploy off, it opens the launcher and waits for Deploy. Use
`"Nier Reincarnation.exe" -launcher` to open it explicitly. The Pod Programs
row opens the shared dashboard with Display, Summon Rates and the save editors.
The Archive has its own row on the launcher.

The overview is the default for the launcher, Pod Programs and Archive.
It also works before file setup and before sign-in. Clear **Options →
Use new design** to return to the original layout. To switch back, choose
**⋮ → Use new design**. The `newDesign` preference in `launcher.json`
survives updates and is independent of theme and auto-deploy.

**Esc** closes an image or dialog, steps back through a program and
returns to play from the in-game overview. At startup it leaves Bunker
open. Use **Options → Exit** to quit. Bunker asks for confirmation if
the game or Lunar Tear is running.

Choose game files on first launch. Once files are installed the guest
overview offers Deploy, Pod Programs and Archive. A local player adds
balances, progress, party and collection shortcuts. **System** opens the
game file, Lunar Tear, save backup, Archive and motion controls. Press
**Enter** to deploy or **Esc** to dismiss System. The existing host controls
handle file transfers, connection errors and remote play.

If a local port is busy, close the other game or local server and select
**Try again**. The launcher retries Deploy or the page you selected. For
two separate installations, **Modify server** lets you set a different
asset port for the second one. The game and account ports move with it.
On Linux without a launcher window, use `./Play.sh --server-ports`.

Options includes save import and export, master-data import, auto-deploy,
theme, server status and the log. During play, press **Ctrl+B → Options → Stop
Lunar Tear**. Confirm to close the game and return to the launcher with the
server stopped. Under **Options → Import save backup**, select your Bunker
backup ZIP or the emulator's `game.db`. Select **Deploy** to resume with the
imported save. The previous save is kept in `.bunker-player/data/server.before-import`.

Started from RecompLauncher, the launcher makes no update check and shows no offer.
RecompLauncher installs each release, and Options says so in place of the update items.
A web builder's player that was added to RecompLauncher is not updated by it. Options
then says to open that player directly to update.

In the portable Windows player, **Options → Check for updates** checks the latest
published reincomp release. **About** shows the player and bundled Bunker versions.
**Update** appears when the matching Windows package is published. Until then the
offer says that the release isn't ready to install yet. An installation that can't
update itself gets **Open the web builder** instead.
During play, select **Update** in **Ctrl+B** and confirm. The launcher
closes the game and waits for Lunar Tear to finish saving before installation.
With **Install updates automatically** enabled, installation waits until the launcher is idle.
The launcher uses its existing WebView2 runtime to rebuild the release with the original APK and master data already
in the installation, verifies the executable against reincomp's tagged SHA-256,
then restarts it in place. Imported resources, saves and settings stay in their
existing folders. An offline startup can still enter the game.

One progress bar covers the whole download. **Cancel** stops the update before
anything is replaced. What has arrived is kept in `data/update-download`, so a
canceled, closed or interrupted update continues from there. It is removed once
the new version is installed. Notices that did not change are not downloaded again.
If an update fails, the offer comes back with the reason and **Try again**.

If the site does not serve the prepared runtime, the same **Update** installs the
release's verified compiler package instead, and the next start compiles the game
on the PC. A lost connection or a failed verification never leads to the compiler.

Windows updates need write access to the game folder. For a two-file installation,
keep the `.exe` and `.pak` together. If another program briefly holds either
file open, the updater retries. If the package is read-only, clear **Read-only**
in its Properties. If an update fails again, reopen the launcher and check
`.bunker-player/data/last-update-error.log` before the next successful update.
`.bunker-player/data/update.log` lists what the last update downloaded and built.

## The Bunker in the game (Ctrl+B)

With a `pods/` folder, the launcher starts the server with its control
endpoint (`-control`, a random token) and starts Bunker's Pod Programs beside
it with the Python in `pods/python`. The game does not wait for it. When the
pages are served, the launcher writes their address and token to
`data/bunker-view.json`. Ctrl+B in the Windows player opens the Bunker launcher
over the running game. Xbox View (Select/Back) and PlayStation Options also
toggle the launcher. Choose Pod Programs or Archive there. Press the shortcut
again or select **Back to the game** to resume. Pod Programs keeps its own files in
`data/pods`, its log is `data/pods.log`, and the pane's browser data is in
`data/webview`. Setup has its own profile in `data/setup-webview`.

The Windows player tries the installed WebView2 Runtime first. When it is
missing, **WebView2 help** can start the bundled Microsoft installer with
your approval. Installation requires internet access. A startup
failure can trigger one retry with the fixed runtime in `WebView2/` beside
the launcher or a separate profile under `%LOCALAPPDATA%\reincomp\WebView2`.
The player keeps the original profiles. The native setup window and a
failed in-game request record diagnostics in `data/webview.log`. After a
repair, select **Retry** in setup or press Ctrl+B again.
See [Restoring Bunker on Windows](../docs/setup.md#restoring-bunker-on-windows).

## APK preparation in older launcher-only installations

It accepts only the APK this port was made from, by SHA-256: the English
retail build 3.7.1 (152), arm64-v8a, as APKMirror distributes it
(`9ded0797…c9209`, 263,571,029 bytes). It then writes `data/game-sound.apk`
with one one-byte setting changed in `assets/bin/Data/globalgamemanagers`
(Swappy frame pacing off) and extracts `libil2cpp.so` and `libunity.so`. With
`-nosound` it writes `data/game.apk` instead, with audio switched off as well.
Every other APK entry is copied as stored. No code changes.

## Options

- `-assets <folder>`: the imported game files the server serves (default `data/assets`).
- `-fps <n|game>` and `-render <WxH>` override the saved Bunker Display frame rate and resolution. A fresh Windows installation starts with a 144 FPS target in a 1080p window. Display applies texture size, shadows, reflections, bloom and idle drawing on the next launch. With idle drawing enabled, Bunker reduces drawing to about 30 FPS after two seconds without touch outside battles. Turn it off to keep the selected frame rate in still menus.
- `-fullscreen` starts the Windows player in borderless fullscreen. The game renders at the resolution selected in Bunker and scales the picture to fill the monitor. Alt+Enter switches back to the previous window size. Dragging the window border changes the window size independently of the borderless resolution.
- On Windows, `-zink` tests [Mesa Zink](https://docs.mesa3d.org/drivers/zink.html) for one launch. Keep **Renderer** set to **GPU**. Unity uses the same OpenGL shaders and Mesa submits the work to Vulkan. This requires a Vulkan driver and the bundled Windows Mesa build with Zink. Shader preparation, HDR, upscaling and supersampling stay off for the test. The launcher keeps your saved choices and honors the software fallback. On systems with multiple cards, older Vulkan loaders may ignore the selected card. Check the `Renderer:` line in `data/player.log` for `zink Vulkan` and the GPU name. Start normally without the flag to go back.
- Display's **Renderer: Software** is for a graphics driver that crashes the game or shows a black screen. The game then draws with Mesa's llvmpipe on the CPU: slow, and without the upscalers. On Windows the launcher links `game/software/opengl32.dll` and `libgallium_wgl.dll` beside `WindowsPlayer.exe` for that start only and removes them at a native GPU start and when the game closes; on Linux it sets `LIBGL_ALWAYS_SOFTWARE=1`. `game.log` names the renderer of each start. If the game crashes twice in a row while it is starting on the GPU, the launcher uses Software for one start and then tries the GPU again. After a third crash it stays on Software until another version is installed or the player chooses GPU. The count is in `start-crashes` in the data folder. Killing the game does not count as a crash, and neither does a crash in an upscaler, which has its own guard. While Software is in use, the launcher window says so and explains how to switch back.
- Display's **Graphics card** appears on a computer with more than one. The Windows player gets the choice as `REINCOMP_GPU=<vendor>:<device>` (`player/native/gpu-choice.h`). On Linux the launcher sets `DRI_PRIME` for Mesa's drivers, or `__NV_PRIME_RENDER_OFFLOAD` for NVIDIA's, and names the driver in `__GLX_VENDOR_LIBRARY_NAME`. If the game crashes twice in a row while it is starting on the chosen card, the launcher goes back to Automatic.
- Display's **Prepare shaders** lets the graphics driver build programs before the game needs them in a fight. `game/shader_library.py` collects them from the installed files listed in `game/shader-bundles.txt` and writes `data/shaders/programs`. The launcher (`shaders.go`) runs `WindowsPlayer.exe` on Windows because drivers keep a cache for each executable. On Linux it runs `tools/shader-builder`.
  - On Windows, Radeon drivers can still compile parts of a saved program at its first draw. The helper builds each program as a new one and keeps its binary, about 220 MB in total on a drive with NTFS compression. The player adds the binaries to Unity's cache after initialization.
  - On each Radeon start with shader preparation enabled, the helper draws matching battle programs offscreen using the supported vertex layouts and render targets. This also warms existing caches. You can skip a slow warm-up without losing progress on the full build. The `draws` line in `data/shaders.log` reports average draw time per program, how many were drawn, and any unsupported layouts or failures.
  - Some Radeon cards load a saved program slowly: 68 ms on an RX 7800 XT and 107 ms on an RX 7600, against 1 ms on RDNA 2 graphics. The helper times eight of them in a new process, once for each card and driver, and writes the `loads` line in `data/shaders.log`. Above 20 ms it keeps no programs. It links every program from its source and draws it once, which fills the driver's own cache, and leaves a mark beside the folder (`reincomp-gl-amd-….source`). The game then links from source too (`player/native/program-source.h`).
  - NVIDIA builds local binaries for 60 common battle programs when both shader stages and the attribute order match `player/native/battle-programs.inc`, and draws those once offscreen. The player fills missing entries in Unity's cache.
  - On both, the player loads one of the 60 battle programs per covered loading frame. Each explicitly selected graphics card has a separate temporary directory.
  - Later launches sample the cache and skip the full build when the driver has kept the programs. Choose **Skip** to start playing sooner. A launch without a progress window stops preparation after 30 seconds. The next launch resumes from saved progress. After three consecutive failures without progress, preparation waits for a change to the list or collection script. See `data/shaders.log` for the latest result.
- On Windows, each account that starts the player checks the game's downloads in `data/storage/files` once (`downloads.go`). Until 1.18.0 their folders belonged to the account that made them, so they stayed closed after Windows was installed again. A closed one goes to `data/storage/files-closed-1`, and the game makes it again. The name of the account that checked last is in `data/downloads-account`.
- In Bunker’s Display settings, **Exclusive fullscreen** uses the closest supported monitor resolution. Opening Bunker or switching apps temporarily restores the desktop display mode. Alt+Enter returns the game to its previous window size.
- `-prepare`: prepare the game files, then stop.
- `-export-logs <file.zip>` writes the same diagnostics as **Export logs** to
  a new file without starting the game or WebView2.
- `-export-save <file.zip>`, `-import-save <file>`: back up or restore the save, then stop.

The single-command build applies the Bunker master-data patches and keeps the
supplied original in `data/original-master.bin.e` for the Pod Programs editors.

## Tracking down Windows frame drops

Reproduce the slowdown, wait five seconds, then press **Ctrl+B → ⋮ → Export logs**.
For an FSR comparison, repeat the same quest at the same resolution, frame cap,
V-Sync, quality and sharpness. Change only the upscaler and export each run
separately. Include the quest, wave or transition and graphics driver version.

- `game/frame-state.log` shows the actual resolution, FPS target, V-Sync,
  idle limit, frame pacing and memory use every five seconds.
- `game/frame-times.log` records slow intervals and scene changes. `startFrame`
  identifies the Unity frame at the start of the interval. `renderMs` measures
  CPU time elapsed in camera callbacks, including any waits. `scanMs` measures
  Unity object scans and `limiterMs` measures the frame limiter. These can
  overlap other stages. `mainMcycles` counts millions of main-thread CPU cycles.
- `data/fsr31.log` shows the requested and active upscaler, the driver, setup
  time, history resets and one-second timing summaries. Compare `startFrame`
  with nearby `queueFrame`, `cpuFrame` and `gpuFrame` values. They identify
  separate peaks in event queue delay, render-thread work and the Vulkan
  upscaling pass. The phase breakdown describes the CPU peak. GPU samples
  arrive a few frames later and retain the submitting frame number. A GPU
  duration of `-1` means the measurement was unavailable.
  On the first frame and the first direct output of each pass, an OpenGL input
  error names the failed step in `stage`, such as `inputs.depth` or
  `inputs.restore`. Set `REINCOMP_TRACE_FSR=1` to check those steps on every
  frame during diagnosis. Leave it unset for timing comparisons.

## Build

```sh
cd launcher
CGO_ENABLED=0 go build -trimpath -ldflags "-s -w -H=windowsgui" -o reincomp.exe .
```

## Scripted scene runs

Run these commands from the repository root with a built installation.
Register the local player once, choose **Best** in the game’s graphics settings
and use a save that has reached the desired scene. For a save containing
multiple players, Ctrl+B → Pod Programs → Players lets you choose the character.

```powershell
.\build\replay_checkpoint.ps1 menu -Install .\build-output\reincomp
.\build\replay_checkpoint.ps1 menu -Install .\build-output\reincomp -Play -OpenScreen Summon
.\build\replay_checkpoint.ps1 menu -Install .\build-output\reincomp -Play -OpenScreen SummonRates
.\build\replay_checkpoint.ps1 menu -Install .\build-output\reincomp -Play -OpenScreen SummonNotice
.\build\replay_checkpoint.ps1 menu -Install .\build-output\reincomp -Play -OpenScreen Subquests
.\build\replay_checkpoint.ps1 menu -Install .\build-output\reincomp -Play -OpenScreen All
.\build\replay_checkpoint.ps1 3d -Install .\build-output\reincomp -SaveArchive .\field.zip -AutoWalk
.\build\replay_checkpoint.ps1 2d -Install .\build-output\reincomp -SaveArchive .\storybook.zip -Play
```

`SummonRates` opens the selected banner’s Rates page. `SummonNotice` opens the
banner’s information button. For Mama’s Exciting Festival, the notice links
to the Summons Details page with the cost, featured items and item pool.
Both replays wait for the embedded page to finish loading.

`Subquests` taps the event button on the Quests screen. The player's
`frame-state.log` records the tap timestamp and the longest frame during the transition.
The timed 3D replay expects the bridge (`tw002001`). For a save in Fio’s
Chambers of Dusk, add `-FieldScene bg007001` to measure the loaded chamber.
The report checks the active scene, the 3D actor, graphics settings and focus.
`All` visits Summons, Loadout, Enhance, Quests, Map, Library and Menu in order.
To capture each tab, set `REINCOMP_SCREEN_CAPTURE_FILE` to an absolute PNG path
in an existing directory before launching `All`. For example, a path ending in
`reference.png` produces `reference-Gacha.png` through `reference-Menu.png`.
Clear the environment variable after the capture.
With matching English 16:9 Android captures named `android-Gacha.png` through
`android-Menu.png` at 1920×1080, run
`python player/native/compare_menu_headers.py captures/android captures/reference`.
It checks the Summons gem controls, Bunker and Notices buttons, and the counter
divider on each other tab. It reports horizontal offsets in 1080p reference pixels.
Use a Python environment with Pillow and NumPy. Each control must have a
zero-pixel offset and an edge correlation of at least 0.8 for the check to pass.

`-SaveArchive` uses the launcher's Bunker save importer. Omit it to continue
the installed player’s current save. To reproduce device-local UI settings
and notification history, add `-PlayerPrefs path\to\emulator-playerprefs.xml`
with the game's Unity Android PlayerPrefs XML. Each replay uses a temporary
copy, including the emulator's language and saved registration. When the backup
has multiple characters, let the replay sign in once. Use **Ctrl+B → Pod Programs → Players →
Use this player** to select the character for that registration, then restart
the replay with the same XML. On a fresh install, confirm the game's resource
download when it first opens the chapter. Bunker serves those files from the
imported asset dump and the game caches them for later runs.
Select **Best** in the source preferences for a Highest graphics comparison.
`-Play` leaves the game open. Timed runs
record presentations from the game process at 3840×2160. Keep the game focused.
The menu report identifies the Settings and Profile tab and measures the opening
five seconds and settled play separately. Results go in `data/benchmarks`.
Set `REINCOMP_PRESENTMON` to the PresentMon executable if it is outside the
usual installation directory or PATH.

For the prepared developer fixtures under `.fps-bench`, omit `-Install` and use
`-RestoreCheckpoint` to reload the appropriate fixture. Add `-ThreadCpu` for
managed callback timings, or `-CompareMenuPointer` to compare the original and
optimized pointer handling on the Settings and Profile tab.

### Earlier emulator-host installations

From the repository root, select a scene in a prepared installation built with this host.

```powershell
.\build\reach_scene.ps1 -Install C:\Games\reincomp -Scene title
.\build\reach_scene.ps1 -Install C:\Games\reincomp -Scene field -Restart
.\build\reach_scene.ps1 -Install C:\Games\storybook -Scene storybook -PreviousInstall C:\Games\reincomp -Restart
```

To measure the scene currently on screen, run `.\build\measure_fps.ps1 -Install C:\Games\reincomp`. It records six full five-second windows of FPS and frame times while you play. In each window, `over_8ms_budget` counts intervals longer than 8 ms and gives the total measured. The report also counts intervals of at least 8.30 ms (`at_or_above_8_30ms`) and intervals longer than 1/120 second (`over_120hz_budget`). The counts use the original intervals before rounding. Set `-SampleWindows` to change the duration.

Add `-ThreadCpu` to a measurement or checkpoint replay to record approximate UnityMain CPU milliseconds per presented frame. Each window also reports the percentage of elapsed time that Windows scheduled that thread. The game records FPS at successful window swaps.

The title route waits for Tap to Start. The field and storybook routes tap it and resume the current save. Use a matching 3D field or 2D picture-book checkpoint. After loading, the script checks the active actor's picture-book flag. Complete any first-time prompts that appear. Each run saves a PNG and three five-second windows of presentation FPS and frame times under the installation's data folder. With `-Restart`, use `-PreviousInstall` to switch between separate saved games that use the same local server ports.

Use `-GuestCpuCount 8` to benchmark Unity with eight guest CPUs. This setting applies to the launched process and controls the topology used to size Unity's worker pool. The host normally reports up to 16 logical processors.

Field and storybook runs can select the game's Low or Highest graphics level with `-GraphicsPreset low` or `-GraphicsPreset highest`. The storybook route waits 45 seconds for the prologue's opening quotation to clear before measuring the side-scrolling scene. Omit the preset to benchmark the saved graphics setting.

For an isolated copy of an emulator save, pass the same `-Profile <name>` on each run. This selects that benchmark's Android preferences and device ID. The installation's `data/server` directory holds quest progress. After the Windows client has registered once, use the launcher's `-import-save` command to transfer the emulator player to that client.
