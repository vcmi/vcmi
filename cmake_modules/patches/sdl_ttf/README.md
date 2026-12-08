# SDL_ttf memory-stream correction

This local diagnostic patch targets SDL_ttf 3.2.2, upstream commit `a1ce3670aec736ecbf0936c43f2f0cc53aa61e5b`.

SDL_ttf opens fonts through a callback-backed FreeType stream. FreeType copies complete SFNT tables from this stream into each face, including large SVG and COLR tables. Sharing VCMI's immutable font-source buffer does not remove these table copies.

The patch gives FreeType a borrowed memory view when SDL advertises a memory pointer and a size matching the stream. It checks the source offset and integer ranges. Other streams retain the callback path. Each face retains its existing stream and close/refcount behavior; the backing bytes must remain valid until the last dependent font closes. VCMI's shared font data provides this lifetime. No public API, font selection, point size, raster settings or serialized fields change.

Apply to a separate SDL_ttf checkout:

```sh
git checkout a1ce3670aec736ecbf0936c43f2f0cc53aa61e5b
git apply /path/to/0001-borrow-memory-font-stream.patch
```

The patch includes `test/MemoryStream.cpp`, a standalone C++20 probe. Link it against the rebuilt SDL3_ttf and SDL3, with assertions enabled (`-UNDEBUG`). Run it with a local color TTF path; no font or game asset is included. Repeat under AddressSanitizer. It checks raster equality, custom/file fallback, inconsistent properties, source offsets, failed opens, caller-owned streams, copied-face close order and immutable input bytes.

The paired Mac fixture used the same 25,111,640-byte Noto Color Emoji file and nine faces, with VCMI's source-buffer sharing enabled in both arms. Heap growth fell from 219,670,688 to 26,448,320 bytes. All nine RGBA rasters and dimensions matched. This CPU fixture used HarfBuzz on and PlutoSVG off; these numbers do not establish iPad savings or successful game loading.

The diagnostic iOS build uses a separate static archive with the original Conan features: arm64, iOS 12.0, HarfBuzz off, PlutoSVG on. A build-local SDL3_ttf package wrapper overrides only `CONAN_LIB::sdl_ttf_SDL3_ttf_RELEASE`'s archive location. The original Conan package and system libraries remain unchanged. This patch is not applied by the normal VCMI dependency recipe. Record the source revision, patched archive hash and final app UUID for each diagnostic build, then verify the installed bundle/build and a load on the target iPad.
