# iOS load-memory diagnostics

This diagnostic branch records process memory at save-loading boundaries without changing serialized fields, graphics settings, or game rules.

- `[load-memory] stage`: the completed checkpoint; a missing next checkpoint narrows an interrupted load to the intervening operation.
- `footprint_bytes`: `TASK_VM_INFO.phys_footprint`, including the process's accounted compressed memory.
- `resident_bytes`: `TASK_VM_INFO.resident_size`.
- `compressed_bytes`: `TASK_VM_INFO.compressed`.
- `malloc_in_use_bytes` and `malloc_allocated_bytes`: live allocation and reserved-zone totals from `malloc_zone_statistics`, summed across malloc zones. Reserved bytes are not all resident and are not a process footprint estimate.
- `memory=unknown`: the kernel did not return a usable sample; zero memory use must not be inferred.

```text
[load-memory] stage=state.map.begin footprint_bytes=123456789 resident_bytes=123456789 compressed_bytes=0
```

The numbers above illustrate the record format. They are not device measurements.

The client records startup and initialization. The loader records GAME chunk decompression, map terrain and object storage, players, heroes, campaign state, bonus restoration, script initialization, and server state. Loading the save-selection metadata does not produce per-file memory records. Serialization used to save games emits no state or map checkpoints.

Additional checkpoints cover main-menu construction, selected save headers, lobby StartInfo copying, and loading-screen construction. `[load-memory-dds]` records the retained decoded-sheet bytes and the dimensions/bytes of each DDS decode on a cache miss. These records distinguish a configured cache cap from actual occupancy; they do not change cache policy or image pixels.

`[load-memory-image]` records dimensions and CPU surface bytes for images of at least 1 MiB when loaded, scaled, or uploaded to a new texture. Owner addresses correlate these events within one process. The surface byte count excludes the texture's separate allocation and must not be summed across repeated events as live memory.

Sampling uses APIs available on iOS 12 and also runs on macOS. Other platforms do not emit these records. The existing file logger flushes each completed record. The tracing component adds no polling thread or recovery action. The SDL3 renderer's separate [process-memory admission policy](Process_Memory_Admission.md) uses these platform measurements without changing save serialization.

For this bounded census, disable asynchronous upscaling before a cold launch and leave it disabled throughout the run. Disabling the setting does not drain workers queued earlier in the same process. The rendering thread samples live images and cache sizes at most once per two seconds, before its existing eviction drain and under the frame's interface lock. `[load-memory-images]` separates unique live scalable images, recorded and remeasured retained-cache bytes, and pending eviction bytes. These categories overlap and must not be summed. The live-image census excludes expired weak entries and font internals. `[load-memory-text]` reports the text cache separately. Census work and allocator statistics add diagnostic overhead; this build is not suitable for timing a performance comparison. No image contents or rendered strings are logged.

For comparison, keep the same save and mod/settings profile, close the app, and load the save once after installing the diagnostic update. Retain the full client log and any corresponding Jetsam report. A Jetsam report establishes a system termination reason; these checkpoints localize the interval and show retained memory, but cannot identify individual allocations or guarantee capture of transient peaks.

The font-buffer correction following these measurements shares immutable SDL3 TrueType source bytes across font sizes. The key includes the resolved resource URI and its filesystem modification time; different mod sources remain distinct. Weak entries do not retain unused font data. Each font retains its own stream, point size, style and `TTF_Font`, and closes that font before releasing the backing bytes. `[font-data]` records source size and reuse so the device run can establish which files were deduplicated. This removes backing-buffer duplication; it does not bound FreeType allocations, image memory or total process memory. In-place changes that preserve both source URI and modification time are not detected while an old font still retains the buffer.

The follow-up [SDL_ttf memory-stream patch](../../cmake_modules/patches/sdl_ttf/README.md) removes a separate layer of per-face FreeType table copies. It is applied to an isolated dependency build; the standard VCMI dependency recipe is unchanged. Keep its native raster/safety results separate from measured device savings.

The gameplay trace connects input and redraw phases to subsystem-specific records:

- `[map-trace]` measures the selected hero's adjacent-step UI preparation, animation wait and publication. `[ui-trace]` measures window opening and samples slow redraws. `client.frame_phases` splits slow frames into interface-lock wait, update and input dispatch, redraw and screen-texture upload. A window-open record measures construction and presentation to the window manager. First draw remains a separate event where explicitly recorded.
- `ai.armies` gives the normal non-turret battle roster by unit, side, creature ID and count. The roster is capped and reports truncation separately from its full totals. `[battle-memory]` records footprint and headroom on battle opening and results, with at most one paired action sample started per second. These snapshots share a battle ID with battle-action and AI traces. Compare them with the periodic resource census and the system termination report to localize an unexplained increase.
- `[load-memory-audio]` estimates decoded sound-effect bytes from mixer duration and format. The unique estimate deduplicates cache and mixer-track references. Active tracks include paused tracks. Streamed music and native mixer overhead are outside the estimate. Decode and reclaim totals are cumulative for the process.
- `[load-memory-def]` estimates live raw DEF data and metadata. `def_estimated_bytes` in a `[process-memory]` reclaim record counts cache-only DEF files released under pressure before trimming decoded frames. It does not measure renderer pixels or the change in process footprint.
- The AI-turn workspace record reports dense path grid bytes released at the end of each iOS AI turn and sparse path node storage before and after pressure-based reclamation. Cache grids still used by a reader stay alive. Compare `footprint_before` with `footprint_after_dense` and `footprint_after` to measure the process separately from the reported storage bytes. A turn boundary snapshot does not represent a new allocation request.
- When iOS signals memory pressure or measured headroom reaches the process reserve, the manual save picker opens without decorative art and the map preview. Save metadata needed for filename selection and overwrite confirmation still loads through the usual list. The save writer and format are unchanged.
- `[map-object-transition] stage=invalidate` reports only the cached tiles affected by object fades and disembarkation. The elapsed time covers invalidation, excluding the existing fade duration and the following redraw.
- `[town-memory] stage=preflight` records headroom before the building menu, after releasing the dormant map renderer, and after any additional pressure scan. Pair it with `town.hall.first-draw.*` and `[map-view-memory]` to distinguish scene release from the peak when the window stack is redrawn.

Validate with the iOS 12 build, a native dirty-allocation/release probe for the memory sampler, and a comparison of serialization fields and feature gates with the baseline. A successful build or Mac load does not establish successful iPad loading. The build must not be reported as a confirmed device memory fix before the target load is measured.
