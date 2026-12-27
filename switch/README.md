# Switch player and Bunker

The standalone player runs Bunker's local Go server and web Overview in the game process. It embeds the browser and the server in the NRO. The browser builder packages the player's own Global or Japanese 3.7.1 ARM64 APK and matching master data into that NRO. Use a separate directory for each region.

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

Use `BunkerGlobal` for Global. The loader also accepts `revisions/0` and a bare `0`. Leave at least 1 GB free after copying. Start the device build in full-memory homebrew mode. Initial setup extracts the packaged files, indexes assets, and prepares the scene cache. Subsequent launches reuse these files. Back up the directory before updating. Replacing just the NRO keeps local progress. Keep the console build separate from emulator test builds.

Tap the **Bunker** icon or press **+ and − together**. A keyboard assigned to the game can use **Ctrl+B**. All three open **Overview**. Choose **Pod Programs** there. In the web UI, **Y** or **−** returns to Overview, **B** goes back, and **+** closes. Select by touch or with the left stick and **A**. Use **L/R** and **ZR** to cycle and activate links.

## Build the standalone templates

Use a prepared Bunker checkout with its submodules, generated server protobufs and Python dependencies, including Jinja2. See `docs/SWITCH.md` in Bunker for the kit and web builder steps. Keep APKs, extracted files, generated caches, credentials, release kits and emulator data outside Git. The inherited `tools/stage_sd.py` targets a different game.

The following example uses a Linux shell with the devkitPro Switch environment and Go 1.27.5. Set `source` to this repository, `bunker` to Bunker, and `out` to a private build directory. Use absolute paths. The Go build overlays the server and the Go runtime for this invocation only. Look in the two shell scripts for the required source archives, devkitPro patches and checksums. Building Mesa requires Meson (tested with 0.63.3), Ninja, Mako, PyYAML, flex, bison and m4.

```sh
set -eu
mkdir -p "$out"
cd "$source/switch"
bash tools/build_switch_ffmpeg.sh "$ffmpeg_inputs" "$out/ffmpeg"
bash tools/build_switch_mesa.sh "$mesa_inputs" "$out/mesa"
python3 tools/prepare_browser.py "$bunker" "$out/pods.html"
cd "$bunker/server"
# Put the project and native dependency notices in "$out/licenses" as UTF-8 .txt files.
python3 "$source/switch/tools/build_bunker_server.py" --version 2.14.0 \
    --programs "$out/pods.html" --extra-licenses "$out/licenses" \
    --write-licenses "$out/THIRD-PARTY.txt" "$out/bunker.elf"
cd "$source/switch"
for region in global jp; do
    for emu in '' 1; do
        make -j6 REGION="$region" EMU="$emu" BUNKER="$bunker" \
            BUNKER_SERVER="$out/bunker.elf" FFMPEG_PREFIX="$out/ffmpeg" MESA_PREFIX="$out/mesa"
    done
done
```

This builds `BunkerGlobal.nro` and `BunkerJP.nro` plus their `-emu` variants. These are templates for the web builder. Use a clean build when changing compiler options, the driver, or the embedded runtime. The emulator build recognizes the devkitPro Mesa version and enables ES 3.2 skinning with a Maxwell translation for Ryujinx. Set `CPU_SKINNING=1` for the ES 3.0 fallback.

### Local shader caches

Unity writes its GLES program binaries to `UnityShaderCache`. The pinned Mesa build also keeps translated Maxwell vertex and fragment shaders in `maxwell.cache` next to the NRO. A new shader still compiles on first use. The driver records the result before relocation, restores callbacks locally, and applies the normal per-upload adjustments. A background writer batches SD writes. The cache holds up to 4,096 entries or 16 MiB. A changed driver ID starts a new file. A short write or bad checksum discards the invalid tail when the game next opens the cache.

Keep both caches local. To rebuild them, close the game and move the cache file and directory aside. Neither contains save progress. Emulator builds report hits and misses in `[maxwell]` lines. Record whether these files were present when comparing frame times.

### Prepared tower scenery

The embedded server builds the cache locally. To independently check the results, install UnityPy 1.25.4 and NumPy and run the following from the repository root. Use the folder that contains `3d/background/unique` for `$bundles`. `$sd` is the directory containing the NRO.

```sh
python3 switch/tools/field_cache.py --assets "$bundles" --bunker "$bunker" --sd "$sd" --verify-switch
```

The verifier checks the merged meshes, indices, vertices, materials and renderer settings against the source scenes. The cache batches compatible baked geometry in `tw001004`, `tw001008` and `tw002001`. The last scene retains the baked visibility data. The original bundles stay unchanged.

## Browser and hosted development mode

The NRO uses [Go WebEngine](https://github.com/go-webengine/engine) with local Bunker pages. Overview uses the launcher home page. Pod Programs uses the web directory and compact views for Switch. Some desktop tools and editing features need the full desktop browser. A Switch applet, separate browser NRO, companion computer and Internet connection are unnecessary during standalone play.

For desktop browser development, build a separate loader with `make -j8 EMU=1 BUNKER="$bunker"` in `switch`. Copy `nier_nx.nro` to an existing full `sdmc:/switch/nier_nx` development installation with the APK, libraries and data. In this mode set `high_frame_rate=1` in `config.txt`.

### Optional host relay

Run the local Bunker services and a dedicated Playwright Chromium instance on the emulator host. Use the same data, asset and tools folders for both, and an `archive-media` helper with the desktop launcher's `launcher-home` command. The host script publishes its connection to the game's SD directory.

```powershell
python -m pip install playwright
python -m playwright install chromium
python switch/tools/bunker_view.py --sd $sd --archive-media $archiveMedia --data $data --assets $assets --tools $tools
```

The default loopback ports are 38090 for Pod Programs, 38091 for Archive and 38092 for the view. Keep `bunker-view.txt` private. It contains a per-session credential. The transport is unencrypted. Use loopback for the emulator. The optional `--bind` accepts a specific IPv4 address on a trusted LAN. Console networking requires separate testing.

Tap **Bunker** in the game header, press **+ and − together**, or use **Ctrl+B** with keyboard input enabled. Each opens **Overview**. Its Pod Programs and Archive links use the local Bunker server. Overview comes from the same helper as the desktop player. The relay prepares Overview in advance and sends Chromium's newest composited frame on demand. The game draws the cursor locally and forwards taps and scrolling even while an image is arriving. **Options** opens the web Mods page. A connection failure shows a brief message and returns input to the game.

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

In hosted mode the client and the host renderer can be updated independently. The relay preserves Bunker's CSS layout, scripts, art, form handling and messaging between the launcher and its pages. The compiled NRO needs JPEG decoding and a texture for the view. The browser runs only on the host.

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
gcc -std=c11 -O2 -Wall -Wextra -Werror switch/tools/tests/test_shader_map.c -o test_shader_map.exe -lz
./test_shader_map.exe
```

Use the emulator build with `debug_log=1`. A `[present]` line summarizes 120 intervals between successful EGL swaps, including waits. A `[cadence]` line reports input and render timing. Check for a prepared `[field]` scene, the expected `[gfx]` lines and visible characters before starting the test. Measure idle and movement separately after scene entry. Keep captures and menu transitions outside those samples.

```powershell
python switch/tools/frame_times.py "$sd/debug.log" --last 30
python switch/tools/frame_times.py "$sd/debug.log" --from-present 3001 --to-present 6601
```

The second command requires the exact boundary counts in the log. Compare the reported elapsed time to wall time. Record the slowest window and intervals over 20 ms along with the average. An average near 60 alone cannot establish smooth pacing.
