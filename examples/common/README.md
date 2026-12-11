# common

Shared core of the example viewers (`gracia_demo_common`). It is platform-agnostic: no window
system, no OpenXR, no Android glue, and no UI toolkit. All three examples —
[`desktop_viewer`](../desktop_viewer/), [`xr_viewer`](../xr_viewer/), and
[`android_viewer`](../android_viewer/) — link it.

Everything here depends only on `gracia::sdk`, Vulkan (`volk` + headers), and GLM. Window, headset,
Android lifecycle, and UI code stay in the viewer that owns them.

```text
include/gracia_demo/
  vk_common.hpp     Queue families, DeviceRequest, dynamic rendering helpers, barriers
  frame_ring.hpp    Command buffers and fences for in-flight frames
  camera.hpp        SceneCamera (over gracia::Camera) and CameraInput (orbit, look, pan, zoom, fly)
  player.hpp        SDK context, scenes, audio setup, and playback clock
  scene.hpp         Scene and SceneGroup (static, MINT, GRV, late metadata, viewpoints, portals)
  math3d.hpp        Bounding box helpers
```

## Components

- **`vk_common`** builds `VkDeviceCreateInfo` for all three viewers: `desktop_viewer` and
  `android_viewer` pass `DeviceRequest::info()` to `vkCreateDevice`, and `xr_viewer` passes it to
  `xrCreateVulkanDeviceKHR` (so the extension list and feature chain live on an object with a clear
  lifetime). `beginColorRendering` and `endColorRendering` handle dynamic rendering and layout
  transitions (taking the target `finalLayout` for window present vs OpenXR swapchains).
  `compute` queue family stays `~0u` so the SDK leaves the compute queue unused.
- **`frame_ring`** manages command buffers and fences within the 3-frame SDK ring depth on graphics
  queue index 0.
- **`player`** owns the SDK context (`GRACIA_AUDIO_OUTPUT_DEVICE`), scenes, and the single playback
  clock implementation (`SplatsPlayer::advance`). All playback rules live in
  [`../../AGENTS.md`](../../AGENTS.md). Viewers pass draw-call `buffering` back with
  `setBuffering()`, update `setListener()` from the camera, and read transport state.

## Add shared code

Place code here only when multiple viewers need it **and** it depends solely on `gracia::sdk`,
Vulkan, and GLM. Helpers that touch GLFW, Dear ImGui, OpenXR, or `android_native_app_glue` stay in
their own viewer.
