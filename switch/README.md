# Switch loader and Bunker

This directory builds the ARM64 homebrew loader for the 3.7.1 player. It expects an existing `sdmc:/switch/nier_nx` installation with the user's APK, libraries and data. Keep the game files, generated scene cache, browser credentials and emulator data outside Git. Some inherited host tools still target Real Drift. In particular, skip `tools/stage_sd.py` for this game.

## Build and stage

Run from the repository root with a Bunker checkout beside it. Use a clean build when switching between emulator, console and CPU skinning configurations. The example uses PowerShell.

```powershell
$source = (Get-Location).Path
$bunker = (Resolve-Path ../bunker).Path
$image = 'devkitpro/devkita64:latest'
docker run --rm -v "${source}:/project" -v "${bunker}:/bunker:ro" -w /project/switch $image make clean
docker run --rm -v "${source}:/project" -v "${bunker}:/bunker:ro" -w /project/switch $image make -j8 EMU=1 BUNKER=/bunker
```

Copy `switch/nier_nx.nro` to the existing game directory on the emulator SD while the game is closed. The Bunker build uses its native hooks and controller support. Omit `EMU=1` for a hardware build. The emulator build recognizes the devkitPro switch-mesa 20.1.0-5 driver by its EGL version. It enables ES 3.2 skinning with a Maxwell translation for Ryujinx. Use `CPU_SKINNING=1` for the ES 3.0 fallback. Other Mesa versions default to the fallback.

Set `high_frame_rate=1` in the SD directory's `config.txt`. The Bunker patch requests 60 with the game's original render size and leaves all effects enabled. With `debug_log=1`, check the `[gfx] preset` line in `debug.log` for the selected preset's shadow, reflection, vignette and bloom flags.

### Prepared tower scenery

Use Python with UnityPy 1.25.4 and NumPy. Supply the asset bundle root containing `3d/background/unique`. The script reads the local assets and writes only to the selected SD cache.

```powershell
python switch/tools/field_cache.py --assets $bundles --bunker $bunker --sd $sd
```

The cache groups compatible baked geometry in `tw001004` and `tw001008`. It verifies the reloaded meshes, indices, vertices, materials and renderer settings before writing an index. The default drops the baked visibility data for the rewritten scene. Frustum culling still applies. Use `--keep-pvs` to retain baked visibility for unmerged draws. Rename the SD `field-cache` folder to return to the original bundles. Regenerate after changing the source assets.

## Open the live Bunker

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

The client and the host renderer can be updated independently. The relay preserves Bunker's CSS layout, scripts, art, form handling and messaging between the launcher and its pages. The compiled NRO needs JPEG decoding and a texture for the view. The browser runs only on the host.

| Option | What works | Remaining work |
| --- | --- | --- |
| [libnx web applet](https://switchbrew.github.io/libnx/web_8h.html) | On hardware a supported application can ask the system to show a separate web applet. | URL restrictions and the offline applet's HTML-document requirements apply. The browser applet in the tested Ryujinx 1.4.0 source returns `ExitButton`. See `src/Ryujinx.HLE/HOS/Applets/Browser/BrowserApplet.cs`. |
| [NetSurf for Switch](https://github.com/etonedemid/netsurf-switch) | A standalone build at `93d00ff` ran as an NRO and displayed the Pod Programs page from the emulator host. | The test had misplaced header and search controls. Its JavaScript and CSS support need more work for Overview and the desktop launcher bridge. Keep it separate and review the project's license before distribution. |
| [Blitz](https://github.com/DioxusLabs/blitz) and [Chuzz](https://github.com/pathscale/chuzz) | Rust HTML and CSS engines. Chuzz can add Boa and has experimental V8 support. | Blitz itself lacks the page scripting runtime. A port needs the Switch window, graphics, input and network layers and tests for DOM events, scripts, forms, frames and `postMessage`. |
| [Servo](https://github.com/servo/servo) | A broader Rust browser engine with scripting. | Its [SpiderMonkey dependency](https://github.com/servo/mozjs) and renderer need Switch toolchain integration. |
| [Gosub](https://gosub.io/status/) and [Wry](https://github.com/tauri-apps/wry) | Gosub tracks browser implementation progress. Wry binds existing platform webviews. | Neither provides a ready-to-use embedded Switch browser for these pages. |

[Rust's freestanding Switch target](https://doc.rust-lang.org/rustc/platform-support/aarch64-nintendo-switch-freestanding.html) is a starting point for porting a Rust library. A self-contained browser still needs a working standard library, rendering backend and page runtime. For a standalone experiment, test the same Overview → Pod Programs → Overview and text input flow before integrating any engine with the game.

## Verification

Run host tests from the repository root.

```powershell
python -m unittest discover -s switch/tools/tests
gcc -std=c11 -O2 -Wall -Wextra -Werror -pedantic switch/tools/tests/test_skinning.c -o test_skinning.exe
./test_skinning.exe
```

Use the emulator build with `debug_log=1`. A `[present]` line summarizes 120 intervals between successful EGL swaps, including waits. A `[cadence]` line reports input and render timing. Check for a prepared `[field]` scene, the expected `[gfx]` lines and visible characters before starting the test. Measure idle and movement separately after scene entry. Keep captures and menu transitions outside those samples.

```powershell
python switch/tools/frame_times.py "$sd/debug.log" --last 30
python switch/tools/frame_times.py "$sd/debug.log" --from-present 3001 --to-present 6601
```

The second command requires the exact boundary counts in the log. Compare the reported elapsed time to wall time. Record the slowest window and intervals over 20 ms along with the average. An average near 60 alone cannot establish smooth pacing.
