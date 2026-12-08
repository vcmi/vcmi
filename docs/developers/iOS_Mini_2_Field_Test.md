# VCMI 1.8 on iPad mini 2

VCMI 1.8 on a 1 GiB iPad mini 2 initially hit the iOS process memory limit while loading a large Horn of the Abyss campaign. With build `20261204.6` the player could switch heroes, collect resources, enter towns and fight battles over several turns. A later manual save overlapped a shutdown crash. The build remains experimental.

## Tested revision and configuration

| Component | Tested value |
| --- | --- |
| Upstream | VCMI develop at `256c0b37fe93c4b203dd4bf61488e9993d3260bd`, 18 November 2026, merge of #7989 |
| Client | Engine 1.8.0, bundle version 1.8, **VCMI 1.8 Control 20261204.6**, built 4 December 2026. The name identifies the installation slot. This slot contains the modified client. |
| Source | 44 commits above that base, ending at `1604311db3e0645e94527de23b9febd22584117b`. The [device snapshot](https://github.com/Alexal88/vcmi/commit/495aa4d0441e46371ac5282d757ebfc556022cc5) preserves that source tree and adds the field report. |
| Target | iPad mini 2 (iPad4,5), A7, 1 GiB RAM, iOS 12.5.8 (16H88), arm64 Release, deployment target 12.0, Ninja |
| Media | SDL 3.4.16, SDL_image 3.4.4, SDL_mixer 3.2.0, patched SDL_ttf 3.2.2. SDL3 GPU rendering through OpenGL ES 2. Logged drawing surface 2132 × 1600. |
| Game | Local client and server, Nullkiller2, Horn of the Abyss, *Forged in Fire* campaign. The earlier load failure was reproduced on the Frederick / Open Passage save. The December sessions cover different campaign positions. |
| Profile | Scalable fonts, xBRZ 2×, asynchronous upscaling off, scale setting 192, enemy move time 100, battle speed factor 2, save before visits enabled. The preset lists HD Remastered, Ensrick portraits, Heroes III Orchestra, HQ Music, VCMI Extras and Russian translation alongside HotA and the core data. Individual submods can be disabled. |

The iOS application UUID was `64CAEE02-379C-3935-968D-53D60E3E3939`. The 8 December crash report matches that UUID and build. The unsigned package SHA-256 was `8020f727f2c157c9781018d196ade06738b576fb6f609fe60de60d3b06b6e172`. Signing or repackaging changes the package hash.

Two inputs matter when reproducing this build.

- Apply the [SDL_ttf memory stream patch](../../cmake_modules/patches/sdl_ttf/README.md) to SDL_ttf `a1ce3670aec736ecbf0936c43f2f0cc53aa61e5b`. Link the rebuilt static library into the iOS app. The normal VCMI dependency recipe leaves SDL_ttf unchanged. The tested archive used HarfBuzz off and PlutoSVG on, SHA-256 `88cc98a0fcaae387a787b88175563735a62afbb5b30b47e2b0ba491ca6226e57`.
- On iOS 12, derive the [local memory calibration](Process_Memory_Admission.md) from a matching per-process Jetsam report. This device reported 734,044,160 bytes. The one-eighth reserve was 91,755,520 bytes. The estimate applies to this device and OS build. Keep the calibration out of sync folders and the source tree. With no valid calibration, the calibrated motion and save profiles stay off. Newer systems can report live headroom separately.

## Integration with the 7 December development revision

The integration branch applies the changes to `964577d2965ee50ed26e06db5bb209c670377d3d`. Upstream changed 828 files after the device baseline. The device measurements below come from the November baseline with the patch. A new playthrough is needed to measure the integrated build.

- Autocombat starts on the network thread. The posted action checks that the original game is still active, and shutdown waits for an action already in progress. Cancelling the action leaves the network loop running.
- When a campaign ends a scenario, the existing connection remains available for the next lobby. Mod reloads reset the SDL3 cache, including pending assets, image identities and retained frame accounting.
- The client records audio and graphics initialization in the library setup path. The graphics changes preserve the image source names, palette versions and renderer generation used by this revision.
- The battle AI uses per-battle state. Callers without a battle identifier can still query army strength without emitting a battle identifier in the trace.

### Integration checks on 9 December

The arm64 iOS client linked with a deployment target of 12.0. The Mac client and server built with SDL3. On macOS, 121 focused engine tests in 17 suites passed, along with nine SDL3 checks and the standalone memory budget test under AddressSanitizer and UndefinedBehaviorSanitizer. The full engine test target failed to compile because `test/launcher/DataMigrationTest.cpp` passes a Boost path to `std::ifstream` at line 102. The focused run excluded that translation unit locally.

A software-rendered Mac client loaded a copy of a campaign save, faded a map object out and back in, opened the town and building screens, then returned to the map. The sequence completed with normal headroom and with 40 MiB of simulated headroom before opening the building screen. In the second run, the trace showed the map renderer suspending, retaining its last frame and requesting a full redraw on return. Both runs preserved the save's SHA-256 digest. These runs used a temporary driver to trigger the actions and exercise the iOS preflight on macOS.

## Field test chronology

The first test used VCMI 1.8 build `20261118.1` on the iPad. It contained the 18 November revision above plus the Ninja packaging change (`6d1306aba`). The player repeated the same save load until the map opened. Later tests followed the campaign through different positions, armies and towns. The dates below identify the builds. Some sessions took place the following day or later.

After a failure we matched the client log to the session time and, where available, the executable UUID in the iOS report. A Jetsam report with reason `per-process-limit` identifies an OS termination. A return to save selection can also come from the client's own recovery path. Session archives let us distinguish a previous run from the build installed when the log was copied.

### 1. Reproduce the load failure on the device · 24 November

The day 54 save `54_Frederick_Open_Passage.vsgm1` covers two levels of a 180 × 180 map. Its archive checks passed and a copy loaded in a headless Mac run. Disabling the Ensrick portraits on the iPad did not resolve the failure. A matching Jetsam report put the process at about 700 MiB. We added footprint samples around startup, the menu, save loading, server deserialization and client initialization.

### 2. Locate the growth before deserialization · 20261124.1–.3

Build .1 recorded 48.5 MiB at startup, 287 MiB after initialization and 661 MiB at the start of loading. Build .2 reached 645 MiB before reading the save and 688 MiB as terrain initialization began. Texture counters alone could not account for the growth. Tracking live images and allocations in .3 exposed repeated copies of font files across sizes, including a 25,111,640-byte color font. All three builds still failed.

### 3. Remove two sources of font duplication · 20261124.4 and 20261125.1

Build .4 shared immutable font input across sizes. Eight reuses avoided about 75 MiB of duplicate input buffers. The server finished restoring the game, but the client still ran out of memory. FreeType was also copying font tables through the SDL_ttf stream adapter. For memory-backed streams the patched adapter exposes the existing bytes directly and keeps them alive while the face uses them. Nine Mac raster comparisons matched. On .1 the iPad reached the adventure map for the first time, then failed while scrolling.

### 4. Account for rebuilt images and temporary allocations · 25 November

Animations could retain an evicted image and rebuild it on the next draw outside the cache budget. Build 20261125.2 registered rebuilt images again and protected recently drawn frames during routine eviction. The player could scroll the map, but iOS terminated the process on entering a town.

The next builds checked process headroom before allocating optional graphics, including pending work, DDS decoding and scratch images. Under pressure the renderer frees rebuildable data, draws the original layers with shadows and transparency, and retries higher resolution when space returns. Town entry became quick. After closing a hero window the map once stopped responding until the player backgrounded and resumed the app. We added timestamps for touch delivery, frame work and cache scans.

### 5. Reduce time spent looking for memory to free · 20261203.1–.2

During one pan, 112 scans consumed 1.13 s, about a quarter of the sample. Coalescing requests still left 97 scans in 10.6 s of battle, consuming 3 s and releasing an estimated 195 KiB per scan on average. After low-yield scans the routine interval now increases to 500 ms. Emergency requests still run immediately.

On ordinary steps to adjacent, visible, unguarded tiles the selected hero's movement bar updates independently. The client skips repeated panel updates during the route and keeps full updates for guarded destinations and attacks. In the next test the battle settings window opened in 178 ms with a 2.2 MiB footprint increase. Play continued.

### 6. Separate battle input, visits and enemy turns · 20261203.3–.4

- The victory videos were present. The build had video playback disabled. Build .3 enabled FFmpeg and Bink decoding. Build .4 added separate timestamps for Wait input, request dispatch, server execution, acknowledgement, animation, drawing and the next active stack.
- Six before-visit saves took 2.31–3.82 s, with a median of 3.08 s. The median compression interval was 2.38 s. The last resource pickup took about 49 ms once the save finished.
- During the enemy turns on day 41, sampled footprint rose from 633.5 to 685.9 MiB. The last graphics scans recovered at most 409 KiB each. iOS terminated the process at 700 MiB. The log did not identify the last allocation.

### 7. Reduce save work and release idle path nodes · 20261203.5–.7

We checked which operations already existed in 1.8. The save browser reads the META chunk directly, so it needed no external index. The sparse path pool already existed but retained capacity between turns.

- **Before-visit saves.** The server switched GAME to zlib level 1. When the memory budget permits, the serializer reserves space based on the previous successful save, rounded up to 64 KiB and capped at 8 MiB. Larger saves can still grow normally.
- **Pathfinding.** The pathfinder allocates sparse nodes in batches and can release idle capacity after an AI turn under pressure. It keeps reusable storage when headroom permits.
- **Sound and motion.** The client can evict decoded effects with no active playback. During movement it pauses scenery animation and draws the map at a lower resolution. Hero motion and object fades continue on their own clocks.
- **Recovery.** Sustained pressure can end the local game and reopen save selection. The player reached that screen while panning. The process remained alive.

### 8. Check memory again before leaving the game · 20261203.8–.9

The first return lacked a complete trace. Code inspection found a path that could end play after 250 ms without a fresh measurement after cleanup. Build .8 required emergency reclamation and a new process sample before leaving the game. It also preserved logs across restarts.

Panning triggered another return. This time the live image count rose from 3,583 to 5,926. Retained source graphics accounted for at least 91.4 MiB of additional data. Build .9 released idle animation references to decoded frames outside the view. A later battle still ended in a confirmed Jetsam termination.

### 9. Reduce time spent writing each save chunk · 20261204.1–.2

The preceding **20261203.9** session recorded a median 1,662 ms over five visits. HEAD took 642.1 ms and GAME 403.6 ms by their individual medians. The log was retrieved after 20261204.1 was installed. Its session time and the executable UUID in the iOS report identify the earlier run.

On calibrated iOS devices the writer now sends GAME directly to the final buffer at zlib level 0 for before-visit saves. HEAD uses level 1. Numbered autosaves use level 1 for both chunks. Manual saves retain default compression. The median visit interval reached 648.5 ms over 28 visits in 20261204.5 and 557 ms over 47 in 20261204.6. A .6 before-visit GAME chunk took about 7.11 MiB on disk.

The text cache had grown from 8.3 to 14.7 MiB during one battle. The calibrated profile now caps it at 6 MiB and evicts unused strings under pressure. To avoid alternating image sizes between visible enemy steps, the renderer holds the lower map resolution across those steps.

### 10. Verify the battle rendering path on the GPU · 20261204.2–.3

Battle 100 started with 410 creatures in 11 stacks. The slowest battlefield paint took 663 ms. Moving eight hexes took 8.25–9.29 s including animation and waiting. The trace gave no evidence of a separate movement calculation per creature. In battle 102 iOS terminated the process at about 701 MiB.

A GPU check disabled the lower-resolution animation pass even when the renderer had created a compatible target. Build .3 tested the target itself, kept the interface and static battlefield at full quality and began reclaiming memory sooner during sustained battle pressure. A new counter confirmed that 604 of 604 animated paints used the intended pass in .4 and 9,825 of 9,825 in .6. These counts identify the active rendering path. The display frame rate remains unknown.

### 11. Release the covered map and stream music · 20261204.4

The text cache explained only a fraction of battle memory use. We added separate counters for map assets, animation, text, sound and temporary buffers. On battle entry the client keeps the last map frame, drops rebuildable map resources and recreates them on return. Across nine later openings the median footprint reduction was 2.40 MiB, with a maximum of 23.80 MiB.

The mixer now streams loose music files and releases the previous input after switching tracks. In .6, 58 file-backed opens retained no compressed input bytes and 45 opens used buffered resources. The counts leave decoder memory and long-session audio growth unquantified.

### 12. Investigate a failure before manual writing began · 20261204.4–.5

The last resource seen in .4 was the save window background. iOS terminated the process before the manual writer started. A headless Mac replay revealed a separate long-lived allocation. Dense AI route grids grew from zero to 33.2 MiB between days 60 and 62 and were still present on day 65. Trimming the sparse node pool left these grids in place.

Build .5 released unused dense grids after each AI turn while preserving grids with active readers. The save picker omits the heavy background and preview under pressure. Three manual writes completed in .5. Footprint fell by 6.19–13.46 MiB across 12 grid releases, and by 37.35–55.78 MiB across 16 releases at a different campaign position in .6.

### 13. Address the remaining interaction delays · 20261204.5–.6

- **Wait in battle.** Compare the visible stack state and batch label changes into one queue update. Median handler-to-acknowledgement time fell from 1,321.5 ms for 60 commands to 354 ms for 37 commands in different battles. Server execution took a median 0.886 ms in .6. The player can regain control later than the acknowledgement.
- **Objects appearing or disappearing.** Use the object's occupied tiles and check the world coordinates in each cache slot. This avoids scanning the visible map. Each of 17 recorded fade-outs invalidated two to six tiles. Marking them took at most 1 µs, excluding subsequent drawing.
- **Building menu.** Before constructing the hall, check available memory and trim the covered map if necessary. All eight recorded openings reached first draw. Two triggered cleanup, increasing headroom by 4.46 and 20.39 MiB.

### 14. Test several campaign turns on the combined build · 8 December

Five loads reached the player interface, including one before-visit save and three numbered autosaves. The log contains 340 hero steps, 47 before-visit saves, nine numbered autosaves, 69 completed stack moves and eight battle result windows. The player found the game playable over several turns. The first victory video frame was ready seven times. The trace cannot confirm complete playback.

During the last manual save, the main thread aborted in shutdown code while the server was still compressing data. This differs from the earlier memory-limit termination before the writer started. The last file remains unverified. The section on the 8 December failure below gives the thread and timing evidence.

## Device observations

Unless a row specifies a different build, the measurements come from the 8 December session of 20261204.6. Times are medians over completed events. Each footprint delta is the difference of adjacent, named process samples around one operation. Other threads can allocate or free memory in that interval. Logical cache bytes and physical footprint have different meanings. Deltas from different operations cannot be summed into a peak saving.

### Loading and memory pressure

| Change | Evidence and limits |
| --- | --- |
| Share immutable font bytes across SDL3 font sizes | The client recorded one load and four reuses of the 25,111,640-byte color font. Four independent copies would cost another 95.8 MiB of source buffers. This is a storage calculation. Build 20261124.4 still reached the process limit. |
| Let FreeType borrow memory-backed SDL_ttf streams | On 20261125.1 the Frederick save reached the map, then the app failed while scrolling. The previous build failed during loading. The separate cost of the table copies was measured on Mac only. |
| Track process headroom and pending allocations | On 20261125.2 the map opened but entering town still hit the process limit. The final client budget covers optional scaled layers, DDS decoding and scratch images. The 8 December log has five loads reaching player interface initialization, including a before-visit save and three numbered autosaves. Median load start to interface initialization was 4.615 s. Footprint at those five checkpoints was 561–616 MiB. |
| Reclaim reconstructible SDL3 assets on the render thread | Keep recent draws during routine scans, re-admit evicted images on use, deduplicate deferred destruction and relax recency under pressure. Of 8,156 logged scans, 7,856 reported a positive logical release. Median scan time was 9.14 ms, maximum 376 ms. Cleanup can itself delay a frame. |
| Retire unused animation references, retry deferred images and preserve base layers | 443 idle-animation cleanup records, including 301 in pressure mode. A denied high-resolution variant can temporarily use base art with shadows. The retry path preserves real tile changes. The device log gives no isolated frame-rate or pixel-equivalence result. |
| Bound rendered text and reclaim unused strings | The device logged a 6 MiB budget. Maximum sampled retained text was 3.42 MiB across 1,054 samples. The cap alone cannot explain the overall result. |
| Recover a local game after sustained pressure | The client rechecks memory after emergency reclamation, drains gameplay callbacks and can return to save selection. No completed pressure-triggered return was logged in this session. Recovery can discard unsaved progress. Required allocations remain outside the optional graphics budget. |

### Adventure map, towns and AI

| Change | Evidence and limits |
| --- | --- |
| Update the movement bar independently and defer redundant interface work | Across 340 traced steps, median tile UI time was 12 µs, UI publication 56 µs and the full step 168 ms. Animation waiting accounted for a median 167 ms. The longest step took 1.018 s. |
| Hold scenery animation and reduce map resolution during motion | The calibrated renderer can paint 32 × 32 tiles during motion and hold the mode across visible enemy steps. Scenery resumes after a short grace period. Hero and fade clocks continue. The player reported smoother play overall. Motion can look softer. The info log lacks the debug transitions needed to attribute this improvement to the raster change. |
| Invalidate affected tiles on object transitions and guard nested completion | 17 recorded fade-outs invalidated 2–6 cached tiles each. The invalidation itself took 0–1 µs. This excludes the fade and subsequent draw. There was no separate device sample for disembarkation or fade-in. |
| Suspend covered map resources in battle | In nine before/after pairs footprint fell by 0.32–23.80 MiB, median 2.40 MiB. The published map frame stays available. The scene rebuilds working resources on return. |
| Trim the covered map before constructing the building menu | Eight openings reached first draw. Two triggered preflight. Headroom rose by 4.46 and 20.39 MiB before construction. Median time from open to first draw across all eight was 853 ms. These two releases do not measure the reduction in peak memory during the whole opening. |
| Release unused dense route grids after AI turns | In 16 paired samples footprint fell by **37.35–55.78 MiB**, median **43.68 MiB**, immediately across dense-grid release. Retained readers keep their grids. On the earlier 20261204.5 session, 12 releases on a different position gave 6.19–13.46 MiB. The benefit varies with the grids retained. |
| Reserve sparse path nodes in batches and release idle pools under pressure | Three additional releases dropped logical pool capacity by 4, 8 and 8 MiB. Subsequent footprint changes were −4.00, −4.20 and −4.28 MiB. The remaining turns kept reusable capacity. These are separate samples after dense-grid cleanup. |

### Battle, saves and media

| Change | Evidence and limits |
| --- | --- |
| Use a native-resolution battle pass for animations | The renderer counted 29,899 battlefield paints. All 9,825 animated paints used the native pass. There were 69 completed unit-movement handlers and eight result windows pushed. Paints can outnumber displayed frames. Decoding a victory video does not prove display. |
| Redraw the stack queue only when its visible state changes | Compare icon, owner, count, turn, wait and defend state. Batch child-label updates into the queue redraw. For 37 local Wait actions the median callback-to-acknowledgement interval was 354 ms, against 1,321.5 ms for 60 actions on 20261204.5. On .6 the median server action was 0.886 ms. The sessions contained different battles. No isolated iPad speedup can be assigned to the queue. |
| Write the before-visit GAME chunk directly to the destination at zlib level 0 and use level 1 for HEAD | Across 47 visits, the median interval bracketing the save was **557 ms**. The writer itself took 544 ms, including 127.3 ms for HEAD compression and 9.6 ms for GAME. On 20261203.9 five visits measured 1,662 ms end to end, 642.1 ms for HEAD and 403.6 ms for GAME. Different campaign states and system load limit the comparison. The .6 GAME chunk occupied about 7.11 MiB. |
| Use fast compression for numbered autosaves | Nine completed writes had a median duration of 963 ms. Median GAME encoding took 311 ms for a 2.45 MiB output. The smaller file costs more CPU than the before-visit profile. Rotation and chunk layout are unchanged. Three numbered saves from the session reached the game interface again. |
| Simplify the manual save screen under pressure | The client omitted the background and preview once. Manual compression remained at its normal setting. The final manual save lacks a completion record. See the failure below. |
| Stream loose music files, detach old inputs and trim idle sounds | 58 file-backed source preparations reported zero cached compressed bytes, 45 used the buffered resource path. 366 reclamations reported a positive estimate for sound effects. Decoder and active audio memory still count toward footprint. |
| Track changed regions for software uploads and defer GPU destruction | A bounded region list falls back to a full upload. The device used the GPU path. CPU tests cover region selection and disposal ownership. No software-upload speedup was measured on the iPad. |
| Retain session logs and trace input, rendering, saves and memory | The archive preserved the .5 session byte-for-byte across the next launch. Logs separate callback, request, server, animation and draw phases. Detailed logging has a cost. No comparison with logging disabled was performed. |
| Stage unsigned bundles outside Xcode | The Ninja path built the installed arm64 client. The upgrade check compared 28 save/configuration files by hash and 1,273 resource paths by size. This is packaging and data-preservation evidence. |

## Unresolved failure on 8 December

The final manual save opened the reduced picker at 22:28:01. The server entered saving at 22:28:08 and finished serialization at 22:28:09. The last process sample was 665.26 MiB. At 22:28:13 the system recorded **SIGABRT** on the main thread during application teardown. Symbolication with the matching arm64 executable places the return address inside the menu video destructor, at the deferred texture destruction boundary. The server thread was still in zlib under `CSaveFile::addChunk`.

The report establishes concurrent shutdown and save compression. It does not identify what initiated shutdown, establish a Jetsam kill, or prove that the manual file reached disk. Reproduce termination during a long save and verify video/renderer lifetimes and file persistence before treating that path as stable.

## Verification on macOS

The 111 focused engine tests passed. A fresh CPU-only build of the nine SDL3 checks passed with AddressSanitizer and UndefinedBehaviorSanitizer. These checks cover allocation failure, deferred disposal, image fallback, the screen damage list and music stream lifetime. They do not exercise the iOS GPU driver.

The wider macOS run completed 1,394 of 1,408 enabled engine tests successfully across separate runs. Fourteen AI tests timed out. A sample of `Nullkiller2_AIGateway.stopsRouteWhenMoveConsumesLastMovementPoint` showed a shared lock wait in `moveHeroToTile`. Each of the 14 tests also timed out in an individual 18-second run on the earlier benchmark control built from `948333932` plus the test harness (`ece09081e`). That control predates the 18 November base. A clean full-suite result is still outstanding.

## Reproducing and interpreting the measurements

1. Build the pinned source with the dependency and calibration above. Keep the same game data, mod preset, rendering backend and graphics settings. Use copies of the campaign saves in an isolated profile. No game assets, personal saves or device reports are distributed here.
2. Load a large save, move a hero, collect objects, switch towns, enter the hall, play a battle including Wait, end a turn and reload both types of autosave. Record build, map position, usable heroes, armies and turn order. Check manual save and reload independently.
3. For each phase, compare the matching [load checkpoints](IOS_Load_Memory_Trace.md), [battle request IDs](Battle_Trace.md) and [input timestamps](iOS_Input_Diagnostics.md). Pair Wait callbacks with sends by input timestamp, battle and stack, then acknowledgement by request ID. Use `visit.before-save` to `visit.after-save` for the outer interval. Use `footprint_before - footprint_after_dense` for dense tables alone. Exclude incomplete pairs and report their count.
4. Alternate control and patched builds on identical positions before claiming a causal difference. Repeated session loads, changes in army size, long background periods and render pressure make elapsed session length unsuitable for an FPS estimate.

The separate Mac font probes used nine faces and identical output rasters. Source sharing reduced measured footprint growth by 191.72 MiB. The SDL_ttf probe with shared sources reduced it by another 184.63 MiB in that fixture. Neither value measures iPad footprint.

Two narrower Mac experiments on `964577d29` used CPU rendering or a headless client. Four matched battles reduced explicit queue redraw requests from 165 to 87, without a reliable whole-battle speedup. Five paired AI runs with the iOS hook enabled for measurement showed no consistent turn-time improvement or immediate physical memory drop on macOS. These experiments exercised individual changes on a later base.

For the cache and memory fixtures see [SDL3 asset retention](SDL3_Asset_Cache.md) and [process memory admission](Process_Memory_Admission.md). The MP3 seek fixture is a four-second 440 Hz test tone. The following command reproduced its SHA-256 digest on the test host.

```sh
ffmpeg -f lavfi -i 'sine=frequency=440:sample_rate=44100:duration=4' -ac 1 -c:a libmp3lame -b:a 64k -write_xing 0 -id3v2_version 0 music-stream-seek.mp3
```
