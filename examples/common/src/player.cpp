#include <gracia_demo/player.hpp>

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <system_error>

GraciaRendererSplatsPass makeSplatsPass(GraciaColorFormat color,
                                        GraciaStereoMode stereo) {
  GraciaRendererSplatsPass p{};
  p.colorFormat = color;
  p.depth.format = GRACIA_DEPTH_FORMAT_UNDEFINED;  // color only
  p.sampleCount = 1;
  p.stereo = stereo;
  return p;
}

bool SplatsPlayer::initSdk(const gvk::Gpu& gpu,
                           const std::filesystem::path& cacheDir) {
  std::error_code ec;
  std::filesystem::create_directories(cacheDir, ec);
  cacheDir_ = cacheDir;

  GraciaContextDesc desc{};
  desc.getInstanceProcAddr = vkGetInstanceProcAddr;
  desc.instance = gpu.instance;
  desc.physicalDevice = gpu.physicalDevice;
  desc.device = gpu.device;
  desc.graphicsQueueFamilyIndex = gpu.queues.graphics;
  desc.computeQueueFamilyIndex = gpu.queues.compute;
  desc.transferQueueFamilyIndex = gpu.queues.transfer;
  // The SDK plays the sound of each .grv on the default playback device.
  desc.audio.output = GRACIA_AUDIO_OUTPUT_DEVICE;

  sdk_ = std::make_unique<gracia::Context>(desc, cacheDir);
  if (!*sdk_) {
    lastError_ = "SDK context creation failed";
    sdk_.reset();
    return false;
  }
  return true;
}

bool SplatsPlayer::loadScenes(const std::vector<std::filesystem::path>& paths) {
  lastError_.clear();
  if (!sdk_) {
    lastError_ = "SDK not initialized";
    return false;
  }
  if (paths.empty()) return false;

  // Build every scene before tearing down, so a bad file leaves the current one.
  std::vector<std::unique_ptr<Scene>> scenes;
  for (const auto& p : paths) {
    auto s = Scene::create(*sdk_, p);
    if (!s) {
      lastError_ = "failed to load " + p.filename().string();
      return false;
    }
    scenes.push_back(std::move(s));
  }
  install(std::move(scenes));
  return true;
}

bool SplatsPlayer::loadStream(const std::string& url, const std::string& token) {
  lastError_.clear();
  if (!sdk_) {
    lastError_ = "SDK not initialized";
    return false;
  }
  auto s = Scene::createStream(*sdk_, url, token);
  if (!s) {
    lastError_ = "failed to open stream";
    return false;
  }
  std::vector<std::unique_ptr<Scene>> scenes;
  scenes.push_back(std::move(s));
  install(std::move(scenes));
  return true;
}

void SplatsPlayer::install(std::vector<std::unique_ptr<Scene>> scenes) {
  group_ = std::make_unique<SceneGroup>(std::move(scenes));
  playhead_ = 0;
  isPlaying_ = true;
  renderBuffering_ = false;
  isScrubbing_ = false;
  isReady_ = group_->isSettled();
  appliedSettle_ = group_->isSettled();
  settledPending_ = false;
  group_->setVolume(volume_);
  if (group_->duration() > 0) group_->setPlaybackRange(0, group_->duration());
}

size_t SplatsPlayer::clearCache() {
  std::error_code ec;
  size_t removed = 0;
  for (const auto& entry : std::filesystem::directory_iterator(cacheDir_, ec)) {
    std::error_code one;
    const auto n = std::filesystem::remove_all(entry.path(), one);
    if (!one) removed += (size_t)n;
  }
  return removed;
}

void SplatsPlayer::reset() {
  group_.reset();
  sdk_.reset();
}

void SplatsPlayer::setPlaybackSpeed(double s) {
  playbackSpeed_ = std::clamp(s, 0.0, 8.0);
}

void SplatsPlayer::seek(double t) {
  if (!group_ || group_->duration() <= 0) return;
  const double end = std::max(0.0, group_->duration() - 0.001);
  playhead_ = std::min(std::max(0.0, t), end);
  // Apply now: a viewer's UI runs after advance(), so a deferred seek renders a
  // frame stale.
  group_->setTime(playhead_);
}

void SplatsPlayer::advance(float dt) {
  if (!group_) return;
  if (group_->hasDynamic()) {
    // Client owns the clock: dt only, parked while scrubbing or buffering.
    const bool moves =
        isPlaying_ && !isScrubbing_ && !isBuffering() && group_->duration() > 0;
    if (moves) {
      playhead_ += dt * playbackSpeed_;
      if (playhead_ >= group_->duration()) playhead_ = 0;
    }
    group_->setTime(playhead_);
    // The sound follows the clock: it stops while the clock parks.
    group_->setSpeed(moves ? playbackSpeed_ : 0.0);
  }
  // isReady_ comes from pump(), not the draw calls: a viewer that skips a frame
  // would never report it and an async load or stream deadlocks. AGENTS.md rule 4.
  isReady_ = group_->pump();

  if (!appliedSettle_ && group_->isSettled()) {
    appliedSettle_ = true;
    settledPending_ = true;
    if (group_->duration() > 0) group_->setPlaybackRange(0, group_->duration());
  }
}

bool SplatsPlayer::consumeSettled() {
  const bool s = settledPending_;
  settledPending_ = false;
  return s;
}

std::string SplatsPlayer::sceneName(size_t i) const {
  return (group_ && i < group_->size()) ? group_->scenes()[i]->name : std::string();
}

void SplatsPlayer::setFlag(const std::string& key, bool value) {
  if (group_) group_->setFlag(key, value);
}

void SplatsPlayer::setListener(const glm::mat4& cameraToWorld) {
  if (sdk_) sdk_->setListener(glm::value_ptr(cameraToWorld));
}

void SplatsPlayer::setVolume(float v) {
  volume_ = std::clamp(v, 0.0f, 1.0f);
  if (group_) group_->setVolume(volume_);
}

std::string SplatsPlayer::sceneProblem() const {
  // A status is only valid after pump() gives false: pump() reads the head.
  if (!group_ || isReady_) return {};
  for (const auto& s : group_->scenes()) {
    switch (s->sdk.status()) {
      case GRACIA_SCENE_STATUS_FAILED: return s->name + " does not play";
      case GRACIA_SCENE_STATUS_UNSUPPORTED: return s->name + " needs a newer SDK";
      default: break;
    }
  }
  return {};
}
