# Gracia C/C++ SDK — Migration Guide (`main` to v1)

This guide updates C99 (`gracia/SDK.h`) and C++20 (`gracia/SDK.hpp`) applications from `main` to
v1. No legacy compatibility shims remain.

## 1. C API Symbol Map (`gracia/SDK.h`)

| `main` symbol or call | v1 replacement |
| --- | --- |
| `GraciaStaticSplats`, `GraciaVideoDesc`, `GraciaVideoStream`, `GraciaSplatsObject`, `GraciaContentType` | `GraciaScene` (unified handle for 3DGS and 4DGS) |
| `gracia_static_splats_create`, `gracia_video_stream_create*` | `gracia_scene_open_ply_file`, `gracia_scene_open_sog_file`, `gracia_scene_open_guf_file`, `gracia_scene_open_mint_file`, `gracia_scene_open_mint_stream`, `gracia_scene_open_mint_api`, `gracia_scene_open_grv_file`, `gracia_scene_open_grv_stream` |
| `gracia_static_splats_destroy`, `gracia_video_stream_destroy`, `gracia_video_desc_*` | `gracia_scene_destroy` |
| `GraciaSplatsObject::isVideo` | `gracia_scene_is_dynamic(scene)` |
| `gracia_video_stream_is_settled` | `gracia_scene_is_settled(scene)` |
| `gracia_video_stream_ready` | `gracia_scene_pump(scene)` |
| `GraciaVideoStatus` (`GRACIA_VIDEO_STATUS_*`) | `GraciaSceneStatus` (`GRACIA_SCENE_STATUS_OK`, `FAILED`, `UNSUPPORTED`; an unplayable file reports `FAILED`) |
| `gracia_static_splats_count`, `gracia_video_stream_frame_splats_count` | `gracia_scene_splats_count(scene)` |
| `gracia_static_splats_*`, `gracia_video_stream_*` (bbox, transform, visibility, env SH, color grade, bbox mask, flag, playback, metadata) | `gracia_scene_*` (`bbox`, `adaptive_bbox`, `duration`, `viewpoint`, `pivot`, `boundary`, `portal_bbox`, `portal_follow`, `pump`, `set_time`, `set_playback_range`, `set_speed`, `set_volume`, `set_transform`, `set_visibility`, `set_env_sh`, `set_color_grade`, `set_bbox_mask`, `set_flag`) |
| `GraciaBBox::minmax[6]` | `GraciaBBox::min[3]` and `GraciaBBox::max[3]` |
| `GraciaContextDescriptor` + `gracia_context_create(desc, cacheDir)` | `GraciaContextDesc` (holds `cacheDir`) + `gracia_context_create(desc)` |
| `GraciaAudioDescriptor` | `GraciaAudioDesc` |
| `gracia_splats_renderer_create(ctx, maxSplatsCount, vr, legacyPipeline)` | `gracia_renderer_create(ctx, &desc)` (`GraciaRendererDesc`; capacity and stereo grow automatically) |
| `gracia_splats_renderer_destroy` | `gracia_renderer_destroy` (and `gracia_renderer_release_memory` to reclaim GPU buffers) |
| `gracia_splats_renderer_render(r, objects, count, proj, view, locomotion, w, h, vr, splatsPass, meshPass, cb)` | `gracia_renderer_render(r, &frame)` (`GraciaFrameDesc` with `GraciaEyeView views[2]`) |
| `gracia_splats_renderer_metal_tile_settings`, `set_flag`, `set_float` | `gracia_renderer_metal_tile_settings`, `gracia_renderer_set_flag`, `gracia_renderer_set_float` |
| `gracia_splats_renderer_set_pick_ndc`, `read_pick_result`, `read_visible_splats_count` | `gracia_renderer_request_pick`, `gracia_renderer_read_pick` (`GraciaPickResult`), `gracia_renderer_visible_splats_count` |
| `gracia_splats_renderer_read_splats(r, stream, fields, records, cap)` | `gracia_renderer_read_splats(r, &desc)` (`GraciaReadSplatsDesc`) |
| `gracia_depth_resolver_render(r, views, count, stereo, w, h, proj, colorFmt, depthFmt, lin, cb)` | `gracia_depth_resolver_render(r, &desc)` (`GraciaDepthResolveDesc`) |
| `gracia_camera_set_config(c, cfg)`, `gracia_camera_frame(c, s)`, `gracia_camera_input(c, d)` (by value) | Pointer parameters: `&cfg`, `&s`, `&d` |
| `GraciaRendererMotionPass`, `gracia_video_head_supported`, `gracia_video_mint_version_from_*` | Removed |

## 2. C++20 Wrapper Map (`gracia/SDK.hpp`)

| `main` type or method | v1 replacement |
| --- | --- |
| `gracia::StaticSplats`, `gracia::VideoDesc`, `gracia::VideoStream` | `gracia::Scene` (`openPlyFile`, `openSogFile`, `openGufFile`, `openMintFile`, `openMintStream`, `openMintApi`, `openGrvFile`, `openGrvStream`) |
| `VideoStream::ready()` | `Scene::pump()` |
| `gracia::SdkSplatsRenderer` | `gracia::Renderer` (`Renderer(ctx, desc)`, `render(FrameDesc)`, `releaseMemory()`, `readPick()`) |
| `gracia::SdkDepthResolver` | `gracia::DepthResolver` (`render(DepthResolveDesc)`) |
| `videoMintVersionFromFile`, `videoMintVersionFromHead`, `fillSplatsObjectHandles` | Removed |

## 3. Behavior Changes

1. **Asynchronous 3DGS load:** `.ply`, `.sog`, and `.guf` files decode on a worker thread. Call
   `gracia_scene_pump` (or `scene.pump()`) on every frame for both 3DGS and 4DGS until
   `isSettled()` flips true, then frame the camera.
2. **Automatic renderer sizing:** `gracia_renderer_create` takes no `maxSplatsCount` and no `vr`
   flag. The renderer grows its GPU splat buffers and promotes mono to stereo automatically. Do not
   rebuild the renderer when a scene settles; call `releaseMemory()` when you want to free GPU
   buffers between scenes while compiled pipelines stay warm.
3. **Visible splat count readback:** `gracia_renderer_visible_splats_count` always reads back
   without a renderer flag. `gracia_renderer_set_flag` stays in the ABI as a no-op reserved for
   future flags.
4. **No motion pass and no locomotion matrix:** `GraciaRendererMotionPass` and
   `locomotionTransform` are removed. Move scenes with `gracia_scene_set_transform`.
5. **CLI viewers:** `desktop_viewer`, `xr_viewer`, and `android_viewer` remove `--head` and use
   `--stream <url>` for `.grv` and `.mint` streams.

## 4. Before and After (C++20)

```cpp
// main
gracia::Context ctx(desc, cacheDir);
auto splats = gracia::StaticSplats::create(ctx, path, GRACIA_CONTENT_PLY);
gracia::SdkSplatsRenderer renderer(ctx, splats.count(), /*vr=*/false);
renderer.setFlag("splats_count_readback", true);
auto draws = renderer.render(objects, projections, views, nullptr, w, h, false, splatsPass);

// v1
gracia::Context ctx(desc, cacheDir);
auto scene = gracia::Scene::openPlyFile(ctx, path);
gracia::Renderer renderer(ctx);
// Each frame:
if (scene.pump() && scene.isSettled()) { /* frame once */ }
GraciaEyeView eye {};
std::copy_n(proj, 16, eye.projection);
std::copy_n(camToWorld, 16, eye.cameraToWorld);
std::array<gracia::Scene*, 1> scenes {&scene};
auto draws = renderer.render({
  .scenes = scenes,
  .views = {eye},
  .viewCount = 1,
  .targetWidth = w,
  .targetHeight = h,
  .splatsPass = splatsPass,
});
```

## 5. Verification Checklist

1. Confirm zero legacy symbols remain:
   `rg "GraciaStaticSplats|GraciaVideoStream|GraciaVideoDesc|GraciaSplatsObject|GraciaContentType|GraciaVideoStatus|GraciaContextDescriptor|GraciaAudioDescriptor|GraciaRendererMotionPass|gracia_splats_renderer_|gracia_static_splats_|gracia_video_|SdkSplatsRenderer|SdkDepthResolver|StaticSplats|VideoStream" src/`
2. Build your project with C++20 enabled and verify 3DGS settle, 4DGS playback, and shutdown order.
