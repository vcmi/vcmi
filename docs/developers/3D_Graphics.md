# 3D Graphics

Optional rendering of the adventure map and battles in 3D. Town screens and all other windows are not changed. It is switched off by default and only replaces how a view is drawn. Game logic, server and saved games are not affected.

## Structure

- `client/lib/hd2d/`: static library with the renderer, a git submodule from [heroes3d-renderer](https://github.com/flamacore/heroes3d-renderer). It does not include any VCMI or SDL header. Its input is `hd::World` (`client/lib/hd2d/scene.h`), its output is an OpenGL texture.
  - `apple/`: the OpenGL functions used by the renderer, implemented with Metal; and the exchange of pictures between OpenGL contexts on macOS
- `client/hd2d/`: fills `hd::World` from the client classes and contains the settings window.
  - `Hd2d.cpp`: startup, settings, drawing of a scene in place of a layer
  - `HdMap.cpp`, `HdBattle.cpp`: adventure map, battle
  - `Pictures.cpp`: loading of images and animations from the game and from mods
  - `HdMenu.cpp`: settings window
  - `Disabled.cpp`: compiled instead of the other files if the build does not include the renderer
- `clientsdl3/render/ScreenHandler`: creates a second OpenGL context that shares textures with the SDL renderer, and composites the resulting texture with the interface. Apple devices need more, see below.

## Build

- `ENABLE_HD2D` (default `ON`): requires the SDL3 backend.
- Without it, the functions in `client/hd2d/Disabled.cpp` report that nothing is drawn in 3D, so the client needs no conditional compilation.

## Fallback

The original graphics are used in these cases:

- 3D graphics are switched off
- the SDL renderer is `software`, or a color scheme is active: the screen is not drawn by the GPU then
- the driver does not support OpenGL 4.1 or OpenGL ES 3.2, or a shader fails to compile
- the iPhone or iPad uses iOS 12 or a processor older than the A11, which can't write to enough color buffers at once

The functions `drawMap` and `drawBattle` return `false` in these cases and the client draws the view itself.

The SDL renderer has to use OpenGL to share textures. If 3D graphics are enabled at startup, the client requests an OpenGL driver. On Apple devices, it requests Metal unless the player has chosen OpenGL. If the player has chosen the `software` renderer, it is kept. Otherwise the default driver of SDL is used, and enabling 3D graphics takes effect after a restart.

## Apple devices

The renderer uses the same API as the SDL renderer:

| SDL renderer | 3D renderer | Exchange of the picture |
| --- | --- | --- |
| `metal` (macOS, iOS) | Metal | `metal_texture` creates a `CVPixelBuffer`, which the SDL renderer uses as a texture. `metal_copy` copies each picture to it. |
| `opengl` (macOS) | OpenGL 4.1 | SDL requests OpenGL 2.1 on all platforms. Only macOS provides exactly this version, which can't share textures with newer ones. `client/lib/hd2d/apple/GlSurface.mm` copies each picture to an `IOSurface` and from there to the texture of SDL. |

iOS only provides OpenGL ES 3.0, so it always needs Metal. The renderer has a single code path for all platforms: `client/lib/hd2d/apple/MetalGl.mm` provides the OpenGL functions it uses (`HD_GL` in `client/lib/hd2d/gl.h`) with Metal. It reports itself as OpenGL ES 3.2. Only what the renderer needs is implemented, so new OpenGL functions or formats in the renderer have to be added there as well.

`client/lib/hd2d/apple/MetalShader.cpp` translates the shaders when they are loaded. Metal shaders are C++: types and functions of GLSL are declared in a header (`PRELUDE`), and the shader becomes a struct whose members are its inputs and outputs. Only declarations are rewritten, so the shaders must follow these rules:

- one declaration per line, outside of functions
- `#ifdef` and `#ifndef` are the only conditions
- constructors don't change the type and join values in one step: `ivec3(ivec2(v), i)` instead of `ivec3(v, i)`
- vectors are compared with `lessThan`, `equal` etc., not with `==` and `!=`

Differences between OpenGL and Metal are handled in these places:

- Rows and depth range: the end of the vertex shader mirrors the picture and converts the depth, so that textures have the same content as with OpenGL.
- Texture borders and filtering of 32 bit depth are not available on all devices, so the shaders do it.
- A11 to A13 processors have less memory per pixel. The wave simulation uses 16 bit instead of 32 bit values there.

## Mods

No 3D models or additional images are required from mods. All images are read with the image loader of the client, so replaced and added graphics are used:

- Terrain, rivers and roads: the ground is built from the tile images. Hills, shores and river beds are derived from the terrain types. An unknown terrain uses the appearance of the most similar original terrain.
- Map objects and creatures: depth is estimated from the opaque pixels of the image and the blocked tiles of the object.
- Battlefields: the background image is projected on the ground. The surroundings are selected by terrain. If a mod paints its own background, everything above the ground is placed behind the field instead. This applies to images whose names do not start with `CmBk`, and can be switched off.
- Sieges: the walls are built in the style of the town. Towns from mods use the walls of Castle.

An image that can't be loaded is reported once in the log and is not drawn.

## Frame

`FrameRenderer` in `client/lib/hd2d/hd.cpp` draws one frame in these passes:

1. Shadow map of the sun
2. Scene: color, albedo, normal, emission, depth, motion and material
3. Ambient occlusion, smoke, lighting
4. Depth of field, light shafts, bloom, tone mapping
5. Temporal anti-aliasing and sharpening

On the adventure map the camera looks at the centre of the view of the client. Beside the edges of the map it stays behind, so that less of the screen is empty (`camera_edges` in `client/lib/hd2d/camera.cpp`). The selected hero or town is an exception and stays in the middle of the screen (`camera_held`).

The ground is composed from the terrain images first, one texel per original pixel, and again when the camera has moved by two tiles. A height is derived from the brightness of this picture, and stones, ripples or cracks are added by terrain (`client/lib/hd2d/relief.h`). The height texture wraps around, so scrolling only draws the part that comes into view. The shader of the ground follows the view ray through this height for the parallax and a second ray toward the sun for the shadows of the bumps. The map and battlefields have separate settings for it.

Rivers get a bed in the height of the ground and a direction (`RiverFlow` in `client/lib/hd2d/terrain.cpp`): maps do not contain one, so each river runs to its delta, or else to the end that is nearest to the sea. A delta is an object on the map. To have the same water as the river, `client/hd2d/HdMap.cpp` draws it on the images of the tiles below it.

`client/lib/hd2d/poses.cpp` can draw poses between two images of a creature animation (setting "Smoother creatures", off by default): the motion between the images is estimated per block of 8 x 8 pixels, and both images are moved along it and blended.

Shaders are written in GLSL. `gl_program` in `client/lib/hd2d/gl.cpp` adds the header for OpenGL or OpenGL ES. For iOS they are translated, see above.

On mobile devices the smoke over unexplored areas is off by default, volcano clouds are not available, and shadows, ambient occlusion and resolution are reduced.

## Settings

The settings window opens with the button "3D graphics" in the settings window of the game or with Ctrl+O. On mobile devices, the adventure map also has a button for it while 3D graphics are on.

Settings are listed in `client/lib/hd2d/config.cpp`. Values that differ from the defaults are stored in `persistentStorage.json` under `hd2d`. The main switch is `graphics3D` under `video` in `settings.json`, because the launcher has it too. Names and descriptions use the translation keys `vcmi.hd2d.*`.
