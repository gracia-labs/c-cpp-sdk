# AGENTS.md

This file guides coding agents that set up and integrate the Gracia C/C++ SDK (`gracia::sdk`).
[`README.md`](README.md) is the build and toolchain reference, and
[`MIGRATION-v1.md`](MIGRATION-v1.md) lists all API changes from `main`. Three worked examples
obey every rule below: [`examples/desktop_viewer`](examples/desktop_viewer/),
[`examples/xr_viewer`](examples/xr_viewer/), and
[`examples/android_viewer`](examples/android_viewer/), all backed by
[`examples/common`](examples/common/).

> Write docs in Simplified Technical English (ASD-STE100): short active sentences, present tense,
> no `-ing` verbs, no contractions, and no `e.g.`, `via`, or `per`.

## 1. Integrate into a CMake project

The SDK ships prebuilt Vulkan archives in `artifacts/` (`windows.zip`, `android.zip`,
`linux-x86_64.zip`, `linux-aarch64.zip`) with a C99 ABI (`gracia/SDK.h`) and header-only **C++20**
wrapper (`gracia/SDK.hpp`). Always disable examples before `add_subdirectory` so your project does
not pull in viewer targets, CPM, or Linux `-static-libstdc++`:

```cmake
set(GRACIA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory(path/to/c-cpp-sdk)   # defines gracia::sdk
target_link_libraries(my_app PRIVATE gracia::sdk Vulkan::Headers)
```

- **Vulkan headers:** `artifacts/*.zip` ships no `<vulkan/vulkan.h>`. Link `Vulkan::Headers`, the
  Vulkan SDK, or NDK headers. `SDK.h` defines `VK_NO_PROTOTYPES` before `#include <vulkan/vulkan.h>`:
  if your app uses static Vulkan prototypes instead of `volk`, include `<vulkan/vulkan.h>` before
  `gracia/SDK.h`.
- **Shared library placement:** `gracia::sdk` does not auto-copy runtime libraries into your app.
  - Windows: add a `POST_BUILD` copy of `$<TARGET_FILE:gracia::sdk>` (`gracia_sdk.dll`) next to
    your executable.
  - Linux: set `INSTALL_RPATH "$ORIGIN"` and place `libgracia_sdk.so` next to your executable (or
    on `LD_LIBRARY_PATH`). Minimum glibc: 2.28 (`x86_64`), 2.34 (`aarch64`).
  - Android: configure with NDK r27+, `ANDROID_ABI=arm64-v8a`, `ANDROID_PLATFORM=32`,
    `ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON`, and copy `libgracia_sdk.so` into `jniLibs/arm64-v8a/`
    (no `libc++_shared.so` needed).
- **Paths:** `PathStr` in `SDK.h` is `const wchar_t*` (UTF-16) on Windows and `const char*` (UTF-8)
  on Linux and Android. `SDK.hpp` accepts `std::filesystem::path`.

## 2. Vulkan device, context, and threading

Your app creates `VkInstance` and `VkDevice` (see `gvk::DeviceRequest` in
[`examples/common/src/vk_common.cpp`](examples/common/src/vk_common.cpp)):

- **Vulkan 1.3** instance and device, plus `VK_KHR_swapchain` for present. Enable
  `VK_KHR_dynamic_rendering` and `VK_KHR_synchronization2` when your host calls `KHR` entry points
  directly or targets Vulkan 1.2.
- Query `VkPhysicalDeviceFeatures2` chained with `Vulkan11Features`, `Vulkan12Features`, and
  `Vulkan13Features` through `vkGetPhysicalDeviceFeatures2`, and pass that same chain to
  `vkCreateDevice`.
- **Queues:** Graphics family index `0` is mandatory and must also submit and present your frames.
  Transfer family can be dedicated or equal to graphics; compute family can be `~0u` (unused) or
  equal to graphics.
- **Context and renderer checks:** Pass `vkGetInstanceProcAddr`, Vulkan handles, queue families,
  optional writable `cacheDir` (currently used for the Vulkan pipeline cache and temporary HTTP
  stream session data), `asyncCompile`, and `audio` in `GraciaContextDesc`. Check for null:
  `gracia_context_create` returns null on an incomplete device, and `gracia_renderer_create`
  returns null if a Vulkan profiler or capture tool (such as RenderDoc or Nsight) is attached.
- **No MSAA for splats:** Gaussian splats are antialiased on their own and need no antialiasing in any form. Keep `sampleCount` at `1` on splat targets unless regular scene geometry requires MSAA.
- **Dynamic rendering:** Leave `GraciaRenderPass::renderPass` null for `vkCmdBeginRendering`; pass
  a real `VkRenderPass` and `subpass` only when your frame uses a render pass.
- **Threading and teardown:** Call all functions of one context and its objects from one thread at
  a time (`gracia_audio_read` alone runs concurrently on your audio thread). On shutdown:
  `vkDeviceWaitIdle` -> destroy `DrawCalls` -> destroy renderers and depth resolvers -> destroy
  scenes -> destroy `Context` -> destroy `VkDevice`.

## 3. Playback, draw, and lifetime rules

1. **Client owns the clock:** The SDK never steps time. Call `setTime()` and `pump()` once on
   every frame, even while paused (`pump()` drives network and decode).
2. **Park time on buffer or scrub:** Step playhead by `dt` only while the player plays, does not
   scrub, and does not buffer (derive buffer state from `pump()`, not draw calls alone).
   Hold scrub state for the entire drag (`ImGui::IsItemActive()` with
   `ImGuiSliderFlags_NoRoundToFormat`), and apply `setTime()` immediately inside `seek()`.
3. **Draw when `buffering` is true:** Always execute draw calls when
   `!draws.color.empty() && bool(draws.color[0])`
   (C: `draws.color.viewCount > 0 && draws.color.views[0] != NULL`), even when `draws.buffering` is
   true. The SDK retains the last decoded frame; a skipped draw flashes black. Gate HUD spinners on
   `buffering`, not the draw.
4. **Frame ring and barriers:** Keep at most 3 frames in flight. Hold each slot's `DrawCalls` until
   its fence signals. On Vulkan, pass `{0}` for `GraciaCommandBuffer` in `render()` (the SDK submits
   compute on graphics queue 0) and record a compute/transfer-to-graphics barrier before
   `drawCall.execute(rp)`. Always call `vkDeviceWaitIdle` before you replace a scene or renderer.
5. **Late metadata:** Streams and `.grv` files report `duration == 0` and an empty `bbox` until
   metadata lands. Do not gate on `duration > 0`; wait for `isSettled()`, then set playback range
   and reframe the camera. The renderer sizes its GPU splat capacity automatically.
6. **`.grv` viewpoints, portals, and flags:**
   - Read `status()` after `pump()` returns false (`OK`, `FAILED`, `UNSUPPORTED`).
   - On settle, read `viewpoint(DISPLAY | VR)`, `pivot()`, and `portalBBox()` (single-scene). On
     each frame of a portal scene, feed `portalFollow()` into `camera.follow(...)`.
   - Named controls: renderer `setFloat("opacity_threshold", float)`; scene
     `setFlag("sh3" | "mip" | "boundary", bool)`.

## 4. Stereo (OpenXR) and sound rules

- **OpenXR stereo:**
  1. Set `viewCount = 2` in `FrameDesc` (stereo eye buffers promote automatically on the first stereo
     frame).
  2. Call `render()` **once a frame** (not once an eye) so the 3-slot SDK ring never wraps early.
  3. Build asymmetric projections from `XrView::fov` and pass `XrPosef` as camera-to-world without
     inversion. Use `gracia::vrPlacement(viewpoint, head)` when a `.grv` defines `VIEWPOINT_VR`.
  4. Create the Vulkan instance and device with `xrCreateVulkanInstanceKHR` and
     `xrCreateVulkanDeviceKHR` (check both `XrResult` and `vulkanResult`), bind graphics queue 0,
     transition eye images from `UNDEFINED` to `COLOR_ATTACHMENT_OPTIMAL`, release swapchain images
     **after** queue submit, and continue to call `xrBeginFrame`, `xrEndFrame`, `setTime`, and
     `pump` even when `shouldRender` is false.
  5. Prefer an `*_SRGB` swapchain with aliased `*_UNORM` `VkImageView`s and
     `GRACIA_COLOR_FORMAT_RGBA8_UNORM` so pre-encoded sRGB splats do not double-encode.
- **Sound:** Set `GraciaContextDesc::audio.output` to `DEVICE` (default playback device),
  `HOST` (read mix on audio thread with `gracia_audio_read`), or `NONE` (default zero: fetches no
  sound). Set `setSpeed(moves ? speed : 0)` and `setListener(cameraToWorld)` (head midpoint in VR)
  every frame. Sound plays only at speeds `0.5` to `2.0`.

## 5. Looks broken, but is not

- **`gracia_renderer_create` returns null** -> Detach RenderDoc, Nsight, or Vulkan capture layers.
- **`VK_NO_PROTOTYPES` compile errors** -> Include `<vulkan/vulkan.h>` before `<gracia/SDK.h>`, or use `volk`.
- **`add_subdirectory` builds GLFW/ImGui/OpenXR** -> Set `GRACIA_BUILD_EXAMPLES OFF` first.
- **Black flashes or rewind stutter** -> Rules 2 and 3 (draw when `buffering` is true; hold full scrub drag).
- **3DGS splats flicker** -> Submit on graphics queue 0 only, and call `render()` once a frame.
- **Both VR eyes show the left image** -> Set `viewCount = 2` in `FrameDesc`.
- **VR colors look washed out** -> Use `*_SRGB` swapchain + `*_UNORM` views (section 4, item 5).
- **`.grv` plays no sound** -> Set `audio.output` to `DEVICE`/`HOST`, set `setSpeed` in `0.5..2.0`,
  and update `setListener` every frame.

## 6. Verify a change

```sh
cmake -S . -B build
cmake --build build --config Release --target desktop_viewer
build/bin/Release/desktop_viewer.exe scene.mint     # Linux: build/bin/desktop_viewer
build/bin/Release/desktop_viewer.exe scene.grv
bun run build:windows                               # package prebuilt/windows.zip on Windows
```

Test scrub rewind, end-of-clip loop, `a.mint b.sog` (mix), `a.mint b.mint --split`, and `.grv`
sound pause/scrub/speed/spatialization. For `xr_viewer`, build target `xr_viewer` and test with a
headset or Meta XR Simulator (close one eye at a time to verify stereo). Note: `xr_viewer` exits
immediately if no OpenXR runtime is installed, and waits 10 s if a runtime has no headset. For
Android, run `bun run run:android scene.grv` and check `adb logcat -s gracia-viewer`.
