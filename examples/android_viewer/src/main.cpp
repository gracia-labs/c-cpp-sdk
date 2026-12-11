#include "android_viewer.hpp"
#include "overlay.hpp"
#include "vk_context.hpp"

#include <android/configuration.h>
#include <android/log.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

using Clock = std::chrono::steady_clock;

constexpr const char* kTag = "gracia-viewer";
// A press that moves less and lifts sooner is a tap.
constexpr float kTapPixels = 24.0f;
constexpr auto kTapTime = std::chrono::milliseconds(250);
constexpr auto kDoubleTap = std::chrono::milliseconds(350);

// Redirect stdout and stderr to logcat: a NativeActivity has no terminal.
void logOutput() {
  static int ends[2];
  if (pipe(ends) != 0) return;
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  std::setvbuf(stderr, nullptr, _IONBF, 0);
  dup2(ends[1], STDOUT_FILENO);
  dup2(ends[1], STDERR_FILENO);
  std::thread([] {
    char line[1024];
    FILE* in = fdopen(ends[0], "r");
    while (in && std::fgets(line, sizeof line, in))
      __android_log_write(ANDROID_LOG_INFO, kTag, line);
  }).detach();
}

struct Options {
  std::vector<fs::path> scenes;
  std::string stream, token;
  fs::path head;
  float zoom = 1.0f;
  double seek = -1.0;
};

bool isUrl(const std::string& s) {
  return s.rfind("http://", 0) == 0 || s.rfind("https://", 0) == 0;
}

// Each non-empty line of switches.txt in the app files folder is one argument.
Options parseSwitches(const fs::path& folder) {
  std::vector<std::string> args;
  std::ifstream in(folder / "switches.txt");
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) args.push_back(line);
  }
  Options o;
  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    if (a == "--stream" && i + 1 < args.size()) o.stream = args[++i];
    else if (a == "--token" && i + 1 < args.size()) o.token = args[++i];
    else if (a == "--head" && i + 1 < args.size()) o.head = args[++i];
    else if (a == "--zoom" && i + 1 < args.size()) o.zoom = (float)std::atof(args[++i].c_str());
    else if (a == "--seek" && i + 1 < args.size()) o.seek = std::atof(args[++i].c_str());
    else if (isUrl(a)) o.stream = a;
    else if (a[0] != '-') o.scenes.emplace_back(a);
  }
  return o;
}

glm::vec2 fingerOf(const AInputEvent* e, size_t index) {
  return {AMotionEvent_getX(e, index), AMotionEvent_getY(e, index)};
}

// One finger orbits; two fingers pan by their midpoint and zoom by their spread.
struct Touch {
  float distance = 0.0f;
  glm::vec2 down{0.0f};
  Clock::time_point downAt{}, lastTap{};
  bool tap = false;
};

struct App {
  android_app* android = nullptr;
  AndroidVulkanContext ctx;
  AndroidOverlay overlay;
  std::unique_ptr<AndroidViewer> viewer;
  Touch touch;
  Clock::time_point lastTick = Clock::now();
  float pendingZoom = 1.0f;
  double pendingSeek = -1.0;
  bool started = false;

  // Device, SDK context and scenes outlive window detach/attach cycles.
  bool start() {
    if (started) return true;
    const fs::path files = android->activity->externalDataPath;
    const fs::path own = android->activity->internalDataPath;
    fs::create_directories(files);
    fs::current_path(files);

    if (!ctx.init("Gracia Android Viewer")) return false;
    overlay.init(ctx, AConfiguration_getDensity(android->config));
    viewer = std::make_unique<AndroidViewer>(ctx);
    if (!viewer->init(own / "vulkan_cache")) {
      std::fprintf(stderr, "SDK init failed: %s\n", viewer->player().lastError().c_str());
      viewer.reset();
      overlay.shutdown(ctx);
      ctx.shutdown();
      return false;
    }

    loadInitial(parseSwitches(files));
    started = true;
    return true;
  }

  void loadInitial(const Options& opts) {
    if (!opts.scenes.empty()) {
      if (!viewer->loadScenes(opts.scenes))
        std::fprintf(stderr, "Load failed: %s\n", viewer->player().lastError().c_str());
    } else if (!opts.stream.empty()) {
      const auto head = opts.head.empty() ? std::vector<uint8_t>{} : readHeadFile(opts.head);
      if (!viewer->loadStream(opts.stream, opts.token, head))
        std::fprintf(stderr, "Stream failed: %s\n", viewer->player().lastError().c_str());
    } else {
      std::fprintf(stderr, "No scene configured: bun run run:android FILE_OR_URL\n");
    }
    pendingZoom = opts.zoom;
    pendingSeek = opts.seek;
    applyPendingOptions();
  }

  void applyPendingOptions() {
    if (pendingZoom != 1.0f && viewer->camera().isFramed()) {
      viewer->camera().zoom(pendingZoom);
      pendingZoom = 1.0f;
    }
    if (pendingSeek >= 0.0 && viewer->player().duration() > 0.0) {
      viewer->player().seek(pendingSeek);
      pendingSeek = -1.0;
    }
  }

  void attach(ANativeWindow* window) {
    if (!ctx.attach(window)) return;
    overlay.attach(window, ctx);
    lastTick = Clock::now();
  }

  void detach() {
    if (viewer) viewer->pauseAudio();
    overlay.detach(ctx);
    ctx.detach();
  }

  bool active() const { return started && ctx.hasSwapchain(); }

  void frame() {
    const auto now = Clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - lastTick).count(), 0.0f, 0.1f);
    lastTick = now;

    if (viewer->advance(dt)) applyPendingOptions();
    // UI runs after advance() and before prepare() so a seek draws at once.
    overlay.draw(viewer->player());

    auto frame = ctx.beginFrame();
    if (!frame) return;
    viewer->prepare(*frame);
    ctx.render(*frame, [&](VkCommandBuffer cmd) {
      viewer->record(*frame, cmd);
      overlay.record(cmd);
    });
    ctx.endFrame(*frame);
  }

  void stop() {
    detach();
    viewer.reset();
    overlay.shutdown(ctx);
    ctx.shutdown();
    started = false;
  }

  void touched(const AInputEvent* e) {
    const int32_t action = AMotionEvent_getAction(e);
    switch (action & AMOTION_EVENT_ACTION_MASK) {
      case AMOTION_EVENT_ACTION_DOWN: return pressed(fingerOf(e, 0));
      case AMOTION_EVENT_ACTION_POINTER_DOWN: return paired(e);
      case AMOTION_EVENT_ACTION_MOVE: return moved(e);
      case AMOTION_EVENT_ACTION_POINTER_UP: {
        const size_t up = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
                          AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
        viewer->input().pointerUp();
        return viewer->input().pointerDown(fingerOf(e, up == 0 ? 1 : 0), false, false);
      }
      case AMOTION_EVENT_ACTION_UP: return lifted(true);
      case AMOTION_EVENT_ACTION_CANCEL: return lifted(false);
      case AMOTION_EVENT_ACTION_SCROLL:
        return viewer->input().scroll(
            AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_VSCROLL, 0), false);
    }
  }

  void pressed(glm::vec2 at) {
    touch.down = at;
    touch.downAt = Clock::now();
    touch.tap = true;
    viewer->input().pointerDown(at, false, false);
  }

  void paired(const AInputEvent* e) {
    const glm::vec2 a = fingerOf(e, 0), b = fingerOf(e, 1);
    touch.distance = glm::distance(a, b);
    touch.tap = false;
    viewer->input().pointerUp();
    viewer->input().pointerDown((a + b) * 0.5f, true, false);
  }

  void moved(const AInputEvent* e) {
    if (AMotionEvent_getPointerCount(e) < 2) {
      if (glm::distance(fingerOf(e, 0), touch.down) > kTapPixels) touch.tap = false;
      return viewer->input().pointerDragged(fingerOf(e, 0));
    }
    const glm::vec2 a = fingerOf(e, 0), b = fingerOf(e, 1);
    const float distance = glm::distance(a, b);
    viewer->input().pointerDragged((a + b) * 0.5f);
    if (touch.distance > 0.0f && distance > 0.0f)
      viewer->camera().zoom(distance / touch.distance);
    touch.distance = distance;
  }

  // A tap toggles playback; a double tap resets the camera and restores playback.
  void lifted(bool up) {
    viewer->input().pointerUp();
    const auto now = Clock::now();
    if (!up || !touch.tap || now - touch.downAt > kTapTime) return;
    viewer->player().togglePlay();
    const bool second = now - touch.lastTap < kDoubleTap;
    if (second) viewer->camera().reset();
    touch.lastTap = second ? Clock::time_point{} : now;
  }
};

void onCommand(android_app* android, int32_t command) {
  auto& app = *static_cast<App*>(android->userData);
  if (command == APP_CMD_INIT_WINDOW && android->window && app.start())
    app.attach(android->window);
  if (command == APP_CMD_TERM_WINDOW) app.detach();
}

int32_t onInput(android_app* android, AInputEvent* event) {
  auto& app = *static_cast<App*>(android->userData);
  if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION || !app.viewer) return 0;
  if (app.overlay.handleInput(event)) return 1;
  app.touched(event);
  return 1;
}

}  // namespace

void android_main(android_app* android) {
  logOutput();
  App app{.android = android};
  android->userData = &app;
  android->onAppCmd = onCommand;
  android->onInputEvent = onInput;
  ANativeActivity_setWindowFlags(android->activity, AWINDOW_FLAG_KEEP_SCREEN_ON, 0);

  while (!android->destroyRequested) {
    android_poll_source* source = nullptr;
    if (ALooper_pollOnce(app.active() ? 0 : -1, nullptr, nullptr,
                         reinterpret_cast<void**>(&source)) >= 0 &&
        source) {
      source->process(android, source);
    }
    if (app.active() && !android->destroyRequested) app.frame();
  }
  app.stop();
}
