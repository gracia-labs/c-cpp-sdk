# xr_viewer

An OpenXR + Vulkan stereo headset viewer for Gracia scenes. It shares the SDK setup and playback
clock with [`desktop_viewer`](../desktop_viewer/) through [`examples/common`](../common/) and
replaces the window swapchain with an OpenXR stereo session.

## Features

- **Static and video:** `.ply`, `.sog`, `.guf` (static), `.mint` and `.grv` (video), plus HTTP(S)
  streams (`--stream`).
- **Stereo:** one renderer (`vr = true`), one `render()` call a frame, and one draw call for each
  eye (multipass stereo).
- **Head tracking and VR viewpoint:** the runtime supplies the pose and asymmetric FOV projection
  of each eye. When a `.grv` defines a VR viewpoint, `gracia::vrPlacement` places the viewer eye at
  the viewpoint upright in its heading at full scale; otherwise the scene places in front of the
  reference space origin.
- **Sound:** plays `.grv` audio on the default playback device with the listener at the head
  midpoint between both eyes.
- **Video playback:** loops using the shared `SplatsPlayer` clock.

## Build

From the SDK root (all dependencies, the OpenXR loader too, resolve offline from `deps/`):

```sh
cmake -S . -B build
cmake --build build --config Release --target xr_viewer
```

The OpenXR loader links statically, and the build copies `gracia_sdk.dll` (Windows) or
`libgracia_sdk.so` (Linux) next to the executable.

## Run

```sh
xr_viewer <scene.ply|.sog|.guf|.mint|.grv> [more scenes ...] [options]
```

| Option | Effect |
| --- | --- |
| `--stream <url>` / `--token <t>` | Open an HTTP(S) stream (MINT with `--token` or `.mint` path; otherwise `.grv`) |
| `--head <file>` | Head file for a head-hashed `.grv` stream (local `.grv` reads `<file>.head` automatically) |
| `--seek <s>` | Start video at `s` seconds |
| `--scale <m>` | Target scene radius in metres (default `0.75`; ignored when `.grv` defines a VR viewpoint) |
| `--distance <m>` | Metres in front of origin (default `2.0`; ignored with VR viewpoint) |
| `--height <m>` | Metres above origin (default `0.0`; ignored with VR viewpoint) |

An OpenXR runtime is required (no physical headset is required: Meta XR Simulator renders the
Vulkan stereo path as a Meta Quest 3). If no runtime is installed, `xr_viewer` exits immediately;
if a runtime has no headset attached, it waits 10 s and exits cleanly.

## Colors

Splats store pre-encoded sRGB color values. `xr_viewer` requests an `*_SRGB` OpenXR swapchain
(`VK_FORMAT_R8G8B8A8_SRGB` or `VK_FORMAT_B8G8R8A8_SRGB`) so the compositor treats the pixels as
sRGB, creates aliased `*_UNORM` `VkImageView`s (`VK_FORMAT_R8G8B8A8_UNORM` / `B8G8R8A8_UNORM`),
and passes `GRACIA_COLOR_FORMAT_RGBA8_UNORM` to the SDK so fragment output writes without a second
gamma encode. If the runtime offers no `*_SRGB` swapchain format, it falls back to plain `*_UNORM`
and logs a note.

## Limits

No overlay, no mirror window, no controller input, no split layout, and no depth-as-color view.
Scenes come from the command line. Every OpenXR and playback rule is listed in
[`../../AGENTS.md`](../../AGENTS.md).

Vulkan validation layers report a `WRITE_AFTER_WRITE` hazard inside the OpenXR runtime's own
`xrEndFrame`, outside this code.

## Layout

```text
src/
  main.cpp        CLI parse, OpenXR session loop, per-eye record
  xr_context.*    OpenXR instance, session, swapchains, and Vulkan device setup
  xr_viewer.*     Stereo renderer, scene placement, and listener updates
  xr_math.hpp     XrFovf projection, XrPosef pose, and scene placement
```
