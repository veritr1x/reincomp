# Windows Unity script lookup

The Windows x64 player caches an instance ID and its list position per class and thread. On a hit, it checks the current slot, resolves the ID again and verifies the class. A changed ID, a missing script or a hash collision falls back to Unity's search. A player with an unfamiliar build or code signature keeps Unity's original search.

## Global 3.7.1 benchmark

Same isolated save, Chapter 1 Quest 1, automatic battle, RTX 4090, 1280 × 720, VSync off, 1,000 FPS limit. One Windows player executable served both variants. Its SHA-256 was `d796bade9c07eb57cd189ebc701b9ca22f81c28033eafcf1d2995a33912b7062`. Both used the same packaged game and guest runtime. This isolates the lookup change from the new real-time combat features.

| Work measured | Cache off | Cache on | Reduction |
| --- | ---: | ---: | ---: |
| Launch through quest results | 630.35 ms | 118.78 ms | 81.2% |
| Entering the quest | 181.70 ms | 37.90 ms | 79.1% |
| During the wave | 85.75 ms | 6.62 ms | 92.3% |
| Busiest frame for lookups during quest loading | 41.43 ms | 6.68 ms | 83.9% |

The cache served 5,616 of 6,326 searches (88.8%) across the three enabled runs and 328 of 344 (95.3%) during combat. All six quest transitions made 678 searches and found 677 scripts. All six runs completed the quest. The loading and wave intervals are subsets of the run.

The table uses median accumulated elapsed time **inside the lookup** across three runs per setting. Profiling used the same high-resolution timer on both paths and wrote each row after stopping the timer. The busiest frame groups calls by their start time between consecutive frame input timestamps. It measures time in lookups within that frame, excluding other work. The run ends at the results button, before shutdown.

**Interpretation.** The clearest benefit is less work in bursts when Unity creates many objects. The saving during combat was about 79 ms spread across roughly 40 seconds. This is too small to explain the large difference in observed frame rates. Median battle FPS was 97.8 off and 162.1 on, but an earlier six-run batch during other disk activity went the opposite way (202.1 off and 129.5 on). That earlier batch also showed reduced lookup time (448.0 to 124.8 ms). Whole quest loading times varied from 9.76 to 16.06 seconds with the cache and 11.22 to 13.91 without. Background activity and battle lengths varied. These results support keeping the cache enabled for lookup bursts. They do not establish an FPS boost or a predictable reduction in wall-clock loading time.

| Run in order | Cache | Lookups | Hits | Total lookup ms | Loading lookup ms | Wave lookup ms | Average battle FPS |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| B1 | On | 2,098 | 1,829 | 118.775 | 39.865 | 6.736 | 120.3 |
| A1 | Off | 2,098 | 0 | 608.357 | 181.698 | 75.094 | 97.8 |
| A2 | Off | 2,111 | 0 | 630.348 | 164.461 | 87.876 | 123.5 |
| B2 | On | 2,120 | 1,900 | 108.492 | 37.897 | 6.622 | 177.3 |
| A3 | Off | 2,107 | 0 | 697.873 | 221.979 | 85.745 | 93.2 |
| B3 | On | 2,108 | 1,887 | 153.243 | 34.275 | 5.526 | 162.1 |

## Repeating the measurement

1. Use a separate Windows QA profile. Set `REINCOMP_PROFILE_SCRIPTS=1` and `REINCOMP_PROFILE_FRAME_CPU=1`. Set `REINCOMP_DISABLE_SCRIPT_CACHE=1` for A and unset it for B. The normal player needs none of these variables.
2. Restore the same starting save and preferences before each run. After warming the game, play through the same quest in order B, A, A, B, A, B. Save each run's `script-lookup.tsv` and `frame-cpu.tsv` from the player working directory in its own folder.
3. For phase comparisons include a `run.json` with `launch`, `start_quest`, `start_wave`, `finish_wave` and `result_done` in milliseconds on the Windows performance counter clock. The summary tool rejects a trace ending before the last marker. Without markers it summarizes the complete recorded lines.
4. Run `python player/native/script_lookup_stats.py B1 A1 A2 B2 A3 B3` from the repository root, substituting the paths to those folders. For average FPS, use the count of contiguous frame intervals divided by elapsed time from 3 to 23 seconds after wave start. Verify that this window stays in the same battle scene.
