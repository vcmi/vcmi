# SDL3 asset retention

The SDL3 cache retains assets by identity and uses actual draws to update recency once per image per frame.

- An animation can keep an image alive after cache eviction. Drawing that image re-admits it, including rebuilt variants.
- Assets drawn in the current or last completed frame are protected from ordinary LRU reclamation.
- Cold LRU retention uses the larger of the configured budget and the largest unique source-draw working set measured in one completed frame. The capacity floor survives composed-cache frames with no source draws and GUI-only updates. It does not sum working sets across frames. A larger earlier scene can therefore leave a larger capacity until the renderer is destroyed; an LRU source can still be reclaimed when a pan exceeds that capacity.
- At the next frame boundary, accounting includes textures and flips created by the completed draw. Other retained assets are remeasured every 250 ms, including asynchronous results that finished while off screen.
- Reclamation runs on the rendering thread under the frame interface lock. Pending entries are deduplicated by identity; re-admission cancels pending reclamation. Unfinished asynchronous variants defer reclamation until a later frame. Size sampling returns the last complete measurement while any variant is loading, after checking the worker's atomic publication flag.
- Reclamation preserves the original 1x source and permanent palette-animation images. The retention budget limits cold assets; [process-memory admission](Process_Memory_Admission.md) can reclaim idle derived layers below that budget and reset its historical capacity floor.

The existing Apple image census adds `cache_working_set_bytes` (recorded currently protected bytes), `cache_working_set_floor_bytes` (historical single-frame capacity floor), `live_image_floor_bytes` (per-image metadata plus preserved sources, or all bytes for permanent images), and `permanent_image_bytes` (a subset of the floor). These estimates can share underlying storage across images and must not be added to `live_image_bytes`. They exclude allocator overhead and use the existing texture-size estimate. The census remains disabled when asynchronous upscaling is enabled.

The focused CPU-only targets require native Boost, SDL3, zlib and libsquish development files. The cache target itself needs no SDL runtime. Set `CMAKE_PREFIX_PATH` for dependencies outside standard search paths; libsquish can also be supplied with `DDS_SQUISH_INCLUDE_DIR` and `DDS_SQUISH_LIBRARY`.

```sh
cmake -S clientsdl3/test -B /tmp/vcmi-sdl3-cache-test -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vcmi-sdl3-cache-test
ctest --test-dir /tmp/vcmi-sdl3-cache-test --output-on-failure
```

The cache fixture covers pending re-admission, alias deduplication, draw recency, 100 stationary frames above budget without reclamation, lazy texture growth, deferred asynchronous reclamation, 50 rebuild/reclaim cycles, composed-cache idle frames with GUI-only draws, pan/return re-admission, 50 disjoint viewports without capacity accumulation, pressure reclamation below historical capacity, and retry after an asynchronous owner becomes reclaimable. Separate fixtures compile production image methods with controlled engine/scheduler dependencies and CPU SDL surfaces. They do not exercise the full renderer, GPU behavior, or device memory limits.

The DDS fixture compiles the actual decoder and compressed stream with real libsquish, zlib and CPU SDL surfaces. It checks whole-sheet denial before body reads, compressed-header-only reads, crop pixels, cached-crop admission, active-reader protection, idle-cache reclamation and retry, invalid/truncated metadata, surface-allocation failure and desktop unknown-headroom compatibility. HD overlay/rotation pixels and GPU output require separate validation.
