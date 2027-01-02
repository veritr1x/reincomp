#!/bin/sh
# The Linux player's controller, component-list and bridge tests, on Linux:
#   player/linux/tests/run.sh BUNKER
# BUNKER is the pinned Bunker checkout (its controller_rules.c is part of the player).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
core=$out/bunker-native
python3 "${1:?usage: run.sh BUNKER}/scripts/flat_native.py" "$core"
python3 -B "$here/test_archive_movie.py"
python3 -B "$here/test_local_compiler.py"
python3 -B "$here/test_bunker_window.py"
python3 -B "$here/test_call_arguments.py"
python3 -B "$here/test_controller_pacing.py" "$1"
# The shared header disables its Summons filter when even one required API is missing.
python3 - "$core/bunker_button.c" "$here/../play_core.cpp" <<'PY'
from pathlib import Path
import re
import sys

header, player = (Path(name).read_text(encoding='utf-8') for name in sys.argv[1:])
required = set(re.findall(r'search_ui\.\w+\s*=\s*resolve\("il2cpp_(\w+)"\)', header))
available = set(re.findall(r'\bX\((\w+)\)', player.split('#define IL2CPP_NAMES(X)', 1)[1].split('IL2CPP_NAMES(IL2CPP)', 1)[0]))
if 'class_get_element_class' not in required or required - available:
    sys.exit(f'Check shared filter symbols in the Linux player. Missing {sorted(required - available)}')
PY
g++ -std=c++17 -O2 "$here/../../native/tests/mod-story.cpp" -o "$out/mod-story"
"$out/mod-story"
g++ -std=c++17 -O2 "$here/../../native/tests/master-table-queries.cpp" -o "$out/master-table-queries"
"$out/master-table-queries"
gcc -std=gnu11 -Wall -Wextra -c "$core/controller_rules.c" -o "$out/rules.o"
g++ -std=c++17 -Wall -Wextra -I"$core" "$here/test_play_controller.cpp" "$out/rules.o" -o "$out/test" -lm
"$out/test"
for region in -UREINCOMP_JP -DREINCOMP_JP; do
    for test in reflection_lookup unity_object battle_data text_layout; do
        g++ -std=c++17 -O2 -w "$region" -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" \
            "$here/test_$test.cpp" -o "$out/$test"
        "$out/$test"
    done
    g++ -std=c++17 -O2 -w -pthread "$region" -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" \
        -I"$here/../../../runtime" -I"$here/../../../host" -I"$core" \
        "$here/../../../recompiler/tests/linux-input.cpp" "$out/rules.o" -o "$out/input"
    "$out/input"
done
g++ -std=c++17 -Wall -Wextra "$here/test_component_list.cpp" -o "$out/component_list"
"$out/component_list"
g++ -std=c++17 -Wall -Wextra -pthread "$here/test_write_barrier.cpp" -o "$out/write_barrier"
"$out/write_barrier"
g++ -std=c++17 -Wall -Wextra -pthread "$here/test_engine_slot.cpp" -o "$out/engine_slot"
"$out/engine_slot"
g++ -std=c++17 -O2 -w -pthread -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" -I"$here/../../../runtime" \
    "$here/../../../recompiler/tests/linux-field-timing.cpp" "$here/../display_settings.cpp" \
    "$here/../engine_bridge.cpp" "$here/../../native/scene-shadows.cpp" -o "$out/display"
"$out/display"
g++ -std=c++17 -Wall -Wextra "$here/test_metadata_leaves.cpp" -o "$out/metadata_leaves"
"$out/metadata_leaves"
g++ -std=c++17 -O2 -w -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" "$here/test_ui_vertex.cpp" -o "$out/ui_vertex"
"$out/ui_vertex" && echo "PASS ui vertex: AddVert and AddQuad append as Unity UI does, falling back otherwise"
for region in -UREINCOMP_JP -DREINCOMP_JP; do
    g++ -std=c++17 -O2 -w "$region" -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" "$here/test_frame_rate.cpp" -o "$out/frame_rate"
    "$out/frame_rate"
done
g++ -std=c++17 -O2 -Wall -Wextra "$here/../../native/tests/frame-limit.cpp" -o "$out/frame-limit"
"$out/frame-limit"
g++ -std=c++17 -O2 -Wall -Wextra "$here/test_load_gc.cpp" -o "$out/load_gc"
REINCOMP_DECK=0 "$out/load_gc"
REINCOMP_DECK=1 "$out/load_gc"
g++ -std=c++17 -Wall -Wextra "$here/test_memory_room.cpp" -o "$out/memory_room"
"$out/memory_room"
# The memory collector and the search for unused assets, which stop the game while they run.
g++ -std=c++17 -O2 -pthread -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" \
    "$here/../../native/tests/gc-mark.cpp" -o "$out/gc_mark"
"$out/gc_mark"
g++ -std=c++17 -O2 -Wall -Wextra "$here/../../native/tests/live-objects.cpp" -o "$out/live_objects"
"$out/live_objects"
for region in -UREINCOMP_JP -DREINCOMP_JP; do
    g++ -std=c++17 -O2 -w -pthread "$region" -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" \
        -I"$here/../../../runtime" -I"$here/../../../host" "$here/test_gc_registers.cpp" \
        "$here/../../../host/nonlocal_jmp.cpp" "$here/../../../runtime/runtime.cpp" -latomic -o "$out/gc_registers"
    "$out/gc_registers"
done
g++ -std=c++17 -Wall -Wextra "$here/test_standard_streams.cpp" -o "$out/standard_streams"
"$out/standard_streams"
# Display's Supersampling: its rules, and the player builds it in and wraps the engine's calls with it.
g++ -std=c++17 -Wall -Wextra "$here/test_supersample.cpp" -o "$out/supersample"
"$out/supersample"
grep -q 'supersample\.cpp' "$here/../CMakeLists.txt" && grep -q 'wrapLinuxDisplay(name,' "$here/../engine_bridge.cpp" &&
    grep -q 'wrapLinuxSupersample(name,' "$here/../upscaler.cpp" &&
    grep -q 'setLinuxSupersample(next.supersample)' "$here/../display_settings.cpp" ||
    { echo "FAIL the player does not build in or call supersampling"; exit 1; }
g++ -std=c++17 -O2 -w -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" -I"$here/../../../runtime" -I"$core" \
    "$here/test_bunker_events.cpp" "$here/../bunker_events.cpp" -o "$out/bunker_events"
"$out/bunker_events" 2>/dev/null
# Issue 22: a change in Pod Programs returns the game to its title (Bunker's title_now.c, built into the player).
gcc -std=gnu11 -Wall -Wextra -c "$core/title_now.c" -o "$out/title_now.o"
g++ -std=c++17 -Wall -Wextra -I"$core" "$here/test_title_now.cpp" "$out/title_now.o" -o "$out/title_now"
"$out/title_now" 2>/dev/null
grep -q 'title_now\.c' "$here/../CMakeLists.txt" && grep -q 'linuxTitleFrame(resolve,say)' "$here/../play_core.cpp" ||
    { echo "FAIL the player does not build in or call title_now"; exit 1; }
# Issue 63: the story's recent dialogue, its pause and their buttons (Bunker's story_log.c, story_pause.c and story_hud.c).
if [ -e "$core/story_log.c" ]; then
    for part in story_log story_log_format story_pause story_hud $([ ! -e "$core/story_voice.c" ] || echo story_voice); do
        gcc -std=gnu11 -Wall -Wextra -c "$core/$part.c" -o "$out/$part.o"
        grep -q "$part\.c" "$here/../CMakeLists.txt" || { echo "FAIL the player does not build in $part.c"; exit 1; }
    done
    grep -q 'linuxStoryFrame(resolve,say,' "$here/../play_core.cpp" && grep -q 'core.pause=story_pause_key' "$here/../play_core.cpp" ||
        { echo "FAIL the player does not call the story's pause"; exit 1; }
    grep -q 'storyHudInput(input)' "$here/../play_core.cpp" && grep -q 'onStoryWheel=linuxStoryWheel' "$here/../game_assembly.cpp" ||
        { echo "FAIL the log in the game does not get the input"; exit 1; }
fi
# Issue 23: the return to the title unloads the transition scene (restart_scene.cpp, wrapped at link).
g++ -std=c++17 -O2 -w -DADDRESS_SIZE_BITS=64 -I"$here/../../../third_party/remill-include" -I"$here/../../../runtime"     "$here/test_restart_scene.cpp" "$here/../restart_scene.cpp" -o "$out/restart_scene"
"$out/restart_scene" 2>/dev/null
grep -q 'restart_scene\.cpp' "$here/../CMakeLists.txt" && grep -q 'foreach(entry .*836175ec' "$here/../CMakeLists.txt" &&
    grep -Fq -- '--wrap=sub_${entry}' "$here/../CMakeLists.txt" ||
    { echo "FAIL the player does not build or link restart_scene.cpp's wrap"; exit 1; }
# Bunker's game-code fixes in the library the lift reads (needs the Global libil2cpp.so).
if [ -n "${REINCOMP_TEST_IL2CPP:-}" ]; then
    REINCOMP_TEST_BUNKER=$1 python3 "$here/test_bunker_library_patches.py"
fi
# Compare the desktop variants against the flattened Bunker 2.14.0 headers.
# Mobile now shares assist switches, combos and the warning and dodge cues.
# Desktop retains its own hit timing, stagger feedback and input buffering.
if [ -f "$core/real_time_battle.h" ]; then
    for header in "$here"/../../../host/real_time_*.h; do
        upstream="$core/${header##*/}"
        if cmp -s "$header" "$upstream"; then continue; fi
        case "${header##*/}" in
            real_time_arena.h)  base=8be3e1feb40f012ffa574a83e292789afcaa1bb879fe75284ed53e7b4f26b6c7 ;;
            real_time_battle.h) base=296c2a5d3544764f433d1ff82161b78c73291db3161e23f20ebf57f723f0f4b3 ;;
            real_time_camera.h) base=be191157a078abf39c974bc787a0f02273db8bf95174b0ad028864b20e75697d ;;
            real_time_controls.h) base=efe11252395e3d55ab1cda477ad8df19c1393752d11083febdecf987fec8c0bb ;;
            real_time_scene.h)  base=86042a03a56a7f2719ba0b2ce2ffe3a954add00b3c7af83bf4816ae641eb5566 ;;
            real_time_view.h)   base=be01e6516ed9c811779365c0ce6ed86c3ea7350055b6d618440414df3c736bf5 ;;
            *) cmp "$header" "$upstream"; continue ;;
        esac
        printf '%s  %s\n' "$base" "$upstream" | sha256sum -c -
    done
fi
# Battle scheduler and device handoffs are shared by Windows and Linux.
g++ -std=c++17 -O2 -Wall -Wextra "$here/../../native/tests/real-time-battle.cpp" -o "$out/real_time"
"$out/real_time"
# Display's frame rate overlay (Bunker's frame_stats.c): what it is told, and that the player feeds it.
g++ -std=c++17 -Wall -Wextra "$here/../../native/tests/frame-picture.cpp" -o "$out/frame_picture"
"$out/frame_picture"
grep -q 'shown=current.frameStats' "$here/../display_settings.cpp" &&
    grep -q 'frameStats(shown)' "$here/../display_settings.cpp" &&
    grep -q 'frame_stats_rules\.c' "$here/../CMakeLists.txt" ||
    { echo "FAIL the player does not build in or feed the frame rate overlay"; exit 1; }
# The native controller every player shares, its game side, and the phones' bridge against Bunker's core.
g++ -std=c++17 -O2 -Wall -Wextra "$here/../../native/tests/pad-native.cpp" -o "$out/pad_native"
"$out/pad_native"
g++ -std=c++17 -O2 -Wall -Wextra -pthread "$here/../../native/tests/pad-native-game.cpp" -o "$out/pad_native_game"
"$out/pad_native_game"
# The game side looks its objects up through Unity's internal calls: the player's resolver must give them
# (1.3.0 and 1.4.0 did not, and died at address 0 with a controller connected), and a resolver that does
# not must find nothing.
grep -q 'strcmp(name,"il2cpp_resolve_icall")' "$here/../play_core.cpp" ||
    { echo "FAIL play_core.cpp's resolver does not offer il2cpp_resolve_icall"; exit 1; }
g++ -std=c++17 -O2 -Wall -Wextra -pthread "$here/../../native/tests/pad-native-icall.cpp" -o "$out/pad_native_icall"
"$out/pad_native_icall"
g++ -std=c++17 -O2 -Wall -Wextra -pthread -I"$core" "$here/../../native/tests/mobile-pad.cpp" -o "$out/mobile_pad"
"$out/mobile_pad"
# The free camera: the controls both desktop players share, and Bunker's camera code is built in and called.
g++ -std=c++17 -Wall -Wextra "$here/../../native/tests/free-cam-controls.cpp" -o "$out/free_cam_controls"
"$out/free_cam_controls"
python3 "$here/../../native/mod_player.py" "$core" "$out"
gcc -std=gnu11 -Wall -Wextra -Werror -I"$core" -fsyntax-only "$out/free_cam.c" "$out/free_cam_ui.c" "$out/free_cam_pose.c" "$out/controller_actions.c" "$out/battle_mods.c" "$out/battle_mods_ui.c"
# Only the HUD layout runs in this test. Drop the unrelated Unity callbacks.
gcc -std=gnu11 -Wall -Wextra -Werror -O2 -fwhole-program -I"$out" -I"$core" "$here/../../native/tests/battle-hud.c" -o "$out/battle_hud"
"$out/battle_hud"
gcc -std=gnu11 -Wall -Wextra -Werror -I"$core" "$here/../../native/tests/external-follow.c" -lm -o "$out/external_follow"
"$out/external_follow"
# The staged camera links the same WASM interpreter as the game.
field_lib=${REINCOMP_FIELD_LIBRARY:-}
if [ -z "$field_lib" ]; then
    cargo build --locked --release --manifest-path "$here/../../../host/field_vm/Cargo.toml" --target-dir "$out/field-vm"
    field_lib="$out/field-vm/release/libreincomp_field.a"
fi
gcc -std=gnu11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -I"$out" -I"$core" \
    "$here/../../native/tests/external-player.c" "$out/battle_mods.c" "$out/battle_mods_settings.c" \
    "$out/free_cam.c" "$out/free_cam_pose.c" "$out/free_cam_ui.c" "$field_lib" -Wl,--gc-sections -pthread -ldl -lm -o "$out/external_player"
(cd "$out" && ./external_player)
gcc -std=gnu11 -Wall -Wextra -Werror -fsyntax-only "$core/free_cam.c" "$core/free_cam_pose.c" "$core/free_cam_ui.c"
grep -q 'free_cam_ui\.c' "$here/../CMakeLists.txt" && grep -q 'freeCamFrame();' "$here/../play_core.cpp" &&
    grep -Fq 'method==linuxFreeCamLateUpdate() ? linuxFreeCamLate : linux_header::after(method)' "$here/../game_assembly.cpp" &&
    grep -Fq 'if (!exception || !*exception) after(reinterpret_cast<void *>(args[1]));' "$here/../game_assembly.cpp" &&
    grep -q 'fly(!inactive' "$here/../desktop_input.h" ||
    { echo "FAIL the player does not build in or call the free camera"; exit 1; }
