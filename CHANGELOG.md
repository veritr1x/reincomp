# Changelog

What changed, newest first, by date and area. A release's heading comes
above the dated sections it holds.

## 1.19.0 (2027-01-02)

### Story controls

- Hear a line again from the story's **LOG**. Lines with voice acting have a speaker beside them. Click or tap one to play its voice, and again to stop. The story stays paused, and its own voice goes on from where it was when you close the log. Lines logged before this update have no speaker.
- **LOG** stays beside AUTO on the first stairs of the story. It used to drop far below, under a message box that was not there.

### Story characters

- Characters you put in someone else's place under **Pod Programs › Mods** can climb ladders and jump down. Kainé in Yurie's place used to stop at the library's ladder, and the story never went on ([issue 64](https://github.com/veritr1x/reincomp/issues/64)). The game may ask for a small download the first time.
- They are also no wider than the character they replace, so they no longer get stuck beside a wall after a jump.

### Real-time battles

- Choose the camera for your battles. **Cinematic**, the new default, follows from behind your fighter with a wider view. **Tactical** is the high view from earlier versions. **Original** stays low and close, like the turn-based battles. Press **C** or **D-pad down** to switch, or tap **Camera Style** in the in-battle **MODS** dialog. Your choice is kept ([issue 65](https://github.com/veritr1x/reincomp/issues/65)).
- The list of controls at the top no longer runs under the **MODS** button.
- On Linux, the game no longer closes when an enemy's attack hits the fighter you control.

### Controllers

- **A** ticks the checkbox you chose with the D-pad, once per press. In some dialogs it pressed OK or ticked the box twice, so nothing changed ([issue 66](https://github.com/veritr1x/reincomp/issues/66)).
- The D-pad responds sooner on screens with many buttons, and left and right leave a list that only runs up and down.
- In the in-battle **MODS** dialog, **A** keeps switching the row you chose, and **B** or **Esc** only closes the dialog. A second **A** used to close it, and Back also opened the battle's menu.
- On Windows and Linux, give actions to the right and middle mouse buttons, the Back and Forward buttons and the wheel. **Pod Programs › Controller** has a new **Mouse** column on every tab, beside the controller and keyboard. Each tab has its own, so the wheel can switch characters in a battle and still scroll lists in the menus. On the **Real-time** tab you can also change left click, which attacks until you do.
- Mouse Back does what **Esc** does on more screens. It now leaves the main menu and Summons, and closes an item's pop-up. It also works on Linux.
- On Windows and Linux, the mouse cursor is hidden while you use the controller, in the game and in Bunker. Move the mouse or click to bring it back ([Bunker issue 47](https://github.com/veritr1x/bunker/issues/47)).

### Fights on Windows with a Radeon card

- Shorter freezes at the start of a fight. Radeon drivers can leave part of the work on an effect until the game first draws it. **Prepare shaders** now draws the battle effects once, out of sight, before the game starts. In our tests on a PC with integrated Radeon graphics, the longest freeze at the start of a fight fell from about 0.5 to about 0.1 seconds.
- Some newer cards, such as the RX 7600 and RX 7800 XT, need up to 0.1 seconds to load each effect that was saved for them. That made loading screens longer and the game stutter. **Prepare shaders** now times your card once. If loading is slow, the game builds its effects from their source instead, which was much faster in the logs we have from both cards. The first start prepares all effects again, which can take several minutes. We have no such card to test with, so please tell us in [issue 61](https://github.com/veritr1x/reincomp/issues/61) or [issue 48](https://github.com/veritr1x/reincomp/issues/48) whether it helps.
- Short hitches in a fight can still happen, mostly the first time an effect is shown.

### After installing Windows again

- The game starts again after you reinstall Windows, or with its disk in another computer. Only the Windows account that first played could open the game's downloads, so a new account waited on a loading screen for ever. New downloads no longer belong to one account. The launcher sets the old ones aside, and the game makes them again from your own files. Your save is not touched.

### Updating on Windows and Linux

- One **Update** button installs the new version. A single progress bar shows the whole download in MB with the time left, and **Cancel** stops it before anything is replaced.
- A canceled or interrupted update continues from what it had already downloaded. Notices that did not change are not downloaded again.
- If an update fails, the launcher says why and offers **Try again**. Your installed version keeps working.
- If the website is missing the ready-made Windows game files, **Update** installs a compiler package instead. The next start then compiles the game on your PC, which can take tens of minutes. You can minimize the window while it works.
- The update from 1.18.0 still runs with the old updater. You will see these changes from the next update on.

### RecompLauncher

- On Windows, an update could leave the previous version's `GameAssembly.dll` in the game if you started `launcher.exe` directly or had **Easy Setup** turned off. The launcher now puts the new one in place itself.
- On Linux, an update removes the prepared players of earlier releases, about 740 MB each. Saves, settings and resources stay.
- Checking for an update no longer opens a build window.
- A player from the web builder that you added to RecompLauncher now tells you to open it directly to update.

### Building for Windows

- The web builder and the offline builder show how much of the game runtime has downloaded. You can also choose **Compile locally on first launch** to build it on your own PC.

### Mission passes

- Earn a finished mission pass again with **Reset pass** in **Pod Programs › Mission Editor**, on the **Pass · Daily** and **Pass · Special** tabs. Claim anything waiting first, because unclaimed rewards are lost.

### Updating

Global and JP include [Bunker 2.20.0](https://github.com/veritr1x/bunker/releases/tag/v2.20.0). Use **Update** in the player, or the [web builder](https://veritr1x.github.io/bunker/) to rebuild from your own files for Windows, Linux, Android, iOS or Switch. Keep your finished builds private.

## 1.18.0 (2027-01-01)

### Story controls

- Open **LOG** beside SKIP or AUTO to reread up to 120 recent lines and see who said them. The story pauses while the log is open. Your recent dialogue stays available after a restart.
- Press **P** on Windows or Linux to pause and resume the story. In **Pod Programs › Mods › Interface**, you can add a pause button or hide LOG. These controls leave battles and movies running.

### Brazilian Portuguese

- [Bunker 2.19.0](https://github.com/veritr1x/bunker/releases/tag/v2.19.0) includes **Português (Brasil)** for the game, the Archive and Bunker. Thanks to **HunterBr2099** for the translation. Choose it in **Pod Programs › Language**, keep Global set to English and return to the title screen if prompted.

### Switch

- The player checks for a new release when it starts and can install it on the console. Your game files, saves and settings stay in place, and the previous version is kept until the new one has started twice. Choose whether to check, and whether to ask first, under **Options**. Replace the NRO by hand once more to get this version.
- Global and JP now include the Notices list, articles and Premium announcement artwork in the NRO. The updater reuses the installed pack when it matches the new release and downloads a verified replacement when needed.
- Back up your Switch folder and replace only the NRO from the [web builder](https://veritr1x.github.io/bunker/). Keep your saves and `revision/0` in place.

## 1.17.0 (2027-01-01)

### Battle Mods and Eco Mode

- Open **Pod Programs › Mods › Battle** to set **No Death**, **One Hit** and **Zero Cooldown** for the next fight. Turn off **Enable Battle Mods** to hide **MODS** without losing your choices. You can still change the effects mid-fight by tapping **MODS** while the button is enabled.
- Eco Mode now fits the battle controls to the screen and keeps the Auto Round label and lap count on one line.

### Real-time battles on Windows

- The camera leaves room for a giant even when you target a smaller enemy.
- Tap attack when **LINK** appears above your fighter to chain the next swing and deal extra stagger. **LINKED** confirms the timing. Dodge warnings take priority.
- Dodging a damaging hit also avoids poison and other negative effects attached to that impact. Poison already on your fighter keeps ticking.

### Windows

- Loading screens, menus and fights pause for much less time while the game searches its memory for unused files. In the same test fight, each search took 0.05 to 0.1 seconds instead of 0.17 to 0.24.

### Radeon on Windows

- Effects hold up the game far less the first time they appear. **Prepare shaders** gave the game a program from the Radeon driver's cache that still had to compile when it was first drawn. It now builds every effect completely, keeps the results and adds them to the game's own cache. On a built-in Radeon, drawing the 158 programs of a test fight for the first time took 0.35 seconds instead of 4. The first start after this update prepares the shaders once more and uses about 220 MB of disk space.

### Linux and Steam Deck

- The player keeps the resolution you selected in Bunker when Linux starts.
- Fights and Subjugation waves start with much shorter pauses. The game searches all of its memory for unused files at these moments, and stood still for up to 0.6 seconds each time on a Steam Deck. In the same test fight on a desktop processor, each search now takes 0.06 to 0.16 seconds instead of 0.6 to 0.8.
- Collecting the game's memory uses several processor cores, as on Windows.
- Turn-based fights prepare their code, results and memory behind the loading screens, like the Windows player.
- Fixed a rare hang while the game collected its memory.

### Easy Setup and desktop builds

- Windows Easy Setup picks the player package even when an offline builder is available. The two offline builder ZIPs now end in `-devel.zip`. If a master data file fails verification, Easy Setup explains what went wrong and reports the expected and selected file sizes when they differ.
- The desktop compiler now translates the remaining supported ARM64 instructions ahead of time. It also optimizes frequently used calls and jumps. Windows reuses validated Unity script lookups.

### Updating

Global and JP include [Bunker 2.18.0](https://github.com/veritr1x/bunker/releases/tag/v2.18.0), which protects purchases and inventory changes when the game retries a request. Use the [web builder](https://veritr1x.github.io/bunker/) to rebuild from your own files for Windows, Linux, Android, iOS or Switch. Keep your finished builds private. On Switch, back up your folder and replace only the NRO. Leave your saves and `revision/0` in place.

## 1.16.3 (2026-12-30)

### Memoirs in Global and JP

- Selling memoirs refreshes the list, Held count and gold even if the game retries a slow sale. Large collections take less time and memory to update.
- New quest memoirs go to the **Gift Box** when storage is full, after auto-sale. Existing memoirs stay in your inventory, including those above 999. Make room before claiming overflow gifts.

### Windows graphics

- FSR 3.1 now recovers when the game replaces its OpenGL context, including when you change V-Sync. The player finishes queued frames and rebuilds the upscaler without changing your saved display settings.
- To try the experimental Mesa Zink renderer for one launch, keep **Renderer** set to **GPU** and start the Windows player with `-zink`. You need a Vulkan driver. Shader preparation, HDR, upscaling and supersampling stay off during the test. Start normally to return to your usual settings. See the [renderer guide](https://github.com/veritr1x/reincomp/blob/v1.16.3/launcher/README.md) for details.

### Updating

Both editions include [Bunker 2.17.3](https://github.com/veritr1x/bunker/releases/tag/v2.17.3). Use the [web builder](https://veritr1x.github.io/bunker/) to rebuild from your own files for Windows, Linux, Android, iOS or Switch. Keep your finished builds private. On Switch, back up your folder and replace only the NRO. Leave your saves and `revision/0` in place.

## 1.16.2 (2026-12-30)

This release brings [Bunker 2.17.2](https://github.com/veritr1x/bunker/releases/tag/v2.17.2) to the Global and JP players.

### Summons

- Open a banner in **Pod Programs → Content** to see its character pool, weapon pool and the guaranteed rewards for each step. The Archive shows which steps feature a costume.
- Same-day releases and reruns with matching artwork now use their own lineups. The Countdown Summons return in both editions, with seven weekly selections and a combined lineup.

### Story animations

- Restoring **Original** in Pod Programs keeps the current story animations available until the game refreshes its asset list. This fixes the transition back to the title screen when texture packs are active or you edit the setting twice before signing in.

### Updating

- Use the [web builder](https://veritr1x.github.io/bunker/) for Windows, Linux, Android, iOS or Switch. Build from your own game files and keep the finished build private.
- On Switch, back up your folder and replace only the NRO. Keep your saves and `revision/0` where they are. The first launch can take several minutes while Bunker prepares the banners.

## 1.16.1 (2026-12-29)

This release includes [Bunker 2.17.1](https://github.com/veritr1x/bunker/releases/tag/v2.17.1) for Global and JP.

### Windows

- RecompLauncher now gets the complete Windows ZIP. If an older install reports a missing `reincomp-<version>.pak`, back up the installation and follow the [Windows recovery steps](https://github.com/veritr1x/reincomp/blob/v1.16.1/docs/setup.md#recomplauncher-says-a-pak-is-missing-on-windows). Builds made with the web builder still need their matching EXE and PAK together.

### Story recovery

- Closing the game on a main-story victory screen no longer sends you back into a battle you already won. If your save is stuck in that loop, sign in again after updating to continue from the next field.

### Mama’s News

- Mama’s News now finishes the first anniversary countdown on Global. The announcement ends after its third caption, so you can continue to the login bonus. JP keeps all four pages.
- If a picture or movie is missing in Global or JP, the game can show a still image with the original caption. If no usable image is available, Bunker leaves the announcement out until its files are restored and keeps it marked as unread.

### Summons

- Chapter and Dark Memory Summons now offer batches that fit the box. If 56 prizes remain and you have enough tickets, you can draw 50 followed by the last six. **Summon Again** stops when there are too few prizes to repeat the previous draw.
- Featured Items and the full prize list show the same monthly stock. Event summon details show the current level first.
- Daily Summons count toward missions even on the Premium tab. Gem roulette spins no longer count.

### Switch

- The in-game **Summons Details** dialog now shows the live prize list for Chapter, Dark Memory and Event Summons. Scroll by dragging the list or using the right stick or D-pad.
- **Rates** also opens in the game. To read archived Premium announcements, install the [optional notices pack](https://github.com/veritr1x/reincomp/blob/v1.16.1/switch/README.md#optional-premium-announcements). The first Switch launch after updating or adding the pack can take several minutes while Bunker rebuilds the banners. Leave the game open until the title screen appears. If the Global Switch player keeps retrying at 20% or 60% during sign-in, close the game and reopen it once. If it returns to the title screen, tap to start again. This worked with a large save in the emulator. Keep your save and asset files in place.

Use the [five-platform web builder](https://veritr1x.github.io/bunker/) to rebuild from your own files. On Switch, close the game, back up the folder and replace only the NRO. Keep your saves and `revision/0` in place and keep your NRO private.

## 1.16.0 (2026-12-29)

This release includes [Bunker 2.17.0](https://github.com/veritr1x/bunker/releases/tag/v2.17.0). Build Global or JP with the [five-platform web builder](https://veritr1x.github.io/bunker/).

### Stories and events

- In **Bunker → Pod Programs → Mods → World**, enable **Unlock All Stories**, save and restart. Once the Library is available, you can read stories in your edition without clearing quests. Your progress, rewards and collection stay unchanged. [Library guide](https://github.com/veritr1x/reincomp/blob/v1.16.0/docs/playing.md#unlock-all-stories)
- Fresh builds and **Everything open** start with the latest run of each title in your region. Select earlier runs in **Custom banners**. Under **Content → Campaigns**, you can set quest and enhancement bonuses, start **Welcome Back** and enable **Mama’s Dream** tickets.
- Tap the heart in Summons to pin favorites without losing your place. On a local server, Exchange remembers Premium Summons and Subquests filters after restart and keeps matching tabs visible after purchases.
- On Windows and Linux, type or paste with **Ctrl+V** on any filter tab. **Backspace** removes one character at a time, including Japanese text.

### Switch updates

- Rebuild the NRO to use **Content → Campaigns**. Your NRO now includes both copies of your master data. The player installs the original when missing and keeps your saved Content settings on restart. Close the game, back up its folder and replace only the NRO. Keep your NRO private.

### Display and performance

- Windows, Linux, Android, iOS and Switch now offer **45 FPS**. You can also hide limited-time sale countdowns in **Mods → Interface**.
- On Windows with AMD Radeon graphics, shader preparation now prioritizes battle effects and covers five more Chapter 1 variants to reduce stalls during fights.

## 1.15.0 (2026-12-28)

This release includes [Bunker 2.16.0](https://github.com/veritr1x/bunker/releases/tag/v2.16.0). Build your edition with the [five-platform web builder](https://veritr1x.github.io/bunker/).

### Filters and story

- On desktop and Switch, search, sort and pin favorites in Subquests, Premium Summons, Premium Shop and Exchange. Choose **Original release** or **This run** to tell a first appearance from a rerun. [See the filter guide](https://github.com/veritr1x/reincomp/blob/v1.15.0/docs/playing.md#filtering-and-sorting).
- **Story Jump** can now rewind the main story. From Season 3 you can play the other route of **The Sun and the Moon**. Switching routes replaces your Season 2 progress. You keep your inventory and level, and first-clear rewards stay claimed. Check the preview before confirming. You can restore the pre-rewind snapshot in **Save data**.
- Deck Builder previews up to three ranked lineups and remembers your selection when you return from the Archive.
- Startup and Story Jump now repair missed tutorials on completed quests. You can tap hidden birds again, and each of the ten April 2023 blue crows gives its fixed reward once.
- Summons now count evolved weapons you own when deciding whether to show **New**.

### Switch fixes

- Restoring a snapshot in Save Data now works on Switch. Bunker backs up the current save first.
- Story Jump can now finish its automatic backup after checking a rewind. Fixed a memory leak that could interrupt the return to the title screen and prevent the game from reconnecting after an edit.
- We tested rewind and restore in Ryujinx. We still need to confirm them on Switch hardware. With effects enabled, movement and loading can still bring the emulator below 60 FPS.

### Desktop fixes

- Fixed a green tint in warm shadows when texture compression is enabled on Windows and Linux. The player rebuilds affected caches and preserves the original lighting colors.
- Sorting Subquests keeps offscreen artwork inactive. Linux builds now pick up changes to the filter list automatically.
- Updated the Windows and Linux build tools to include the new Story Rewind service even when reusing a previous build cache.

## 1.14.0 (2026-12-28)

This build includes [Bunker 2.15.1](https://github.com/veritr1x/bunker/releases/tag/v2.15.1). The [web builder](https://veritr1x.github.io/bunker/) now supports Android, iPhone/iPad/Mac, Windows, Linux and Switch.

### Switch homebrew

- To try the experimental [Switch player](https://github.com/veritr1x/reincomp/blob/v1.14.0/switch/README.md), choose **Switch** in the web builder and select your original Global or Japanese APK and matching master file. Put the resulting NRO beside the extracted `revision/0` folder from that edition. The `.nro.bin` downloads below are empty templates for the builder.
- Tap the Bunker icon or press **+ and − together** to open the original Overview page. From there, open Pod Programs, Display or Archive.
- Added 30 FPS, 60 FPS and Unlimited settings and resolutions up to 1080p. First launch prepares the shader cache. Press **B** to play early and resume preparation on the next launch. Actual frame rates depend on the scene and device.
- Reused the open game archive during scene changes so readers can load different parts of the APK without reopening it.
- Tested in Ryujinx. Some scenes dip below 60 FPS. The browser and performance on physical Switch hardware still need verification.

### Graphics

- Borderless mode on Windows now honors the selected resolution.
- Stabilized FSR and DLSS motion vectors far from the world origin. Windows diagnostics now include upscaler timings and long frames.

### Battles

- Applied the desktop battle loading and result-screen fixes to the Japanese edition. Both editions now prepare the snapshot formatters during loading.

### Events and summons

- In both editions, Abyssal and Divine characters are limited-time again. Their side weapons stay in the general pool. Characters you already own are unaffected.
- On the six paid Abyssal multi-step summons, the tenth draw of Step 1 guarantees an Abyssal character. On Steps 2 through 4, every 4★ is featured. The Rates page shows each step separately.
- Restored regional event presets and updated the notice pack for Japanese home cards, Anecdotes and the New Year's Grab Bag.

### Game files

- Fixed a loading freeze in the Cage after changing story characters or texture packs on Windows and Linux. Existing installations get the fix on update. You can leave Unlock Hidden Stories on. If you used the story cache repair tool, the first launch restores the missing cache entries automatically.

## 1.13.0 (2026-12-27)

This release comes with [Bunker 2.14.0](https://github.com/veritr1x/bunker/releases/tag/v2.14.0). The game now reads its files straight from the imported library, and mod packs can set every mod.

### Mods

- Mod packs can set every mod on the Mods page, including Story characters and the Challenges. The Mod Kit has four new example packs.
- A pack's control program receives the controller's sticks and triggers.

### Game files

- On Windows and Linux the game reads its files straight from the imported resource library, so it no longer asks to download data for content the library holds. This works with the library on another drive and on drives without hardlinks, such as exFAT, and takes no extra space.
- A library file is checked against the game's catalog the first time it is opened. A file that differs, and anything the library lacks, such as translated or modded files, still comes from the local Bunker server.
- Linux no longer checks every game file before the first start, and reads the library in place where it used to download each file again.
- The Japanese edition reads the library the same way, and Windows plays the library's movies and reuses converted bundles.
- The game data is built again once after an update, so the Library's Event Stories and Character Stories show their own text and art on installations from before 1.12.0.

### Faster

- The Archive starts ahead of time, so it opens sooner.

## 1.12.1 (2026-12-27)

This release comes with [Bunker 2.13.1](https://github.com/veritr1x/bunker/releases/tag/v2.13.1), which lets the Android app update itself again.

### Controls

- A controller's X turns auto-run on and off in the field while the AUTO button is hidden.

## 1.12.0 (2026-12-27)

This release comes with [Bunker 2.13.0](https://github.com/veritr1x/bunker/releases/tag/v2.13.0), which lets you hear and read the Archive in English, Japanese or Korean and makes Deck Builder faster and closer to the game.

### Graphics

- 3D scenes use about half the graphics memory: converted world and model textures are stored compressed (DXT1/DXT5). The game converts them again as it loads, into a new cache next to the old one.
- **Display → Texture compression** turns this off; a change applies the next time the game starts.

### Display

- Borderless fullscreen no longer shows a thin light line around the screen. The edge is black.

### Battle mods

- The **MODS** button now shows in every battle: quests, the story and Subjugation as well as the Arena. No Death, One Hit and Zero Cooldown apply there once you turn them on.
- The **Story Battles** row is gone from BATTLE MODS, and a pack's `storyBattles` control no longer changes anything.

### Real-time battles

- Attacks reach their first hit sooner, and a press up to 0.4 seconds early still counts.
- Enemies mix **QUICK** and **HEAVY** attacks with plain ones, the locked target attacks more often, and later waves press harder.
- Switching fighters just before a hit lands is an **ASSIST**: the hit misses and the new fighter can counter.
- Every fighter can answer a **BREAK** with a switch attack, shown as a **CHAIN**, and companions attack when an enemy breaks.
- Affinity and weapon type change how fast enemies stagger: the target shows **WEAK** or **RESIST**.
- A hit counter charges skills on every fifth hit in a row.
- Companions attack less often while you are attacking.
- There are sounds for the dodge prompt, an assist and a break, longer pauses on strong hits and a harder camera kick on a break.
- The second and third waves no longer stand on top of the party in quests whose waves lie far apart, such as main story quests ([#55](https://github.com/veritr1x/reincomp/issues/55)).

### Controls and menus

- **Esc** goes back from Summons, the Menu and other pages that ignored it, and **B** does the same on a controller.
- **F11** shows and hides the frame rate overlay while you play.

### RecompLauncher

- **Both editions in one installation.** Install adds NieR Re[in]carnation (Global) and NieR Re[in]carnation (Japanese, JP) to the Library, each with its own setup and saves. An existing Global installation keeps its files and saves.
- Started from RecompLauncher, Bunker no longer checks for or offers releases: RecompLauncher installs them, and Options says so.

## 1.11.0 (2026-12-25)

This release comes with [Bunker 2.12.0](https://github.com/veritr1x/bunker/releases/tag/v2.12.0), which adds titles and albums to the Archive’s music.

### Higher frame rates

- Story text no longer runs too fast.
- Mama and the Carrier no longer fall behind when you run.
- Characters no longer move too fast above 240 fps.

### Display settings

- Most settings now apply as soon as you save, without a restart. For a new renderer or graphics card, **Display** offers to restart the game.
- You can turn on **V-Sync** to prevent tearing.
- A new installation starts in a 1080p window. The 1600 × 900 choice is gone.
- Larger shadow maps no longer make lit surfaces flicker.
- The frame rate overlay says HDR while HDR is on.

### Loading

- The Windows game no longer freezes now and then while it loads.

### Controls and menus

- Press **E** to examine, enter or talk. Enter still works.
- **Esc** and **B** close the game’s menu.
- Pages change with a short fade, and opening Bunker over the game no longer shows an old page first.
- **Mods** uses the full width of a wide window.
- The question before a save import shows its text again.

### Installing and updating

- Every builder now takes the game as one `.apkm`, `.xapk` or `.apks` file, Global and Japanese.
- On Windows, each installation now keeps its own game settings. Your current ones are carried over.
- You can update from a terminal with `-update` on Windows or `--update` on Linux ([#52](https://github.com/veritr1x/reincomp/pull/52)).
- The server for other devices can start with the computer ([#51](https://github.com/veritr1x/reincomp/pull/51)). On Linux, you can now play on that computer while it runs.

## 1.10.0 (2026-12-25)

This release comes with [Bunker 2.11.0](https://github.com/veritr1x/bunker/releases/tag/v2.11.0): stories and a better 3D viewer in the Archive, more choice in **Bunker’s All in One**, and fixes for stamina, Arena rewards and Blackhorn weapons ([#50](https://github.com/veritr1x/reincomp/issues/50)).

### Faster and smoother

- The Windows game draws nearly twice as many frames. The Japanese edition gets only part of this for now.
- Fights and new scenes freeze far less, because shaders are now prepared before the game starts. This takes half a minute or more the first time, and you can skip it ([#48](https://github.com/veritr1x/reincomp/issues/48)).
- Connecting headphones or a USB hub no longer freezes the game for a moment on Windows.
- The game no longer gets stuck on slow software rendering ([#49](https://github.com/veritr1x/reincomp/issues/49)).
- The game no longer gets stuck before the title screen. On Windows, this happened in about one start in 60.

### Display settings

- You can choose an **Unlimited** frame rate and which graphics card runs the game.
- **Screen** and **Graphics** now have their own tabs.
- NVIDIA DLSS is only offered when the game runs on an NVIDIA card.
- Power saving keeps the frame rate you chose instead of dropping to 10 FPS.
- The small labels in the frame rate overlay stay readable.

### Launcher

- The new design stays on screen from **Deploy** until the game appears, on Linux too.
- It shows how much time is left while it checks, imports or downloads files.
- On Linux, lists in the Bunker no longer scroll on their own when a controller is connected ([#33](https://github.com/veritr1x/reincomp/issues/33)).

## 1.9.1 (2026-12-23)

- **Windows update fix.** The 1.9.0 web builder used a different notices pack from the published executable. If you saw “The rebuilt executable differs from the published release,” reopen the launcher and choose **Options → Check for updates → Update and restart** for 1.9.1. You can keep your current installation and saves.
- **Global and JP on Windows and Linux** now use the same 1,250 notices as Bunker 2.10.2 across the web builders, offline builders and RecompLauncher. Three anniversary articles clarify draw limits, ticket options and ten-pull guarantees.
- When you launch the updated player, it refreshes known older copies of the official notice pack. Custom packs are preserved.
- **Pod Programs › Costumes › Review karma** explains how to choose effects and opens an eligible costume. Compare the current and proposed effects before confirming.
- **Bunker’s All in One** uses the game’s lettering on its large panel. The unlimited free single and ten-pulls still give each of the 808 rewards an equal chance.

Coming from 1.7.0? See the [1.9.0 release notes](https://github.com/veritr1x/reincomp/releases/tag/v1.9.0) for the in-game filters, 3D Archive studio, restored events, save imports and performance improvements included here.

## 1.9.0 (2026-12-23)

Since **re[in]comp 1.7.0**, the Windows and Linux players have gained the Archive’s 3D studio, in-game summon and quest filters, and Bunker 2.10.0’s expanded Global and JP catalogs. This release also reduces pauses when opening Exchange, setting up a quest or entering a battle.

### Smoother play on Windows and Linux

- Reduced repeated work when scrolling inventory, opening Exchange and laying out item descriptions. Quest setup and enemy wave changes reuse more of the data the game has already looked up.
- Reduced stutter when entering turn-based battles on Windows. Controller handling does less work between inputs, and native gamepad movement starts enabled.
- **Pod Programs › Display › Frame rate overlay** now works while the game is running. Pick a corner to see FPS, frame time, 1% lows, a ten-second graph, render and output resolutions, the upscaler actually in use and the frame cap. If FSR 4 or DLSS falls back, the overlay shows what took over. The FPS selector no longer has a progress bar.

### Find a costume, then find its summons

- Open a costume in **Archive** to see which summons feature it. Browse the campaign timeline, or use the **3D studio** to preview weapons and poses and explore locations and objects.
- **Summons › Filter** changes the list in the game. Combine a character, costume series or preferred weapon with cost, campaign and summon type. Search, sort and check the number of matches before applying.
- **Chapter** filters by story arc and chapter. **Event** filters by series, ticket tier and volume. The **Subquests** filter stays beside the title, including after a character selection. It stays off EX Character Quests.

### Daily draws and an optional 808-item summon

- **Daily Summons** returns to Premium. Take the five free draws from the banner or Mama’s Room. They share one allowance, and the banner returns at the next daily reset.
- Enable **Bunker’s All in One** under **Pod Programs › Mods › Summons** to put it first in every content mode. Singles and ten-pulls are free and unlimited. All **280 costumes and 528 eligible weapons** have equal odds. Starter, story and Dark weapons are excluded.
- All in One leaves the FREE badge available for other offers. Fixed overlapping free ten-pull buttons, missing reward icons and weapon art spilling onto the wrong steps.

### More to play in Global and JP

- **Everything Open** gains **95 Global and 100 JP premium shops**. Each region also gains **38 Event summon boxes**, with corresponding quest tickets and exchanges.
- Restored five hidden summon reruns, missing Record events, quest posters and door banners. Global players can opt into **14 additional JP quests**.
- Corrected Calendar dates, daily rotations, exchange windows, elemental weapon pools and ticket costs. The Japanese Calendar uses JP campaign windows and excludes Global-only offers.

### Saves and progression

- Importing a backup **adds its players** alongside the ones you already have. You can delete individual players from the Players page.
- Fixed the Friends list stopping at 70/100, missing stamina from Take All, missing lost items in Mama’s Room, low-AP Arena matchmaking, opponent equipment, Hidden Story unlocks and monthly pass rewards.

### Building a player

- The published builders use prepared runtimes. Local builds can compile game code on first launch for both Windows regions. Linux Global offers this as an experimental option. The progress screen shows how much work remains.
- See [Bunker 2.10.0](https://github.com/veritr1x/bunker/releases/tag/v2.10.0) for the full catalog changes and remaining historical gaps, including the unavailable JP New Year’s Grab Bag Vol. 3 exchange.

## 1.8.0 (2026-12-22)

*Local candidate. These changes first shipped publicly in 1.9.0.*

### Desktop

- **Archive.** Preview weapons, poses, locations and objects in the 3D studio. Follow the timeline or open a costume to find its summons.
- **Summon and quest filters.** Narrow the list in the game. Premium filters include characters, costume series and preferred weapons. Chapter and Event have their own options.
- **First launch.** Windows and Linux builders can defer compilation to the first launch. Progress screens show how much work remains.
- **Battle entry.** Reduced pauses when entering turn-based battles on Windows.

### Bunker 2.9.0

- **Daily Summons.** Use your five free daily summons from Premium or Mama’s Room. Both share one allowance. The banner disappears after the draw and returns at the next daily reset.
- **All in One.** Turn on this optional mod in Pod Programs for free singles and ten-pulls in every content mode. All 280 costumes and 528 eligible weapons have equal chances.
- **Returning content.** Restored missing summons, five reruns and Record events. Additional Japanese campaigns can be enabled individually. Corrected ticket pricing, elemental lineups and step artwork.
- **Players.** Importing a save adds its players and keeps the current ones. The Players page also has a delete action.
- **Gameplay.** Fixed lost items in Mama’s Room, friend support, Arena rankings and equipment, Hidden Story conditions and monthly pass rewards.

## 1.7.0 (2026-12-21)

### Desktop

- **Zoom.** Hold Ctrl and turn the mouse wheel to pinch, on Windows and
  Linux: the map, the 3D viewers and anything else that zooms with two
  fingers zooms in and out, without a touch screen.
- **Controller log on Linux.** The Bunker pane writes what it does with
  controllers to `.reincomp/bunker-pad.log`, which the log export includes:
  the controllers it took or skipped, which one is active and why, and each
  scroll or cursor move with the stick values behind it. Attach it to a report
  of ghost input in the pane
  ([#33](https://github.com/veritr1x/reincomp/issues/33)).

### Bunker 2.8.1

- **Unlimited packs.** A new mod in Pod Programs › Mods › Items & shops lets
  you buy packs priced in money again and again, including ones you could buy
  only once, and brings back packs that already sold out.
- **Update banner.** The overview's update banner is half the height, with
  one solid button; **Later** is its close button and **What's new** a link.
- **Missions and fixes.** Character quest missions whose quest is already
  cleared count as done. The 10x summon ticket takes the ten-draw button, a
  level-up adds the new maximum to stamina, an Anecdote's back arrow closes
  the page, and daily and pass windows that were replaced now close.
- **Server.** Lunar Tear moves to its upstream main, with Bunker's Arena
  season rules, mission engine and Anecdotes kept on top.

## 1.6.0 (2026-12-20)

### Bunker 2.7.0

- **Updates in the overview.** A launcher update shows in the overview's own
  banner, with what's new, the install's progress and the usual buttons,
  instead of the classic launcher page. After **Later**, an Update icon stays
  in the top row beside Display; select it to see the offer again.
- **Arena.** Points per battle follow newer Lunar Tear's rule, fitted to
  recorded battles. Seasons 001-013 start at 16,500 points and later seasons
  without starting tiers at 18,000; the 36,000 / 29,000 / 22,000 / 18,000
  tiers go only to players who join in a season's first week. Rank rewards
  arrive in the gift box.
- **Event summons.** Sixteen event summons show their rarer prizes on Lv. 7,
  the box that refills, instead of only the art.
- **Rewards and drops.** Subjugation's weekly and daily rewards pay as the
  game's reward dialog describes, and Daily Reward+ doubles the daily one.
  Memoirs drop and grow as in newer Lunar Tear. Deck bonus drops, hidden
  Black Birds and sold-out packs each count once.
- **Server.** Requests are checked in full before anything is spent, a save
  that fails to read is never written back in part, and restarting the server
  no longer makes the game download the master data again.

### Desktop

- Saved sound volumes apply as soon as the game's audio starts, instead of
  a few seconds after the title screen, so the start no longer plays at the
  standard levels.

### Mods

- [Field programs](https://github.com/veritr1x/reincomp/blob/v1.6.0/docs/game-hooks.md)
  can set the character's movement speed, draw images in their overlays,
  play up to 64 animation clips, including clips from the pack's own bundle,
  and hide or move the Mama button and the touch interact button. A program
  can also swap the field character for another one in place. Overlay labels
  accept any UTF-8 text.
- [External mods](https://github.com/veritr1x/reincomp/blob/v1.6.0/docs/external-mods.md)
  can replace the game's bundles on Android and iOS too, with `bundles.android`
  and `bundles.ios`.

## 1.5.0 (2026-12-20)

### Bunker 2.6.1

- **Imported accounts.** A save made from an official account's tables
  carries on where the account stopped. Subjugation Battles show the
  account's scores, a Fate Board it had climbed stays climbed at the first
  visit, and the Arena starts from the points of its last week instead of 0.
  Import the tables again to get this for an account imported earlier.
- **Ticket summons.** Premium summons take tickets: while you hold some, the
  one-draw button uses a ticket and its confirmation offers 1, 5 or 10 draws.
  Element 4★ guaranteed tickets are kept as one stack per element.
- **Loadout.** A deck with an empty slot before a filled one no longer shows
  a blank party panel with 999999 HP in battle.

### Desktop

- The game starts from exFAT and FAT32 drives. It used to stay at 60% on the
  first loading screen there, because it could not create its folders.
- Linux: the player no longer crashes at launch with a controller connected,
  which always happened on a Steam Deck.
- RecompLauncher installs the Global build again: the Japanese archives have
  names of their own, so the launcher no longer picks one of them instead.
- Updates no longer stop with "Release file failed verification" when a download
  is cut off: the launcher retries it, up to four times.

## 1.4.0 (2026-12-19)

### Bunker 2.5.0

- **Top bar.** Bunker's button is in place from the first frame and stays
  there: the stamina and gem counters no longer slide, and the row no longer
  jumps back and forth on pages such as Summons and Loadout.
- **Mama's notice.** With Everything open, the dots under Mama's notice no
  longer run off both sides of the screen: the dots that fit on the notice
  are shown around the current one, with an arrow at each end that has more.
- **Phones.** Plain Bunker on Android and iOS gets the D-pad focus on menu
  screens and the Native gamepad movement setting, and D-pad left uses the
  rightmost character's first weapon skill in real-time battles again.

### Controllers

- Screens with hundreds of controls, such as the Recollections of Dusk
  loadout, stay smooth while the D-pad focus moves around them.

### Real-time battles

- A wave's enemies spread out instead of standing packed together, and later
  waves no longer appear right in front of the party. Between waves the
  camera follows the party to the next stage.

### Desktop

- `frame-times.log` keeps each second's FPS and worst frame and a line for
  every dropped frame, with the time and the scene, for reporting stutters.
- The web builder retries a dropped download instead of ending the build
  with "Failed to fetch".

## 1.3.0 (2026-12-19)

### Bunker 2.4.0

- **Summons.** Summons draw the regular series' general pool from the game
  data, growing with the calendar; **Everything open** draws the whole
  end-of-service pool. A character's weapon comes with the character and is
  never drawn alone, event costumes are no longer featured, and a repeat
  character pays 20, 16, 14, 12 or 10 texts by prize rank.
- **Japan.** A Japanese installation's Original calendar replays Japan's own
  history from its launch, and Japan's summons from launch to spring 2021 are
  back, with their art.
- **Notices.** Each of the 26 Japan-only summons you can opt into on Global
  has its own notice, with its banner, draws, featured characters and
  guarantees.
- Also from Bunker 2.3.0: save imports from official account dumps, restored
  event rewards and Variation boxes, and the 1.2 bug report fixes.

### Controllers

- **Native gamepad.** The D-pad moves a focus between the game's own controls,
  A and B press them, Y skips Recollection stories, and the left stick walks
  using the game's own movement.
- **Background input.** Windows and Linux can read a gamepad while the game
  is not focused, if you opt in from the controller settings. Phantom
  joystick input is ignored, and the active gamepad switches to the one you
  use.

### Desktop

- The Low preset keeps its frame pacing, and garbage collection pauses are
  shorter. Steam Deck sessions target 120 FPS.
- Windows and Linux builds stage the regional language packs and Archive
  translations.
- RecompLauncher keeps the Global and JP setup inputs apart and names a
  mismatched file before setup.

## 1.2.0 (2026-12-17)

### Building from source

- Local desktop releases and portable EXE builds use the native compiler
  by default for Global and JP. Pass `--browser` to opt in to browser
  compilation. The online builder works as before.

### Shared servers and portable mods

- Windows and Linux launchers can pair with a Bunker 2.2.0 multiplayer host. Use the address provided by the host, then sign in to your player account. Local play remains the default.
- Use **My player** for settings shared across installations and **This device** for overrides on one installation.
- Mod authors can add portable WebAssembly controls and overlays to field scenes. See the [field controls example](https://github.com/veritr1x/reincomp/blob/v1.2.0/docs/game-hooks.md).

### Bunker 2.2.0

- **Monthly Mama Medals.** Spend medals from July 2021 through December 2022
  in all 18 exchanges under **Everything open**. **Original calendar** opens
  each exchange while its medals are valid. Mama Points keep their own shop.
- **Fresh builds.** Overview shows the same **Everything open** banner, and a fresh build counts as
  having the preset applied by hand. On an existing installation, choose
  **Content → Everything open → Apply everything** once to refresh the shops.
- **Hard enemies.** In **Pod Programs → Mods → Challenges**, choose a multiplier
  and enable **Include Subjugation bosses** to use it in Subjugation. This
  setting starts off. Rewards still depend on your score.
- **Language.** You can now choose Simplified Chinese in Bunker.

### Controls and stability

- **Steam Deck.** Frame pacing now adapts to refresh rate changes while you play. See the [display guide](https://github.com/veritr1x/reincomp/blob/v1.2.0/docs/playing.md) for frame rate settings and diagnostics.
- **Keyboard and controller.** In **Pod Programs → Controller**, set different
  bindings for Field, Menus, Battle, Real-time and Camera. Test your changes
  before saving. Each platform keeps its own settings.
- **Windows and Linux.** Hide the controller ring or keep it visible. Import
  a PNG as your mouse cursor and choose its size and click point. Windows
  also accepts CUR files.
- **Linux.** Fixed a blank Bunker panel with `No provider of glViewport`
  after graphics library updates. Bunker now uses the system's OpenGL ES
  libraries and can recover in 2D without changing the game's renderer.
- **Windows.** Fixed a possible freeze when garbage collection interrupted
  a thread holding a file or memory allocation lock.

## 1.1.0 (2026-12-16)

### Bunker 2.1

- **Content and Calendar.** Open or close all matching banners beside the
  filters. Medal shops are on the Content screen. The calendar groups
  launch-week summons and events separately.
- **Optional summons for Global.** In **Content → Summons → Filters**, choose
  **JP only** to browse 26 additional summons with English notices. They
  stay off by default. Choosing the Lars or Rion summon also selects its
  linked Record event.
- **Windows controller navigation.** Use the D-pad to move through Bunker,
  A or Cross to select, and B or Circle to go back. Press left or right to
  adjust a slider or change a drop-down selection. [#28](https://github.com/veritr1x/reincomp/issues/28)
- **Navigation and performance.** Return from the Archive to the editor
  you came from. Pages reuse images, styles and fonts, and hidden views
  pause their background effects. The Windows launcher now applies the
  selected theme before showing the window.

### Playing and creating

- **Mods.** Manage built-in options and external ZIP packs from **Mods**.
  Set pack order and options there. The [picturebook editor](https://github.com/veritr1x/reincomp/blob/v1.1.0/docs/picturebooks.md)
  lets authors draw a walkable path and add interactions to a scene.
- **Real-time battles.** The optional [experimental mode](https://github.com/veritr1x/reincomp/blob/v1.1.0/docs/real-time-combat.md)
  adds attack chains, dodges timed to enemy hits, and follow-up attacks
  against staggered enemies. Basic attacks now recover faster, so you can
  move sooner after switching characters. This mode stays off by default.
- **Force Bonus.** Eligible quest clears now award mission credit when
  the party meets the required Force margin, including rental parties.
- **Linux graphics.** Choose AMD FSR 3.1 or NVIDIA DLSS on supported
  hardware. Select **Native AA** with DLSS for DLAA.
  See the [Linux guide](https://github.com/veritr1x/reincomp/blob/v1.1.0/docs/linux-web-builder.md)
  for GPU requirements.
- **Japanese edition.** On Linux, Japanese preferences are now separate
  from Global so switching editions keeps the correct language. Mama’s
  News uses a fallback Map illustration when the original slide is missing.

[Build the player](https://veritr1x.github.io/bunker/) with the APK and
master file from the same edition. Keep Global and Japanese installs in
separate folders to preserve their settings and saves.

## 1.0.5 (2026-12-15)

- **Japanese APK support on Windows and Linux.** Choose your original
  3.7.1 ARM64 APK in the [Bunker builder](https://veritr1x.github.io/bunker/).
  Pair the Japanese APK with `20240405123139.bin.e` or the Global APK
  with `20240404193219.bin.e`. The builder checks both files locally and
  tells you which file to change if the editions differ.
- **Separate installs.** Keep the two editions in separate folders.
  Each has its own saves and settings, and the updater checks the edition
  before installing. The [Japanese setup guide](https://github.com/veritr1x/reincomp/blob/v1.0.5/docs/japanese-desktop.md)
  covers the offline builder and RecompLauncher packages too.
- **Save imports.** Bunker 2.0.6 keeps the receiving device's calendar,
  speed and custom banner choices when importing a ZIP or `game.db`.
  If an earlier import already reset the calendar, select it again
  in **Pod Programs → Content**.

## 1.0.4 (2026-12-14)

- **Chapter missions.** Bunker 2.0.5 now awards chapter completion
  after the final quest on the required difficulty. It also fixes the
  Quest 4 mission in Chapter 12.
- **Main quest totals.** The opening scene no longer counts as a win.
  Clearing three quests, quitting the fourth and then beating it gives
  you four clears. A successful replay still counts.
- **Existing saves.** On Global and Japanese saves, Bunker corrects
  excess unclaimed progress that it can verify from your quest history.
  You keep any rewards you already claimed.

## 1.0.3 (2026-12-14)

- **Smoother 3D menus on Windows.** With NVIDIA DLSS (including
  DLAA) or AMD FSR 3.1 enabled, the game smooths 3D scenes in menus at
  full resolution before drawing text, icons and banners. Your gameplay
  quality setting stays the same.
- **Choose banners.** Open **Pod Programs → Content patcher → Custom
  banners**. Tap a picture for details and use the checkbox to change
  what opens. Filter the list, edit matching banners together, then
  review your changes before applying.
- **Summons and events.** Check featured rewards, draw costs, guarantees
  and exchanges. Record, Variation and Bonus cards show the whole cover
  and list quest counts, recommended Force, stamina and first-clear
  rewards where available. If you only see **Exchange** after updating,
  launch the game once and reopen Content.
- **Missing banners.** Bunker 2.0.4 lets you close the paid Abyssal
  Weapon and Abyssal Prisoner summons independently. The regular banner
  can stay open. Use **Closed** to find banners hidden by older edits.

[Open the builder](https://veritr1x.github.io/bunker/) · [Bunker 2.0.4](https://github.com/veritr1x/bunker/releases/tag/v2.0.4)

## 1.0.2 (2026-12-14)

- **Summons.** Fast mouse wheel scrolling now moves through the banners
  one step at a time on Windows and Linux. Reverse direction to cancel
  any remaining steps. This works in Premium, Chapter and Event.
- **Windows.** The game can pick up wheel input again when you return
  from Bunker, even if keyboard focus takes a moment to return.
- **Theme.** Choose Light or Dark in Pod Programs or Archive and the
  launcher remembers it when you go back or restart.
- **Bunker 2.0.3.** Long banner names wrap, the Content popup keeps its
  Close button in reach, and the controller guide and second screen
  are easier to read.

[Open the builder](https://veritr1x.github.io/bunker/) · [Bunker 2.0.3](https://github.com/veritr1x/bunker/releases/tag/v2.0.3)

## 1.0.1 (2026-12-14)

- **Linux launcher.** Fixed a blank Bunker window when WebKit could not
  create a GBM buffer. This also covers the in-game panel. You can still use
  the GPU for the game and 3D previews in the Archive.
- **Linux gameplay.** Fixed rapid flashes between light and dark frames on
  Mesa D3D12, including on WSL. Other graphics drivers keep their settings.
- **Bunker 2.0.2.** On Android, opening the overview no longer shows the
  classic launcher while the page loads. Cancelling a file picker or
  exporting a backup keeps you on the same page.

[Open the builder](https://veritr1x.github.io/bunker/) · [Bunker 2.0.2](https://github.com/veritr1x/bunker/releases/tag/v2.0.2)

## 1.0.0 (2026-12-14)

re[in]comp 1.0 ships with Bunker 2.0.1. The new overview is on by default,
including before you sign in. Open **Options → Use new design** to switch
to the original launcher. Bunker remembers your choice. You can switch back
from the **⋮** menu.

- **Overview and navigation.** Check your chapter, stamina, gems, gold, missions
  and collections in one place. Press **Esc** to close artwork and dialogs
  or go back one screen. Open **Options → Exit** to leave the game.
- **Pod Programs.** Choose all content, a custom selection or the calendar.
  Filter banners and preview rewards. Browse illustrated decks, compare two
  teams and inspect all three Subjugation phases. Filter costumes by series
  and check balances before editing items.
- **Archive.** Open matching entries from Pod Programs, browse collections,
  zoom artwork and preview models against 2D backgrounds or 3D scenes.
- **Linux playback.** Character pages now load voice samples without closing
  the overlay. The viewer can render 3D scenes. As with story playback,
  install FFmpeg for movies in the Archive.
- **Android touch controls.** Bunker 2.0.1 keeps the controller ring hidden
  when a battle is played using touch alone.
- **Real-time battles.** Try direct control in supported quests under
  **Pod Programs → Mods → Battle**. Turn-based play stays the default.
- **Rendering.** The upscaling slider runs from Ultra Performance to AA.
  Supersampling is a separate, demanding option. Idle and hot settings
  keep the current frame rate by default.
- **Known issue during WSL testing.** On our Mesa D3D12 setup, some menu
  images appeared solid red and the screen briefly flashed red. The Enhance
  icon also appeared red in the same test environment on 0.7.3.
- **Windows setup.** If WebView2 cannot open, use the native setup window
  to install resources, repair the web runtime or launch the game.

- **Windows and Proton.** Story Quests such as Moon 5 on Very Hard could get stuck at 33.33% after a failed scene conversion. The player now retries the conversion the next time you enter the quest. You can keep your existing cache. Issue 20.
- **Story.** Entering Chapter 1 through the main quest door in the Cage now continues past the opening movie to *Windblown Sand*. The fix is included in the bundled Windows and Linux servers.
- **Windows and Linux display.** Adjust 3D shadow resolution, cast strength, dark detail and scene color in **Bunker → Display**. **Enhance shadows** applies the High preset. Saturation defaults to 100%.
- **Experimental HDR.** Enable Scene HDR with the GPU renderer and restart. Save brightness changes during play and press F9 to compare with SDR. Windows, Proton and native Linux keep SDR when HDR output is unavailable.
- **Free camera.** After framing a shot, choose **TURN** (F7 or X) to turn with the character or **FIXED** (F8 or Y) to follow at a fixed angle. Press F6 or both sticks to detach in place. Camera buttons hide after three seconds and reappear on a click.
- **Startup.** On Windows and Linux, enable **Skip splash screens and startup videos** in **Pod Programs → Mods → Startup** to skip the opening screens and automatic login movies. The change takes effect on the next launch.
- **Mods.** Skip Mama’s daily news under **Startup**. Under **Interface**, hide the mission and gift counts or Mama’s roulette button. Rewards remain available to claim manually.
- **Performance.** Windows, Proton and native Linux spend less CPU time on repeated Unity callbacks and type lookups in 3D scenes, menus and battles. The player releases startup data and asset buffers sooner. Native Linux can load cached bundles without starting the converter. Windows and Proton prepare story movies in the background so the game can keep drawing frames while the decoder opens.

## 0.7.3 (2026-12-12)

Includes [Bunker 1.17.3](https://github.com/veritr1x/bunker/releases/tag/v1.17.3).

### Fixed

- **Linux.** The Bunker button now appears beside Notices in the field and menu headers. In fullscreen on X11, opening Bunker also releases the game's mouse grab so you can click the panel.
- **Chapter 7.** The final quest now leads into the next chapter. If your save was already stuck on a white screen, restart the game after the result screen to continue.
- **Pod Programs.** The default inventory now holds 2,000 weapons. Existing saves get the extra space automatically, and custom limits stay in place. Grant All Missing reports how many slots you need. Gift search now finds “slabs” and “costumes” and prevents sending a duplicate costume when the game would give nothing in return.
- **Imports.** On Windows, Bunker waits for other programs to release locked files. If the final move fails, running the same import again reuses the completed extraction on Windows and Linux.

## 0.7.2 (2026-12-12)

Includes Bunker 1.17.2.

### Fixed

- **Story characters: "The Moon V" leads on to the Black Scarecrow.** With Hina or Yuzuki replaced by a story character (9S in the report), the chapter stopped after the platform's ride: you could walk but not reach the fight. Bunker 1.17.2 serves the tower's sixteen scenes that caused it in a form any character can play. This was seen with 9S in "The Moon V" on Linux; the other scenes were not played. Issue 25.
- **Windows: AMD FSR on Radeon GPUs, a likely fix.** With FSR chosen, a Radeon RX 6600 crashed in AMD's OpenGL driver (`atio6axx.dll`) as the upscaler started, and the game then played without it. The game closed the handles of the textures and semaphores it shares between Vulkan and OpenGL right after handing them to OpenGL, which crashes AMD's driver; it now keeps them until the upscaler is closed. Another project fixed the same crash on the same driver (26.11.2) this way. Not yet confirmed on a Radeon here. If FSR stayed off after a crash, this update tries it again.

### Changed

- **Server ports is now Modify server, and easier to read.** Open it under ⋮ → Modify server. You choose **This computer** or **Another computer**; the host field shows only for another computer. **Check** tells you whether a Bunker server answers there before you save.
- **Windows:** when an upscaler crashes the game at its start, the logs pinpoint the call. `fsr31.log` says when AMD FSR is created, when the first Vulkan commands are submitted and which thread the setup runs on, and `runtime.log` lists the callers of the crash as DLL and offset. A Radeon RX 6600 on 0.7.1 crashed with FSR 3 in AMD's OpenGL driver (`atio6axx.dll`) after the last line of the setup, and the logs could not say whether FSR's creation had finished.

## 0.7.1 (2026-12-11)

Includes Bunker 1.17.1.

### Added

- **Free camera (Windows and Linux).** Fly the camera yourself in the story's 3D scenes and the 3D Viewer. Turn it on under Pod Programs > Mods > Camera. Then F6, the CAM button at the top left of the scene, or both sticks of a controller pressed together switch it on and off.
- **Controls while flying:** W A S D move, E and Q rise and sink, hold the right mouse button to look, Shift is fast, the wheel changes the speed. On a controller: left stick moves, right stick looks, the triggers sink and rise, A is fast.
- **Play on another computer's server.** Under Server ports, Server host takes the name or IP address of a computer that runs a Bunker server. The save, Pod Programs and the Archive then come from that computer, and this one needs no game files. Leave it empty to play on this computer. By neverether (pull request 26).
- **Serve other devices.** Start with `-server` on Windows or `./Play.sh --server` on Linux, and phones, tablets and other computers on your network can play this computer's save. There is no password and no encryption, so use it on your own network or a VPN.

### Changed

- **Windows:** when an upscaler crashes the game at its start, the logs say more. `fsr31.log` has a line after each step of its setup, and `runtime.log` names the DLL the crash was in. A Radeon RX 6500M crashed with FSR 3 before AMD's FidelityFX was reached, and the logs could not say where.

### Fixed

- **Windows:** the game no longer stops at its start with exit status 130 when another program's memory takes the address the game needs. The game's memory is now reserved before Unity loads.
- **Linux:** starting a cleared quest from the quest list no longer closes the game with "terminating with uncaught exception of type Il2CppExceptionWrapper".
- **Windows:** when the game stops at its start, the launcher's message names `game/runtime.log`, which holds the player's own output.

## 0.7.0 (2026-12-10)

Includes Bunker 1.16.4.

### Changed

- **The Windows build is two files.** The web builder and the offline builder now give `NierReincarnation.exe` (the launcher) and `NierReincarnation.pak` (your game data). Keep them in one folder and under the same name. Windows Defender flagged the single large EXE on some computers.
- **Existing installs keep working.** After this update, a one-file install becomes two files the first time it starts.

### Fixed

- **Windows:** the EXE's properties now say what it is: product re[in]comp, its version and description.

## 0.6.6 (2026-12-10)

Includes Bunker 1.16.4.

### New

- **Battle mods in story battles.** BATTLE MODS has a new Story Battles row, off by default. With it on, No death, One hit and Zero cooldown also work in quests and story battles (Bunker issue 26).
- **Offline builder** (issue 24). `reincomp-builder-<version>.zip` builds the Windows EXE or the Linux download from a folder on your computer, without the web builder's site and without a network. The README says how to use it.

### Fixed

- **Summons:** Pod Programs > Content with Choose opens the medal exchanges of the chosen summons only, instead of nearly all of them.
- **Controller:** Start no longer opens an empty menu during a 2D weapon story.
- **Linux:** a change in Pod Programs, such as the language, sends the game back to its title screen at once, as on Windows (issue 22).
- **Linux:** the title screen is no longer black after the game returns to it (issue 23).
- **Linux:** starting from Steam no longer leaves a crash report for `file` each time (issue 21).

## 0.6.5 (2026-12-08)

Includes Bunker 1.16.1.

### New

- **Italiano.** Pod Programs > Language offers Bunker's first built-in translation, for the game's text and Pod Programs.
- **Software renderer.** Pod Programs > Display has Renderer: GPU or Software. Software draws on the CPU, for a graphics driver that crashes the game or leaves it black. It is slow, and FSR and DLSS are unavailable with it. If the game crashes on the GPU before it draws, the next start uses Software and says so.
- **Linux:** the Bunker pane and the game's own pages are inside the game's window, as on Windows.

### Faster

- **Linux:** every frame is drawn above 30 FPS (issue 18, 25 FPS on a Steam Deck). At 60 or 144 the game used to show about 30 frames a second.
- **Linux:** the player uses less CPU.

### Fixed

- A starting game no longer shows a "Refresh" dialog reading "unknown" after a change in Pod Programs.
- **Windows:** the game starts from a folder with square brackets in its name, such as "NieR Re[in]carnation".
- **Windows:** Escape leaves an Anecdote's sheet and the game's other web pages again.
- **Linux:** the crash after a summon confirmation is fixed. Bunker's game-code fixes now apply on Linux as on Windows.
- **Linux:** the Windows player's story and menu fixes now apply on Linux too, such as the Special Gift Roulette's video and the Guerrilla timetable's Force Unlock button.
- **Linux:** a fatal error's message reaches the player log before the game closes.

### Known issues

- **Linux:** with Renderer: Software, the game can close when you leave the world map quickly after switching chapters.
- **Linux:** closing the game while it waits for a new player's name does not end it. The save is kept.

## 0.6.4 (2026-12-05)

Includes Bunker 1.15.3.

### New

- **Summons:** Pod Programs > Content decides every summon on the Summons screen (463, not just the 155 home banners) and gives each its own name.
- **Windows:** DLSS uses NVIDIA's transformer model at every quality, DLAA included. The Display page's Sharpening applies to DLSS as it does to FSR.

### Fixed

- **Windows:** AMD FSR and NVIDIA DLSS are sharper. The picture was soft, and smeared at Performance and Ultra Performance.
- **Linux:** menus and the Summons screen no longer slow to a slideshow after 4-star summons.
- Event login bonuses give the stamps of the days a faster Original calendar skips.
- Deck Builder's All maxed deck is written as it is shown.

### Known issues

- **Linux:** closing the game while it waits for a new player's name does not end it. The save is kept.

## 0.6.3 (2026-12-05)

- Windows and Linux include Bunker 1.15.1: a new player chooses the voice language (English or Japanese) before the name, on the game's own settings screen cut down to that choice. It applies at once, is asked once per device, and players who are not new never see it.
- Windows: AMD FSR on Radeon GPUs. With FSR 3, FSR 4 or DLSS chosen, the game crashed at start on a Radeon RX 6600 and an RX 7800 XT. The game's Vulkan device now turns on the features AMD's FidelityFX uses when the GPU has them (subgroup size control among them). Leaving them off is the likely cause; this is not yet confirmed on a Radeon. FSR 4 is offered to Radeon RX 7000 and 9000 series GPUs only, and older Radeons get FSR 3.1.
- Windows: NVIDIA DLSS only on NVIDIA GPUs. Pod Programs > Display offers it only when an NVIDIA GPU is installed, and with DLSS chosen on another GPU the game plays without an upscaler instead of switching to FSR.
- Windows: if an upscaler crashed the game while starting, the next start plays without it; choosing another upscaler, or updating, tries again. fsr31.log names the upscaler asked for, the GPU and each step, so a report shows where it stopped.
- Build: release/desktop.py build --native compiles the Windows EXE with native tools instead of the browser builder's WebAssembly ones, byte for byte the same EXE in about half the time. 0.6.3 was built this way. The browser build stays the default.
- Known issue on Linux: closing the game while it waits for a new player's name does not end it; the save is kept. Closing during play is not affected.

## 0.6.2 (2026-12-04)

- Windows and Linux include Bunker 1.15.0. Pod Programs' Content section chooses summons, Record events, Variation events and Bonus quests by family or one by one, with each banner's lineup, quests and rewards behind its i, and a saved player can be deleted from its page after a backup.
- Every Pod Programs link into the Archive opens it on desktop: the Content section's costume and weapon portraits as well as the timeline's summons and events. The build stops if a link is left unrewritten.

## 0.6.1 (2026-12-03)

- Windows and Linux include Bunker 1.14.1: a Lost Archive the game offers in the Cage can be claimed again, Pod Programs' Grant all missing and Upgrade all weapons leave Dark Memory weapons out unless their new box is ticked, and granted rows are marked in the theme's colours.
- The game starts at the saved BGM, sound effect and voice volumes. They were applied before Unity's audio mixer accepted changes, so every start played at the standard levels while Settings showed the saved ones.
- Windows: field characters no longer run fast for about a second after a load, a dialogue, alt-tab or the idle frame rate. The physics step now follows faster frames at once.
- Windows: the launcher opens no terminal window beside the game. Started from a terminal, it writes there and no longer waits for Enter after a failure.
- Pod Programs on Windows and Linux no longer adds an untranslated Archive link to its menu; the launcher and the in-game Bunker open the Archive, and the Content tab's timeline still links to it.
- The release is built by `release/desktop.py` from this repository instead of hand-copied scripts, and every kit's launcher is checked to be a windowed program.

## 0.6.0 (2026-12-03)

- Windows and Linux include Bunker 1.14.0. A controller now plays the game directly on both: LB and RB choose a character or a menu tab, X, Y, RT and LT use skills, the D-pad switches Auto and double speed, R3 aims, and Menu opens the battle menu, the game's menu or the field's menu. Once the cursor ring has faded, A presses a dialog's OK, answers Yes where the field asks or uses the mark in front of you, and B and Escape close an item's pop-up. Keyboard keys cover the same actions (Q, E, 1 to 4, T, M, F, G, Enter). Pod Programs gains a Controller page with a guide and the settings. Linux now reads Xbox and PlayStation controllers itself; it has no DualSense touchpad support.
- Windows offers AMD FSR 4 and NVIDIA DLSS beside FSR 3.1 on Bunker's Display page. FSR comes from AMD's FSR SDK 2.4.0 Vulkan runtime: FSR 4.1.2 on Radeon RX 6000 cards and newer, FSR 3.1.6 elsewhere. DLSS 310.9.16 runs on GeForce RTX cards through a small MSVC-built bridge to NVIDIA's NGX library. A choice the GPU cannot run falls back to FSR 3.1, and `fsr31.log` names the upscaler in use. DLSS and the FSR 3.1 fallback were tested on an RTX 4090; FSR 4 itself has not been run on a Radeon card yet.

## 0.5.5 (2026-12-01)

- Windows and Linux now include Bunker 1.13.0. Pod Programs adds the Mission Editor, story character and costume selection, and desktop portraits for Deck Builder and the character chooser.
- Clearing main-story quests now advances the Anecdote panel and other missions that count story clears.

## 0.5.4 (2026-12-01)

- Linux field movement now runs at the same speed at 30 and 120 fps, including on the Cage stairs.
- The Windows player can replace its running executable during a self-update. If another copy still holds the file open, closing it lets you retry the update.
- Summon banners settle into place at higher frame rates so the Summon buttons respond after a swipe. The field path controller also skips an unused diagnostic string.

## 0.5.3 (2026-12-01)

- Windows starts the game while it indexes the imported library. On a mechanical drive, the first-launch cache check dropped from 32 minutes to a median of 53 milliseconds. Existing private files keep their contents, and matching new downloads share storage with the import.
- Windows reuses recent Octo file lookups, preloads frequently used login assets during the splash screen on hard drives, and builds the story scene index once during loading.
- Windows and Linux include Bunker 1.12.31. Photo spots now appear in the Photo App after a visit. This update also includes the campaign quest-skip and Arena opponent force fixes from Bunker 1.12.30.

## 0.5.2 (2026-11-30)

- On Windows, **When idle** now paces complete frames at up to 30 fps. Input restores the selected frame rate immediately, and story battles keep that rate throughout the fight.
- Fixed a Windows crash that could close the game during a scene change, including on the way to Mama’s Room after quest 21. The player now passes Unity exceptions back to the game so its own handlers can run.
- The native Linux player includes the updated shared runtime and the 0.5.2 launcher.

## 0.5.1 (2026-11-30)

- Built on Bunker 1.12.29, which now carries the server and Pod Programs changes that 0.5.0 applied on top of Bunker: the game-rule fixes, the Pod Programs fixes and the Archive, save and menu speed work. Windows and Linux behave as in 0.5.0; the Linux server gains the changes that only the Windows server had.
- Hard enemies: an installation that had the multiplier on before 0.5.0 is also rebuilt by Pod Programs itself if the launcher's own update did not run.
- The Windows player, its game code and the Linux game library are those of 0.5.0.

## 0.5.0 (2026-11-29)

- Hard enemies keeps the original enemy stats in main-story fights where the game supplies your party, including Dimos's battle in Arc 1, Chapter 3-1. Existing installations with the multiplier enabled update on launch.
- Event achievements now check the selected difficulty. City of Discontent and A Distant Peak also check the event and, where required, the quest number. Existing saves recheck unpaid progress while keeping rewards already collected.
- Export Logs now includes the previous run, so restarting after a crash retains the failed session's logs.
- Event login cards on Windows and Linux save each stamp with its gift. Signing in again on the same game day no longer pays the same event reward again, including after a calendar rewind.
- The Windows updater retries when the previous player executable is briefly locked and reports persistent access failures with recovery instructions.
- On Windows, the player handles picturebook and battle animations that finish after their actors unload. This addresses crashes during story transitions and when leaving a battle. The local server also keeps the post-battle field checkpoint and reports a save failure if a quest clear cannot be written.
- The Windows Archive opens Records, Schedule and model lists with fewer repeated file and database reads. Weapon stories, artwork and viewer links still follow the installed resources. Pod Programs also refreshes costume, weapon and memoir ownership after edits.
- The game refreshes the Friends list after an offline recommendation is accepted. The enhancement preview uses the projected level when displaying EXP, and the 3D Viewer includes the missing photo-overlay branches.
- The Windows and Linux bundle converters prepare common Unity field names ahead of time. The Linux launcher skips unnecessary display queries and can start the player when the X display probe stops responding.

## 0.4.0 (2026-11-29)

- Native Linux now has the **Bunker** in the game. Press Ctrl+B, Xbox View or PlayStation Options to open it over the game, as on Windows: Pod Programs, the Archive, and Options with **Stop Lunar Tear**, **Export logs**, themes, server ports and save import and export. Press it again or select **Back to the game** to return. A controller moves a cursor in the Bunker while it is open.
- The game's own pages, such as **Notices**, now open on native Linux.
- The Linux runtime carries its own window and web engine, so the launcher window needs no GTK, WebKit or Python packages from the system. It needs glibc 2.38 or newer (Ubuntu 24.04, Debian 13, Fedora 40); on older systems the game still starts from a terminal, without the Bunker window. The runtime download grows from 260 MB to 360 MB.
- Bunker **Display** on native Linux sets the window mode, resolution, frame rate and texture detail, even while the game runs. With no saved settings the game now starts in a 1600 × 900 window at 144 fps, as on Windows. Idle frame rate and the shadow, reflection and bloom switches are not available on Linux yet.
- **Update and restart** updates a native Linux install in place when it was built with Bunker 1.12.28 or later: the new runtime is checked against the release before anything changes, and the save, resources and settings stay. Earlier Linux installs update by building again in the web builder.
- The Content Patcher works on native Linux installs built with Bunker 1.12.28 or later, which keep the original master data.
- Windows and Linux now run the same launcher. The Windows and Linux players carry Bunker 1.12.28, and the web builder builds Bunker 1.12.28 for every platform.
- The native Linux game library was rebuilt for this release and tested under emulation with software graphics through the title screen, menus, Notices and the Bunker. If a Linux build misbehaves in play, report it with **Export logs**.

## 0.3.15 (2026-11-26)

- The Windows and Linux players now carry Bunker 1.12.27, which brings **Daily Quests** back to Subquests in the first weeks of an Original calendar loop. The web builder builds Bunker 1.12.27 for every platform.

## 0.3.14 (2026-11-26)

- Fixed **Stop Lunar Tear**, updates and Pod Programs changes leaving a frozen game window. The game sometimes does not finish closing; the launcher now ends it after 10 seconds and carries on.
- When Windows closes a game that stopped responding, the launcher now says so and points to **Export logs** instead of an empty game.log.
- Fixed "The Windows player is missing its packaged Global master data" when returning to the launcher before the game resources were imported.
- The Windows and Linux players now carry Bunker 1.12.26. The web builder builds Bunker 1.12.26 for every platform.

## 0.3.13 (2026-11-26)

- The Windows and Linux players now carry Bunker 1.12.24. The web builder builds Bunker 1.12.24 for every platform.

## 0.3.12 (2026-11-26)

- Fixed the first launch of EXEs built with the web builder since 0.3.10. The installation stopped while preparing the APK assets and nothing was installed. If you updated to 0.3.10 or 0.3.11, build a new EXE and run it in the same folder. Saves in `.bunker-player/data` are kept.
- When the Windows player cannot start, it now shows the reason in a window. It also clears folders left by an interrupted installation.
- When the Windows player starts the game directly and needs to check its game files for cache sharing, a small window shows the progress.

## 0.3.11 (2026-11-26)

- Windows opens Subquests faster by narrowing each quest's schedule lookup and deferring artwork for offscreen rows. On a 131-tab save, the longest frame on first opening fell from 5.27 to 1.65 seconds. All 131 events kept their original positions.

## 0.3.10 (2026-11-25)

- Fixed a Windows slowdown that persisted after visiting Subquests. All historical events remain selectable, and offscreen rows pause their artwork and badge updates. In a 131-tab save, repeated visits settled near 9 ms per frame. Opening the full catalog can still take about four seconds.
- Fixed a Windows quest-confirmation crash when a skill icon finished loading after the dialog closed. Also fixed a late roulette button update after leaving the field.
- Windows saves checkpoint preferences when the player exits. The launcher shows progress while checking shared game files and remembers completed checks across launches.

## 0.3.9 (2026-11-25)

- Windows reuses verified game resources from the imported library through hardlinks on the same volume. This covers fresh installs and existing Octo caches. Other volumes continue to use the local Bunker server.
- Rebuilt the Windows runtime with the filesystem code in the compiler kit and restored byte-for-byte builds of the Windows host objects.

## 0.3.8 (2026-11-25)

- Native Linux now opens the shared Bunker launcher for resource setup and plays story movies in the game.
- Windows and native Linux now remember custom server ports. The default Linux asset port is 8080 again.
- The desktop movement stick now starts in the lower-left corner. On Windows, picturebook timelines can finish when their director unloads.

## 0.3.7 (2026-11-24)

- Fixed the “Failed to connect” dialog when leaving an Anecdote mission panel on Windows. The back arrow now opens Notices. Closing Notices returns you to Special Missions.

## 0.3.6 (2026-11-24)

- Fixed a Windows crash when closing Mama's menu after the first Loadout tutorial. Closing the menu now returns to the field after saving the deck.

## 0.3.5 (2026-11-23)

- Build a native x86-64 Linux player in Bunker’s web builder. Choose **Linux** and select the original Global 3.7.1 ARM64 APK and `20240404193219.bin.e`. Both inputs stay on your device.
- Extract the downloaded TAR and run `./Play.sh`. The first launch verifies the versioned Linux runtime, prepares the game data and starts the bundled Bunker 1.12.23 server. Supply a resource dump or point the launcher at an existing imported library with `--assets`.
- Native Linux testing covered 2D and 3D movement and story battles. The Windows portable launcher and its update feed also report 0.3.5.

## 0.3.1 (2026-11-23)

- In the portable Windows player, open **Ctrl+B → Update and restart** and confirm once. The launcher closes the game, waits for Lunar Tear to finish saving, then verifies and installs the update. The same action works when only Lunar Tear is running.
- Cancelling leaves the session open. If the game cannot close, the launcher shows the error and lets you retry. Automatic updates wait until the launcher is idle.
- The updater builds in the launcher's existing WebView2 window. A separate Microsoft Edge browser installation is no longer required.
- To install this release from 0.3.0, use **Update and restart** with Lunar Tear stopped. Updates started during play are supported from 0.3.1 onward.

## 0.3.0 (2026-11-23)

- Hold Left Shift to walk or press Tab to toggle walking. Arrow keys also move the character. L3 toggles walking on a controller. R or Xbox X / PlayStation Square activates field auto-run when available. Mouse Back works alongside Esc.
- FSR uses native resolution for the Summons banner and other menu UI. The Windows renderer reduces OpenGL-to-Vulkan copying and handles startup and window resizing.
- Bunker’s **Support → Export logs** saves a diagnostic ZIP during play or setup. The Windows frame log records RAM, managed heap and per-adapter GPU memory alongside frame timings every five seconds, including when FSR is off.
- Windows builds include Bunker 1.12.23. Experimental native Linux player development is available in the source tree.

## 0.2.8 (2026-11-23)

- Verified keyboard movement in a 3D field after deployment and relaunch, and in a 2D storybook under GE-Proton. The repository includes the movement checker and steps to repeat both tests.
- Windows builds now include Bunker 1.12.22.

## 0.2.7 (2026-11-23)

- Fixed mouse pointer visibility and Ctrl+B input in borderless fullscreen. The game keeps the desktop resolution and restores its previous window size when you switch back to windowed mode.
- Added **Exclusive fullscreen** to **Display → Window mode**. It uses the selected display resolution and restores the desktop mode when you switch away or open Bunker.
- Display dropdowns follow the Bunker theme. In dark mode, unselected options use cream text on a dark background.

## 0.2.6 (2026-11-23)

- **Check for updates** now checks reincomp releases. **About** shows the Windows player version and the bundled Bunker version separately. The updater verifies the rebuilt player against the checksum in the tagged reincomp release.
- The right stick and DualSense touchpad move a visible cursor that fades when idle. Press the touchpad, Cross or Xbox A to tap at the cursor. Moving the mouse returns control to the system pointer.
- Bunker's Windows display settings include borderless fullscreen and restore the previous window size when returning to windowed mode.
- Windows builds include Bunker 1.12.21.

## 0.2.5 (2026-11-23)

- Fixed a loading stall at 40% when Windows temporarily locks Bunker's catalog. The asset converter now keeps running if Pod Programs fails to start. A Windows test with an empty converter cache reached 100% and resumed the saved story scene.
- Reduced the time to convert the first 800 prologue bundles from 2.57 to 2.03 seconds by preserving the original data in text-only bundles.
- Fixed a Proton startup failure when Unity took an address range needed by the game runtime. The portable EXE can stay selected as the Steam shortcut after deployment.
- Restored sound in cutscenes that have an audio track. Movie playback respects the launcher's mute setting.
- Kept picturebook story text inside the illustrated area on ultrawide screens.

To build the fixed Windows player with your own game files, follow the [portable build instructions](https://github.com/veritr1x/reincomp/blob/v0.2.5/BUILDING.md#build-the-portable-exe). The release downloads are the standalone launcher and the Windows recompiler toolchain.

## 0.2.4 (2026-11-23)

- Chapter 1 weapon memories now play their opening movie and continue into dialogue and movement. The story also advances when a video decoder is unavailable.
- The Windows launcher shows native setup controls when WebView2 is unavailable. First-run asset preparation works on older Wine versions.
- During play, **Ctrl+B → Options → Stop Lunar Tear** closes the game and server, then returns to the launcher. You can import a Bunker backup ZIP or an emulator's `game.db` and deploy again.
- Windows builds use Bunker 1.12.19.

## 0.2.3 (2026-11-22)

- Deck Builder now displays character portraits and equipment images in the Windows player.
- The Archive has a visible Close button in narrow and wide windows. Use it to return to the launcher.
- Windows builds now use Bunker 1.12.18.

## 0.2.2 (2026-11-22)

- The Windows game opens at its saved window size and fits the game view on the first frame. Deploy also handles installation folders with spaces.
- WASD moves the character in 2D and 3D scenes. The right stick moves the cursor, and Xbox A or PlayStation Cross taps at its position. Space, Xbox Y, or PlayStation Triangle activates Skip when the scene offers it.
- Ctrl+B, Xbox View (Select/Back), and PlayStation Options open the Bunker launcher. Press again to return to the game. Pod Programs keeps its Close button visible across desktop window sizes.
- Automatic Windows updates now finish when Edge hands the build to a child process. The updater also closes its private browser processes after the build.

## 0.2.1 (2026-11-21)

- The portable Windows player can update and restart from Bunker’s launcher.
  Enable automatic installation in Options, or use **Check for updates**.
  The updater reuses the installed APK and master data, verifies the rebuilt
  EXE, and keeps the existing saves, resources and settings.
- Fixed taps and clicks after resizing the game window. The embedded Unity
  player now recognizes its parent window’s focus and keeps each tap in the
  resized window’s coordinate system.
- Added space above **Close** in the game files dialog.

## 0.2.0 (2026-11-21)

- Fixed a Windows summon freeze between the second and third rewards of a ten-pull.

- Build the portable Windows player from the original Global APK and April
  2024 master data with `python build/portable.py`. The build regenerates the
  adapter tables from the APK and Unity 2019.4.29f1 player and symbols.
- Bunker's Windows launcher offers the four Android resource choices. Copy
  the extracted folder, use it in place, pick a 7z or ZIP, or paste an archive
  link. The launcher verifies the complete Android revision before Deploy.
- The Windows implementation includes Bunker's in-game pages, display
  settings, FSR 3.1, touch gestures, keyboard movement and controller input.

## 0.1.1 (2026-11-18)

Ctrl+B in the game opens the Bunker (Pod Programs) in a pane over the game.
The build downloads what serves its pages along with the rest, so a folder
built from your APK has it without further steps. It needs the Microsoft Edge
WebView2 Runtime, which Windows 11 has. Little of the Bunker has been tested
on a PC yet.

## 2026-11-18 (after 0.1.0)

### The Bunker in the game
- New: Ctrl+B in the game window opens the Bunker's pages (Pod Programs) in
  a pane over the game, and closes it again; the pages' own Close closes it
  too. The game keeps running underneath. The pane is WebView2
  (`host/bunker_view.cpp`), loaded through `WebView2Loader.dll`; without the
  WebView2 Runtime, Ctrl+B does nothing and the game log says why.
- New: with a `pods/` folder beside it, the launcher starts the server with
  its control endpoint and Bunker's Pod Programs beside it, and tells the
  game where the pages are (`data/bunker-view.json`). The game does not wait
  for them.
- New: `build/make_pods.py` makes that folder: Python 3.12, the packages
  Pod Programs needs, Bunker's pages at the pinned release, and
  `WebView2Loader.dll`, with their license texts. `make_release.py` takes
  it with `--pods`.
- Checked in the game at the title screen: the pane opens and closes with
  Ctrl+B from the game and from inside the pane, the Pod Programs home page
  shows, and a backup made through the pages was written. Not checked:
  clicking through the pages in the pane, the pages' Close, and a save edit
  while playing.

- The build downloads that folder too, as the pods zip of the 0.1.1 release
  pinned in `release.lock.json`; `--pods` takes your own instead. The zip was
  checked against the released 1.12.13 server: its pages are served, and Deck
  Builder refuses, with a message, a save nobody has played.
- The pinned server is Bunker 1.12.13, whose Deck Builder no longer restarts
  the server over and over on a save nobody has played yet.

## 0.1.0 (2026-11-18)

The first release. It holds the launcher, `reincomp.exe`, and the recompiler's
toolchain for Windows (the lifter, its semantics and the instrumenter), and
nothing made from the game: the game executable is built on your PC from your
own APK with `python build/from_apk.py`. See README.md for what you need and
BUILDING.md for the steps. Windows x86-64 only; the game plays with sound at
about 35 to 45 fps, and can freeze during a loading pause.

## 2026-11-18

### Build from your own APK
- The build needs only the APK and clang: `python build/from_apk.py --apk
  <APK> --clang <clang.exe> --out <folder>`. It downloads the toolchain, the
  launcher and the files that ship beside the game from this project's
  release, and the server from Bunker's, each checked against a pinned hash
  (`release.lock.json`, `bunker.lock.json`). `--no-download` turns that off.
- New on the 0.1.0 release: the deps zip, with ANGLE, the Firebase and gRPC
  DLLs and the license texts of everything in them (gRPC and what it links,
  the MinGW-w64 and GCC runtimes, Firebase's third-party notices).
- New: `third_party/angle/` holds the three patches ANGLE is built with, the
  pins of its sources and the build's configuration.
- New: `python build/from_apk.py` goes from the game APK to a folder to play
  from, in one command. It recompiles the game's two libraries on your PC,
  builds the executable and assembles the folder.
- New: the pack of recompiled code is regenerated, not obtained. `game/` holds
  what describes the game without holding any of its code: where each
  recompiled function starts (about 608,000 addresses), three headers and the
  code patches. `recompiler/lift_all.py` lifts a whole library from them.
- New: the recompiler runs natively on Windows. No Linux or WSL is needed.
  `recompiler/windows/build_toolchain.py` builds the lifter (AArch64 only),
  its semantics and the instrumenter with LLVM 18 and MSVC.
- A pack is now only objects. The trace table is written from the address
  lists at build time, and the Remill, zlib and ANGLE headers are in
  `third_party/`.
- `build.py --compile-only` compiles the host layer with no pack.
- The toolchain builds with a Visual Studio newer than LLVM 18 (2022's current
  compiler tools), which otherwise refuse clang 18 in their headers.
- The pinned Remill revision is the one the working build was lifted with
  (3fd14f3, plus the indexed-fmul patch).

### Game
- In-app purchases: the four code patches the phone build applies to the
  purchase flow are applied before the code is recompiled
  (`game/patches.json`). Not tried in the shop yet.

### Launcher
- New: the first start imports the resource dump and the master data when
  they are next to `reincomp.exe`, with progress. It uses Bunker's own import
  (`bunker-server import`).
- New: `-export-save` and `-import-save` back up and restore the save, in
  Bunker's backup format: a save moves between a phone and the PC either way.
- The pinned server is Bunker 1.12.12, so a released server now works without
  `--unpinned-server`. 1.12.11 was the first with the import and save
  commands, but refused a save made by another version; 1.12.12 snapshots the
  save and updates it.

### CI
- New: every push compiles the host layer, builds the launcher and parses the
  Python tools. A tagged release builds the Windows toolchain and the launcher
  and attaches them.

### Sound
- New: the game has sound. Unity's audio (FMOD) plays through a native version
  of its Android audio device class, to the Windows sound device, at 44.1 kHz
  stereo. With no playback device the game runs on silently.
- The launcher plays sound by default; `-nosound` turns it off, as before.
- The JNI layer supports direct byte buffers, and threads the host starts can
  attach to the Java VM.
- An OpenSL ES provider (engine, output mix, buffer-queue players) is included
  for builds of the game that choose that output; this game does not use it.
- Added the libc and Android pieces the audio code asks for: `setpriority`,
  `strerror_r`, `__system_property_get` and Unity's phone-call listener.

### Recompiler
- New: `recompiler/tools/find_code_pointers.py` lists code reached only through
  pointers or indirect branches, and `find_resume_points.py` lists where
  execution resumes after an instruction the runtime emulates. Both write seeds
  for `lift_new_traces.py`.

### Build
- New: `build/add_traces.py` adds newly lifted functions to a pack, and
  `build/remove_traces.py` takes them out again.
- `build.py` rebuilds a file when its compiler command changes, not only when
  an included file does. Before, switching packs could leave stale objects.

## 2026-11-17

### Repository
- First commit of re[in]comp as its own repository: the recompiler, the
  runtime, the Windows host layer, the build and the launcher.

- The license names this project's own copyright holder. The first commit carried
  Lunar Tear's line by mistake; no Lunar Tear code is in this repository.

### Build
- New: `python build/build.py --pack <pack> --out <folder>` builds the game
  executable in one command. It compiles the host layer, links it with a pack
  of recompiled game objects and post-processes the result. Later builds
  recompile only the files that changed.
- New: `build/make_pack.py` collects a pack from an existing build, and
  `build/make_release.py` assembles the folder players unzip.

### Launcher
- New: `reincomp.exe` prepares the player's game APK on first start, starts
  the Lunar Tear server, starts the game, and stops the server when the game
  closes.
- The prepared APK is the same bytes on every machine, and the game accepts it.

### Game
- The game runs against a local Lunar Tear server, at up to 4K, with keyboard
  input.
- Known: about 40 fps in gameplay, long loading screens, a fixed 1280×720
  window.
