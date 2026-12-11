# android_viewer

An Android Vulkan viewer for Gracia scenes built with `android_native_app_glue` inside a
`NativeActivity` (no Java, no Gradle, no JDK). It runs full screen on phones and in a 2D panel on
headsets, with screen-awake enabled (`AWINDOW_FLAG_KEEP_SCREEN_ON`).

## Features

- **Static and video:** `.ply`, `.sog`, and `.guf` static splats plus `.mint` and `.grv` video from
  local files or HTTP(S) streams. Local head-hashed `.grv` files load `<file>.head` automatically.
- **Transport bar and errors:** floating Dear ImGui bottom bar for video (play/pause, buffering
  spinner, continuous seek slider, time readout) and a top error banner for load or status errors.
- **Touch camera and portals:** orbit, pan, and pinch zoom with inertia (plus mouse/trackpad scroll
  zoom). Single `.grv` scenes frame on `portalBBox`, start at `DISPLAY` viewpoint, orbit about
  `pivot`, and apply `portalFollow`.
- **Sound:** plays `.grv` audio on the default playback device with the listener at the camera;
  stops audio while paused, buffered, scrubbed, or when the app loses its window.
- **Pure native APK:** `bun run run:android` compiles `libandroid_viewer.so`, packages it with
  `libgracia_sdk.so`, signs with APK Signature Scheme v2, installs, pushes local scenes (and any
  sidecar `<file>.head`), and launches the activity.

## Shared code

Vulkan setup, frame ring, camera, scenes, and playback clock come from
[`examples/common`](../common/) (`gracia_demo_common`). This example adds the `ANativeWindow`
surface/swapchain, `NativeActivity` lifecycle, touch/scroll input, and ImGui overlay. See
[`../../AGENTS.md`](../../AGENTS.md) for all playback rules.

## Prerequisites

- Android SDK (`platform-tools` / `adb`, `build-tools` / `aapt2` and `zipalign`, a platform
  `android.jar`) and NDK r27 or newer (API 32+, `arm64-v8a`)
- CMake 3.21 or newer and [Bun](https://bun.sh) for `scripts/run-android.js`
- An Android 12L (API 32) or newer device with Vulkan 1.3

## Build and run

From the SDK root:

```sh
bun run run:android scene.grv
bun run run:android https://example.com/scene.grv
bun run run:android --build-only
```

With multiple attached devices, `run:android` prompts you to choose one, or set `ANDROID_SERIAL`:

```sh
ANDROID_SERIAL=<serial> bun run run:android scene.grv
```

`run:android` writes `build/android/android-viewer.apk`, installs it, pushes local files (and
`<file>.head` sidecars) to `/sdcard/Android/data/com.gracia.android_viewer/files/`, writes
`switches.txt`, sets up `adb reverse` automatically for `localhost` / `127.0.0.1` URLs, and starts
the activity. Read logs with:

```sh
adb logcat -s gracia-viewer
```

### Build with CMake alone

To build `libandroid_viewer.so` and `libgracia_sdk.so` for your own APK or Gradle project:

```sh
cmake -S . -B build/android \
  -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=32 \
  -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build/android --target android_viewer
```

Both `libandroid_viewer.so` and `libgracia_sdk.so` land in `build/android/lib/arm64-v8a/`.

### Options (`switches.txt`)

Each non-empty line in `switches.txt` inside the app files folder is one argument:

| Option | Effect |
| --- | --- |
| `<file>` | Open one or more local `.ply`, `.sog`, `.guf`, `.mint`, or `.grv` files |
| `<url>` or `--stream <url>` | Open an HTTP(S) stream (MINT with `--token` or `.mint` path; otherwise `.grv`) |
| `--token <t>` | Token for a Gracia MINT stream |
| `--head <file>` | Head file for a head-hashed `.grv` stream |
| `--seek <s>` | Start video at `s` seconds |
| `--zoom <f>` | Initial camera zoom factor |

### Touch controls

| Input | Action |
| --- | --- |
| Seek bar drag | Continuous video seek |
| Play / Pause button or tap | Toggle play / pause |
| One-finger drag | Orbit |
| Two-finger drag | Pan |
| Pinch / scroll wheel | Zoom |
| Double tap | Reset camera to start view |

## Layout

```text
CMakeLists.txt       Builds libandroid_viewer.so and copies libgracia_sdk.so
AndroidManifest.xml  NativeActivity manifest (no Java code, Vulkan 1.3, landscape)
src/
  main.cpp           android_main, logcat redirect, switches.txt, touch/scroll input, loop
  vk_context.*       Android Vulkan instance, device, ANativeWindow swapchain
  android_viewer.*   Mono splats renderer, camera framing, portal follow, late-metadata settle
  overlay.*          Dear ImGui transport bar and error banner
```
