# Switch player and Bunker

The standalone NRO contains Bunker's Go services, a Python runtime, the player launcher and the original Pod Programs and Archive web app. The browser builder adds the player's own Global or Japanese 3.7.1 ARM64 APK and matching master data locally. Use a separate directory for each region.

## Play a browser-built NRO

Choose the Switch target in a Switch-enabled Bunker page. Pair Global with `20240404193219.bin.e` or Japanese with `20240405123139.bin.e`. Use the original files. Keep the resulting NRO private. On SD, put the download beside the entire extracted resource directory, for example

```text
sdmc:/switch/BunkerJP/
  BunkerJP.nro
  revision/
    0/
      list.bin
      assetbundle/
      resources/
```

Use `BunkerGlobal` for Global. The loader also accepts `revisions/0` and a bare `0`. Allow 4 GB after copying for installed files, saves and caches. Start the device build in full-memory homebrew mode. Initial setup extracts the packaged files, indexes assets, and prepares the scene cache. Subsequent launches reuse these files. Back up the directory before updating by hand. Replacing just the NRO keeps local progress. Keep the console build separate from emulator test builds.

### Updates

The console player checks GitHub for a new release when it starts and asks before it installs one. Press **A** to update, **B** to play and be asked again next time, or **X** to skip that version. It waits at most six seconds for an answer from GitHub and never keeps the game from starting. Turn the check off, or let it install without asking, under **Options** on the launcher page.

An update downloads the release's empty player (about 160 MB) and checks it against the size and SHA-256 in that release's `release.lock.json`. It reuses the notices in your NRO if they match the new player. If the pack is missing, damaged or has changed, the updater downloads it from the matching Bunker release (about 167 MB) and checks its size and SHA-256. Allow about 1.5 GB of free space during an update.

The updater applies the release's own master data patch to the original master data in your NRO, checks the result against `game/regions.json`, and packs your game files into a new NRO on the SD card. No game files leave the console. Nothing is replaced until the whole file has been read back. Then the player restarts, renames the running version to `BunkerGlobal.old.nro` and gives the new one its name. The second good start of the new version removes the old one. If a new version does not start, delete `BunkerGlobal.nro` and rename `BunkerGlobal.old.nro` back. Saves, settings and `revision/0` are not touched.

Versions up to 1.17.0 have no updater. Replace their NRO once with one from the web builder. Use the web builder again when a release needs a different game file or runtime; the player says so and keeps its current version.

Tap the **Bunker** icon or press **+ and − together**. A keyboard assigned to the game can use **Ctrl+B**. All three open **Overview**. Choose **Pod Programs** or **Archive** there. On the console the game requests the system web applet. Hardware testing of loopback and web compatibility is still pending. For Ryujinx, use the [emulator launcher](tools/ryujinx/README.md) so the pages can run in Chromium.

Open **Summons Details** from a Chapter or Event banner to see the prizes left in your current box. The game shows Bunker's local web page inside the original dialog. Drag inside the list, use the right stick or press up and down on the D-pad to scroll. The game's **Close** button stays below the list.

**Rates** works with the standard install. The game displays read-only pages in these dialogs. You can scroll them, but links and scripts inside the page are inactive.

In **Pod Programs → Display**, choose 30 FPS, 45 FPS, 60 FPS (default) or Unlimited, 540p, 640p, 720p (default) or 1080p, the frame-rate overlay, reflections, bloom and 3D shadows. Save and restart to apply changes. Unlimited uses the desktop player's `fps=1000` setting and removes the 60 FPS software waits while the game presents frames. Once Mesa creates the three window buffers, the player requests [swap interval zero](https://github.com/switchbrew/libnx/blob/master/nx/include/switch/display/native_window.h#L113-L121) on the game window. It keeps the GPU fences and buffer queue intact. The display, emulator and driver can still limit presentation. Drawing more frames can increase power use. Selecting 1080p allocates a 1920×1080 window at startup. Other modes use the 1280×720 window. At lower resolutions the compositor scales the active picture and Bunker uses the same viewport. Switch keeps the game's own shadow-map and light-strength controls. The HDR and colour pass, mobile upscalers, supersampling, texture-size overrides and phone-specific pacing and screen-area controls are unavailable.

The browser saves the original master data and the patched game file in separate input slots. The player installs the original in `data/patcher/origin.bin.e` when missing. This lets Content prepare campaigns and custom selections on the console. Updating an existing player preserves its managed content. Use **Everything open** to select the latest runs in your edition.

### Notices and Premium announcements

The builder includes Bunker's notices and images in both the Global and JP NROs. They work offline. The game reads the pack directly from the NRO and ignores any older `game/notices/notices.zip` on the SD card. Tap **Notices** to browse articles. Drag to scroll or use the right stick or D-pad.

The first launch with new artwork can spend several minutes on **Starting local Bunker** while the game prepares banners, especially on JP. Let it finish. Later launches reuse those files.

## Build the standalone templates

Use a prepared Bunker checkout with its submodules, generated server protobufs and Python dependencies, including Jinja2 under Python 3.11. Run `uv run --locked python scripts/notices.py` in Bunker before building. The template records the size and SHA-256 of `inputs/bunker-notices.zip` after checking it against `launcher/notices.sha256`. The builder shares one download across both regions and fills the archive slot when it builds the player's NRO.

See `docs/SWITCH.md` in Bunker for the kit and web builder steps. Keep APKs, extracted files, generated caches, credentials, release kits and emulator data outside Git. The inherited `tools/stage_sd.py` targets a different game.

The following example uses a Linux shell with the devkitPro Switch environment and Go 1.27.5. Set `source` to this repository, `bunker` to Bunker, and `out` to a private build directory. Use absolute paths. The Go build overlays the server and the Go runtime for this invocation only. Look in the build scripts for the required source archives, devkitPro patches and checksums. Building Mesa requires Meson (tested with 0.63.3), Ninja, Mako, PyYAML, flex, bison and m4.

```sh
set -eu
mkdir -p "$out"
cd "$source/switch"
bash tools/build_switch_ffmpeg.sh "$ffmpeg_inputs" "$out/ffmpeg"
bash tools/build_switch_mesa.sh "$mesa_inputs" "$out/mesa"
# Run in devkitpro/devkita64 with an empty build volume mounted at /py.
# Mount cached source archives at /input to avoid fetching them again.
bash tools/build_switch_python.sh
# Use the prepared Bunker Python environment for the app and templates.
"$bunker/.venv/bin/python" tools/pods/pack.py "$bunker" /py/rom
cd "$bunker/server"
# Put the project and native dependency notices in "$out/licenses" as UTF-8 .txt files.
python3 "$source/switch/tools/build_bunker_server.py" --version "$(cat "$bunker/VERSION")" \
    --extra-licenses "$out/licenses" \
    --write-licenses "$out/THIRD-PARTY.txt" "$out/bunker.elf"
cd "$source/switch"
for region in global jp; do
    for emu in '' 1; do
        make -j6 REGION="$region" EMU="$emu" BUNKER="$bunker" \
            BUNKER_SERVER="$out/bunker.elf" PYTHON_PREFIX=/py \
            FFMPEG_PREFIX="$out/ffmpeg" MESA_PREFIX="$out/mesa"
    done
done
```

This builds `BunkerGlobal.nro` and `BunkerJP.nro` plus their `-emu` variants. These are templates for the web builder. Releases carry console players only, so emulator builds have no updater. To test it in an emulator, build with `EMU=1 UPDATES=1` and an older version in `/py/rom/player.txt`. Such a build installs the console player and must not be published. Use a clean build when changing compiler options, the driver, or the embedded runtime. The emulator build recognizes the devkitPro Mesa version and enables ES 3.2 skinning with a Maxwell translation for Ryujinx. Set `CPU_SKINNING=1` for the ES 3.0 fallback.

### Local shader caches

On first launch the game reads the edition's compact index from RomFS. It loads the matching ranges from the APK and resource files, compiles and links the GLES programs in a separate context, and saves each result in `gles-programs.cache`. Press **B** to start the game early and resume preparation next launch. The index contains source locations and checksums. It does not contain game shader text.

Unity checks its own `UnityShaderCache` first. For new links the loader accepts only binaries with matching input stages, attribute locations and driver. Unknown, missing and rejected programs use the normal compiler. An interrupted cache write is retried on the next launch. Emulator debug logs report counts under `[programs]`.

The driver and emulator can still encounter new work on the first draw. Mesa caches the translated Maxwell vertex and fragment shaders in `maxwell.cache` before relocation, restores callbacks locally and applies the normal per-upload adjustments. A background writer batches SD writes. This cache holds up to 4,096 entries or 16 MiB. See `[maxwell]` in the emulator log. Ryujinx's own graphics cache stays on the host.

To rebuild any of the three game caches, close the game and move the corresponding file or directory aside. These caches contain no save progress. To regenerate the index for both editions from matching original inputs with UnityPy 1.25.4, NumPy and lz4, run from the repository root

```sh
python3 switch/tools/build_shader_index.py "$bundles" "$global_apk" "$jp_apk"
```

Use the directory containing `3d/background/unique` for `$bundles`. The default uses the files listed in `switch/tools/shaders/files.txt`. Pass `--scan` to examine every asset bundle. Preserve `startup.txt` to prioritize the launch programs.

### Prepared tower scenery

The embedded server builds the cache locally. To independently check the results, install UnityPy 1.25.4 and NumPy and run the following from the repository root. Use the folder that contains `3d/background/unique` for `$bundles`. `$sd` is the directory containing the NRO.

```sh
python3 switch/tools/field_cache.py --assets "$bundles" --bunker "$bunker" --sd "$sd" --verify-switch
```

The verifier checks the merged meshes, indices, vertices, materials and renderer settings against the source scenes. The cache batches compatible baked geometry in `tw001004`, `tw001008` and `tw002001`. The last scene retains the baked visibility data. The original bundles stay unchanged.

The emulator also checks the static visibility query in `tw002001`. A repeated camera, projection, bounds and gate state can reuse a verified result from the previous frame. Each job keeps a separate copy of the visible IDs and depth values. Unity still builds the current frame header and tests moving objects. The first repeated view and every 61st repeat run the engine query again. A disagreement disables reuse for that job. Unrecognized scene layouts use the game’s own query.

## Browser and hosted development mode

Both editions serve the player's `resource-setup.html`, `mobile.LauncherHome` and Bunker's own routes, templates and web assets. The game keeps its server on loopback. The launcher supplies local preferences and status, with a consistent database snapshot for the tools. Desktop server reconfiguration, deployment and OS file dialogs are unavailable while running on Switch. [Go WebEngine](https://github.com/go-webengine/engine) renders the game's terms, summon details and Notices inside Unity. Notices loads 12 entries at a time to limit memory use and reads article images from the local server.

On a console each opening uses a one-time link for the system web applet. The NRO must remain active in the background. The applet's allowed URLs and support for the original page scripts need to be checked on hardware. The emulator build instead uses a dedicated headless Chromium process to view the NRO's own authenticated loopback pages. Use `bunker_view.py --resident --sd "$sd" --port 0` or the launcher. Keep the two short-lived session files private.

For desktop browser development, build a separate loader with `make -j8 EMU=1 BUNKER="$bunker"` in `switch`. Copy `nier_nx.nro` to an existing full `sdmc:/switch/nier_nx` development installation with the APK, libraries and data. In this mode set `high_frame_rate=1` in `config.txt`.

### Separate desktop development server

Run the local Bunker services and a dedicated Playwright Chromium instance on the emulator host. Use the same data, asset and tools folders for both, and an `archive-media` helper with the desktop launcher's `launcher-home` command. The host script publishes its connection to the game's SD directory.

```powershell
python -m pip install playwright
python -m playwright install chromium
python switch/tools/bunker_view.py --sd $sd --archive-media $archiveMedia --data $data --assets $assets --tools $tools
```

The default loopback ports are 38090 for Pod Programs, 38091 for Archive and 38092 for the view. Keep `bunker-view.txt` private. It contains a per-session credential. The transport is unencrypted. Use loopback for the emulator. The optional `--bind` accepts a specific IPv4 address on a trusted LAN. Console networking requires separate testing.

Tap **Bunker** in the game header, press **+ and − together**, or use **Ctrl+B** with keyboard input enabled. Each opens **Overview**. Its Pod Programs and Archive links use the local Bunker server. Overview comes from the same helper as the desktop player. The relay prepares Overview in advance and sends Chromium's newest composited frame on demand. The game draws the cursor locally and forwards taps and scrolling even while an image is arriving. **Options** opens the player's original options dialog. A connection failure shows a brief message and returns input to the game.

| Action | Control |
| --- | --- |
| Point and select | Touch, or left stick and A |
| Scroll | Right stick or D-pad up/down |
| Move focus and activate | L/R or D-pad left/right, then ZR |
| Enter text in a focused field | X |
| Back | B |
| Return to Overview | − or Y |
| Return to the game | + |

### Browser options

In both emulator modes the client and the host renderer can be updated independently. The relay preserves Bunker's CSS layout, scripts, art, form handling and messaging between the launcher and its pages. The emulator NRO keeps at most one browser request outstanding while decoding a complete JPEG. For 4:2:0 images it uploads the luma and chroma planes in a single texture and converts to RGB in the overlay shader. Other JPEG formats use RGBA. The browser and game have independent frame rates.

| Option | What works | Remaining work |
| --- | --- | --- |
| [libnx web applet](https://switchbrew.github.io/libnx/web_8h.html) | On hardware a supported application can ask the system to show a separate web applet. | URL restrictions and the offline applet's HTML-document requirements apply. The browser applet in the tested Ryujinx 1.4.0 source returns `ExitButton`. See `src/Ryujinx.HLE/HOS/Applets/Browser/BrowserApplet.cs`. |
| [NetSurf for Switch](https://github.com/etonedemid/netsurf-switch) | A standalone build at `93d00ff` ran as an NRO and displayed the Pod Programs page from the emulator host. | The test had misplaced header and search controls. Its JavaScript and CSS support need more work for Overview and the desktop launcher bridge. Keep it separate and review the project's license before distribution. |
| [Blitz](https://github.com/DioxusLabs/blitz) and [Chuzz](https://github.com/pathscale/chuzz) | Rust HTML and CSS engines. Chuzz can add Boa and has experimental V8 support. | Blitz itself lacks the page scripting runtime. A port needs the Switch window, graphics, input and network layers and tests for DOM events, scripts, forms, frames and `postMessage`. |
| [Servo](https://github.com/servo/servo) | A broader Rust browser engine with scripting. | Its [SpiderMonkey dependency](https://github.com/servo/mozjs) and renderer need Switch toolchain integration. |
| [Gosub](https://gosub.io/status/) and [Wry](https://github.com/tauri-apps/wry) | Gosub tracks browser implementation progress. Wry binds existing platform webviews. | Neither provides a ready-to-use embedded Switch browser for these pages. |

[Rust's freestanding Switch target](https://doc.rust-lang.org/rustc/platform-support/aarch64-nintendo-switch-freestanding.html) is a starting point for porting a Rust library. A self-contained browser still needs a working standard library, rendering backend and page runtime.

## Verification

Run host tests from the repository root.

```powershell
python -m unittest discover -s switch/tools/tests
gcc -std=c11 -O2 -Wall -Wextra -Werror -pedantic switch/tools/tests/test_skinning.c -o test_skinning.exe
./test_skinning.exe
gcc -std=c11 -O2 -Wall -Wextra -Werror switch/tools/tests/test_material_packets.c -o test_material_packets.exe
./test_material_packets.exe
gcc -std=c11 -O2 -Wall -Wextra -Werror switch/tools/tests/test_portal_cache.c -o test_portal_cache.exe
./test_portal_cache.exe
gcc -std=c11 -O2 -Wall -Wextra -Werror switch/tools/tests/test_shader_map.c -o test_shader_map.exe -lz
./test_shader_map.exe
gcc -std=c11 -O2 -Wall -Wextra -Werror switch/tools/tests/test_program_index.c -o test_program_index.exe -lz
./test_program_index.exe switch/tools/shaders/global.idx.z switch/tools/shaders/jp.idx.z
```

On Linux, test the Switch server's memory mappings, its save file handling and the exchange of an updated NRO from the repository root. The mapping test repeats SQLite's 64 KiB alignment sequence 10,000 times and checks that all memory is released.

```sh
for name in nxgo_memory save_files update_files; do
    gcc -std=gnu11 -O2 -Wall -Wextra -Werror -pthread -Iswitch/tools/tests/nx_host "switch/tools/tests/test_$name.c" -o "/tmp/test_$name" || exit 1
    "/tmp/test_$name" || exit 1
done
```

Use the emulator build with `debug_log=1`. A `[present]` line summarizes 120 intervals between successful EGL swaps, including waits. A `[cadence]` line reports input and render timing. Check for a prepared `[field]` scene, the expected `[gfx]` lines and visible characters before starting the test. Measure idle and movement separately after scene entry. Keep captures and menu transitions outside those samples.

```powershell
python switch/tools/frame_times.py "$sd/debug.log" --last 30
python switch/tools/frame_times.py "$sd/debug.log" --from-present 3001 --to-present 6601
```

The second command requires the exact boundary counts in the log. Compare the reported elapsed time to wall time. Record the slowest window and intervals over 20 ms along with the average. An average near 60 alone cannot establish smooth pacing.
