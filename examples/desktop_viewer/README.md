# desktop_viewer

A Windows and Linux Vulkan + Dear ImGui viewer for Gracia scenes. Open local files or HTTP(S)
streams, orbit, look, or fly around them, inspect depth, play volumetric video with `.grv` sound,
and grade each scene.

## Features

- **Multiple scenes:** open several files together. `mix` composites them into one view; `split`
  places each scene in a draggable column (press `M` to toggle).
- **Static and video:** `.ply`, `.sog`, `.guf` (static), `.mint` and `.grv` (video), plus HTTP(S)
  streams (**File -> Open Stream...**). Local head-hashed `.grv` files load `<file>.head`
  automatically.
- **Transport:** play/pause (with buffering spinner), continuous scrub slider, playback speed
  (`0.1x`–`4.0x`), and volume (`0`–`1`).
- **Sound:** plays `.grv` audio on the default playback device with the listener at the camera
  (stops while paused/scrubbed/buffered; plays at speeds `0.5`–`2.0`).
- **Camera and portals:** Orbit and free-look (`Look`) modes (menu bar toggle or `C`), pan, zoom,
  and WASD/RF/QE fly with inertia. Single `.grv` scenes frame on `portalBBox`, start at
  `DISPLAY` viewpoint, orbit about `pivot`, and apply `portalFollow` in `mix` layout.
- **Depth view:** **View -> Depth as color** resolves splat depth through `SdkDepthResolver`, and
  **View -> Linearize depth** (`L`) linearizes display depth.
- **Appearance and flags:** Visibility and HSV sliders for each scene (with Reset), **File -> Set Flag...**,
  and **File -> Clear Network Cache**.

## Playback rules

[`../../AGENTS.md`](../../AGENTS.md) is the authoritative rule list and symptom guide. In summary:

- The client owns the clock (`SplatsPlayer::advance`), steps `dt` only when not buffered or
  scrubbed, holds scrub state for the entire `ImGui::IsItemActive()` drag with
  `ImGuiSliderFlags_NoRoundToFormat`, and calls `setTime()` immediately inside `seek()`.
- Draw every frame whenever `!draws.color.empty() && bool(draws.color[0])`, even when `buffering`
  is true, because the dynamic rendering scope clears the swapchain image.
- Hold each slot's `DrawCalls` until its fence signals (at most 3 frames in flight on graphics
  queue 0), wait for idle before scene or renderer swaps, and rebuild renderers when late metadata
  settles.
- Set video speed and audio listener every frame from clock state and camera pose.

## Build

From the SDK root (all dependencies resolve offline from `deps/`):

```sh
cmake -S . -B build
cmake --build build --config Release --target desktop_viewer
```

The executable lands in `build/bin/` (or `build/bin/Release/` on multi-config generators) with
`gracia_sdk.dll` / `libgracia_sdk.so` copied next to it.

## Run

```sh
desktop_viewer [scene ...] [options]
```

Pass one or more local files, or drag and drop files onto the window (two or more open in `split`
mode). Supported formats: `.ply`, `.sog`, `.guf`, `.mint`, `.grv`.

Options:

- `--split` — open multiple local scenes in split layout
- `--stream <url>` — open an HTTP(S) stream (MINT with `--token` or `.mint` path; otherwise `.grv`)
- `--token <t>` — token for a Gracia MINT stream
- `--head <file>` — head file for a head-hashed `.grv` stream
- `--zoom <f>` — initial zoom factor (local files)
- `--seek <s>` — start paused at `s` seconds (local files)

### Controls

| Input | Action |
| --- | --- |
| Left drag | Orbit or Look (or drag split divider) |
| Right / Middle / Alt + left drag | Pan |
| Scroll | Zoom (or adjust fly speed) |
| `W A S D` / `R F` / `Q E` | Fly move / up-down / roll |
| `Shift` | Sprint |
| `Space` | Play / pause video |
| `0` | Reset camera to start view |
| `C` | Toggle Orbit / Look camera mode |
| `M` | Toggle mix / split layout |
| `L` | Toggle linearized depth view |

## Layout

```text
src/
  main.cpp          Window, ImGui (HUD, menus, transport, appearance), input, main loop
  vk_context.*      Surface, swapchain, and present
  splat_viewer.*    Layout, renderers, depth resolver, camera, and appearance
  split_layout.hpp  Column ratios, divider drag, and scissor rects
```

Shared Vulkan setup, frame ring, camera, scenes, and playback clock live in
[`examples/common`](../common/).
