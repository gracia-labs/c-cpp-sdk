# Gracia C/C++ SDK

Render Gaussian-splat scenes (3DGS and 4DGS) on your own **Vulkan** device
on Windows, Android, and Linux. The public surface is a C99 ABI (`gracia/SDK.h`) with a header-only
C++20 wrapper (`gracia/SDK.hpp`).

For coding agents that set up this SDK in an application, start with [`AGENTS.md`](AGENTS.md).
To upgrade from `main` to v1, read [`MIGRATION-v1.md`](MIGRATION-v1.md).

## Platforms

This SDK ships prebuilt binaries for **Windows x64**, **Android arm64-v8a**, and **Linux x86_64 and
aarch64**. [`CMakeLists.txt`](CMakeLists.txt) selects the archive for the target platform.
`desktop_viewer` and `xr_viewer` run on Windows and Linux; `android_viewer` runs on Android.

For other platforms, use the matching Gracia SDK:

| Platform | SDK |
| --- | --- |
| macOS, iOS, visionOS | [gracia-labs/apple-sdk](https://github.com/gracia-labs/apple-sdk) |
| Python | [gracia-labs/python-sdk](https://github.com/gracia-labs/python-sdk) |
| Unity | [gracia-labs/unity-sdk](https://github.com/gracia-labs/unity-sdk) |
| Web | [gracia-labs/web-sdk](https://github.com/gracia-labs/web-sdk) |

## Contents

```text
CMakeLists.txt                 Extracts the prebuilt SDK and exposes gracia::sdk
AGENTS.md                      Agent setup guide and player rules
artifacts/
  windows.zip                  Prebuilt SDK (include/, gracia_sdk.dll, gracia_sdk.lib)
  android.zip                  Prebuilt SDK (include/, libgracia_sdk.so, arm64-v8a)
  linux-x86_64.zip             Prebuilt SDK (include/, libgracia_sdk.so, x86_64)
  linux-aarch64.zip            Prebuilt SDK (include/, libgracia_sdk.so, aarch64)
cmake/CPM.cmake                CPM.cmake loader for vendored example archives
deps/                          Offline archives: Vulkan headers, GLM, volk, GLFW, OpenXR, Dear ImGui,
                               portable-file-dialogs
docker/linux.Dockerfile        Toolchain image for Linux example builds
examples/
  common/                      Shared viewer core (Vulkan setup, camera, scenes, playback clock)
  desktop_viewer/              Vulkan + Dear ImGui desktop scene viewer
  xr_viewer/                   OpenXR + Vulkan stereo headset viewer
  android_viewer/              Vulkan NativeActivity touch viewer for Android
package.json                   build:linux, build:windows, and run:android Bun commands
prebuilt/
  windows.zip                  Ready-to-run Windows x64 examples (desktop_viewer.exe, xr_viewer.exe)
  linux-x86_64.zip             Ready-to-run Linux examples (x86_64)
  linux-aarch64.zip            Ready-to-run Linux examples (aarch64)
scripts/
  build-linux.js               Builds prebuilt/linux-<cpu>.zip in Docker
  build-windows.js             Builds prebuilt/windows.zip on Windows
  run-android.js               Builds, signs, installs, and launches android_viewer
```

All SDK binaries and example dependencies ship in `artifacts/` and `deps/`, so example builds need
no network access.

## Prerequisites

- Windows 10/11 or Linux (`x86_64` / `aarch64`) with a Vulkan 1.3 GPU and current drivers
- CMake 3.21 or newer and a C++20 compiler (MSVC or `clang-cl` on Windows, GCC or Clang on Linux)
- No network access required: CPM resolves every example dependency from `deps/`

## Vulkan device requirements

Your application creates `VkInstance` and `VkDevice`. `gvk::DeviceRequest` in
[`examples/common/src/vk_common.cpp`](examples/common/src/vk_common.cpp) shows a complete setup.

- **Vulkan 1.3** instance and device, plus `VK_KHR_swapchain` for present. Enable
  `VK_KHR_dynamic_rendering` and `VK_KHR_synchronization2` if your code calls `KHR` entry points
  directly or targets Vulkan 1.2.
- **Features:** query `VkPhysicalDeviceFeatures2` chained with `Vulkan11Features`,
  `Vulkan12Features`, and `Vulkan13Features` through `vkGetPhysicalDeviceFeatures2`, and pass that
  same chain to `vkCreateDevice`.
- **Queues:** graphics family index `0` is mandatory and must also submit and present your frames.
  Transfer family can be dedicated or equal to graphics; compute family can be `~0u` (unused) or
  equal to graphics.

`gracia_context_create()` returns null on an incomplete device, and
`gracia_renderer_create()` returns null if a Vulkan frame capture or profiler layer is
attached.

## Legacy pipeline

Compute shaders use subgroup operations by default. When a GPU lacks required subgroup support, or
when you pass `legacyPipeline = true`, the renderer selects a fallback shader set without subgroup
operations. Output matches; splat preprocess runs roughly two times slower.

## Build toolchain of the artifacts

| | Windows | Android | Linux |
| --- | --- | --- | --- |
| Target | x64 | arm64-v8a | x86_64, aarch64 |
| Compiler | `clang-cl` (LLVM 23) | NDK r27d (27.3.13750724), Android clang 18 | GCC 13 (`gcc-toolset-13`), `manylinux_2_28` (x86_64) and `manylinux_2_34` (aarch64) |
| Minimum platform | Windows 10, Vulkan 1.3 | API level 32 (Android 12L) | glibc 2.28 (x86_64), glibc 2.34 (aarch64), Vulkan 1.3 |
| C++ runtime | C++20, static CRT (`/MT`) | C++20, static `libc++` (`c++_static`) | C++20, static `libstdc++` and `libgcc` |
| Build | Ninja, Release | Ninja, Release | Ninja, Release |

Your application can use any compiler or newer NDK: the binary exposes a pure C ABI (`SDK.h`) and
a header-only C++20 wrapper (`SDK.hpp`), with no C++ ABI across the boundary.

- **Windows:** static CRT (`/MT`), so no Visual C++ Redistributable is required.
- **Android:** static `libc++` (no `libc++_shared.so`) and `ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON`
  (16 KB page alignment). Links only `libc`, `libm`, `libdl`, and `liblog`.
- **Linux:** static `libstdc++` and `libgcc`, exports only `gracia_*` symbols, and needs only
  `libc`, `libm`, `libdl`, and `libpthread`. Check host glibc with `ldd --version` (2.28+ on
  x86_64, 2.34+ on aarch64).
- **Vulkan loader:** no binary links the Vulkan loader directly; the SDK resolves Vulkan at runtime.

## Integrate in your own CMake project

Set `GRACIA_BUILD_EXAMPLES` to `OFF` before `add_subdirectory` so your project links only
`gracia::sdk` (so CMake skips examples and CPM):

```cmake
set(GRACIA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory(path/to/c-cpp-sdk)   # defines gracia::sdk
target_link_libraries(my_app PRIVATE gracia::sdk Vulkan::Headers)
```

```cpp
#include <gracia/SDK.hpp>             // requires C++20; or #include <gracia/SDK.h> in C99+
```

- Provide `<vulkan/vulkan.h>` on your include path (`artifacts/*.zip` does not bundle Vulkan
  headers). `SDK.h` defines `VK_NO_PROTOTYPES` before `<vulkan/vulkan.h>`; if your app uses static
  Vulkan prototypes, include `<vulkan/vulkan.h>` before `SDK.h`.
- Copy the runtime library next to your executable:
  - **Windows:** add a `POST_BUILD` copy of `$<TARGET_FILE:gracia::sdk>` (`gracia_sdk.dll`).
  - **Linux:** set `INSTALL_RPATH "$ORIGIN"` and deploy `libgracia_sdk.so` next to your binary (or
    on `LD_LIBRARY_PATH`).
  - **Android:** configure with the NDK toolchain (`ANDROID_ABI=arm64-v8a`, `ANDROID_PLATFORM=32`,
    `ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON`) and place `libgracia_sdk.so` in `jniLibs/arm64-v8a/`.

## Build the examples

```sh
cmake -S . -B build
cmake --build build --config Release
```

The example targets copy `gracia_sdk.dll` (Windows) or `libgracia_sdk.so` (Linux) next to their
executables automatically.

## Prebuilt desktop archives

### Windows

`build:windows` builds `desktop_viewer.exe` and `xr_viewer.exe` on Windows with the static CRT
(`/MT`) and writes `prebuilt/windows.zip`:

```sh
bun run build:windows
```

- **Requires:** Windows, CMake 3.21+, Visual Studio (MSVC), and [Bun](https://bun.sh).
- **Output:** `prebuilt/windows.zip` with `gracia_sdk.dll`, `desktop_viewer.exe`, and
  `xr_viewer.exe`. No Visual C++ Redistributable is required. Extract the archive and start either
  executable from that directory.

### Linux (Docker)

`build:linux` builds `desktop_viewer` and `xr_viewer` in Docker and writes `prebuilt/linux-<cpu>.zip`
(`x86_64` by default):

```sh
bun run build:linux
bun run build:linux aarch64
```

- **Requires:** Docker and [Bun](https://bun.sh) (no local Linux compiler needed).
- **Output:** `prebuilt/linux-x86_64.zip` or `prebuilt/linux-aarch64.zip` with `libgracia_sdk.so`,
  `desktop_viewer`, and `xr_viewer`.
- Docker emulates non-native CPUs, so an `aarch64` build on an `x86_64` host is slow.
- Each binary statically links `libstdc++` and `libgcc` (glibc 2.28+ on x86_64; glibc 2.34+ / RHEL
  9+ on aarch64) and locates `libgracia_sdk.so` next to itself (`$ORIGIN`).
- **Desktop viewer:** X11 or Wayland session + Vulkan 1.3 driver (`File -> Open` uses `zenity` or
  `kdialog`; drag-and-drop works without them).
- **Headset viewer:** an OpenXR runtime with `XR_KHR_vulkan_enable2` (for example
  [Monado](https://monado.freedesktop.org/)).

## Examples

- [`desktop_viewer`](examples/desktop_viewer/) — Vulkan + Dear ImGui viewer for `.ply`, `.sog`,
  `.guf`, `.mint`, `.grv`, and HTTP(S) streams, with mix/split layouts, depth view, Orbit/Look
  camera, appearance sliders, and `.grv` audio.
- [`xr_viewer`](examples/xr_viewer/) — OpenXR + Vulkan stereo headset viewer with head tracking,
  `.grv` VR viewpoints, and spatial audio.
- [`android_viewer`](examples/android_viewer/) — pure-native Vulkan `NativeActivity` touch viewer
  for Android phones and headsets (no Java, no Gradle, no JDK).

Read [`AGENTS.md`](AGENTS.md) before you write your own player. It lists every clock, buffer,
lifetime, stereo, and sound rule.

## Demo content

Sample scenes: **https://docs.gracia.ai/demo-data**

Three ways to play a scene:

- **Local file:** pass a path argument or use `File -> Open` in `desktop_viewer`.
- **Direct URL:** pass `--stream <url>` (or a bare `<url>` in `android_viewer`). URLs that end
  with `.mint` open as MINT; all other URLs open as `.grv`.
- **Gracia stream:** pass `--stream <url> --token <t>` (opens as a Gracia MINT stream).

Demo 4DGS files are for demonstration and evaluation only, not redistribution or publication. See
[CONTENT-LICENSE](CONTENT-LICENSE). For custom 4DGS content, write to support@gracia.ai.

## Contribute

Bug fixes, new examples, platform fixes, and documentation changes are welcome.

- **MIT-licensed files (Part B of [LICENSE](LICENSE)):** issues and pull requests are welcome.
- **Prebuilt artifacts (Part A of [LICENSE](LICENSE)):** open issues with reproduction steps.

When you open a pull request, you agree that your contribution uses the MIT License (Part B of
[LICENSE](LICENSE)).
