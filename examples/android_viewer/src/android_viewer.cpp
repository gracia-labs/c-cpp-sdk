#include "android_viewer.hpp"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cstdio>

bool AndroidViewer::init(const std::filesystem::path& cacheDir) {
  if (!player_.initSdk(ctx_.gpu(), cacheDir)) return false;
  renderer_ = gracia::Renderer(*player_.sdk());
  return bool(renderer_);
}

bool AndroidViewer::loadScenes(const std::vector<std::filesystem::path>& paths) {
  ctx_.waitIdle();
  if (!player_.loadScenes(paths)) return false;
  return afterLoad();
}

bool AndroidViewer::loadStream(const std::string& url, const std::string& token) {
  ctx_.waitIdle();
  if (!player_.loadStream(url, token)) return false;
  return afterLoad();
}

bool AndroidViewer::afterLoad() {
  reportedProblem_ = false;
  for (auto& f : frames_) f = {};
  renderer_.releaseMemory();
  reframe();
  return true;
}

void AndroidViewer::shutdown() {
  ctx_.waitIdle();
  for (auto& f : frames_) f = {};
  renderer_ = {};
  player_.reset();
}

// Frames the box about the pivot of a .grv, then starts at its display viewpoint.
void AndroidViewer::reframe() {
  SceneGroup* group = player_.group();
  if (!group) return;
  const BBox full = group->boundingBox();
  const auto pivot = group->pivot();
  const auto portalBox = group->portalBBox();
  const BBox adaptive = group->adaptiveBBox();
  const BBox subject = portalBox ? *portalBox : (adaptive.valid() ? adaptive : full);
  camera_.setBBox(full, subject, pivot, true);
  const auto viewpoint = group->viewpoint(GRACIA_VIEWPOINT_DISPLAY);
  if (!viewpoint) return;
  const float* p = viewpoint->position;
  const float* q = viewpoint->rotation;  // {x, y, z, w}
  camera_.place(glm::vec3(p[0], p[1], p[2]), glm::quat(q[3], q[0], q[1], q[2]));
}

bool AndroidViewer::advance(float dt) {
  player_.advance(dt);
  const bool settled = player_.consumeSettled();
  if (settled) {
    reframe();
    std::printf("Settled: %u splats, %.2f s\n", player_.splatsCount(), player_.duration());
  }
  if (const std::string problem = player_.sceneProblem();
      !problem.empty() && !reportedProblem_) {
    std::fprintf(stderr, "%s\n", problem.c_str());
    reportedProblem_ = true;
  }
  camera_.update(dt);
  return settled;
}

void AndroidViewer::prepare(const Frame& frame) {
  auto& draws = frames_[frame.slot];
  draws = {};
  SceneGroup* group = player_.group();
  if (!player_.hasScenes() || !camera_.isFramed() || !renderer_) return;

  const float aspect = (float)frame.extent.width / (float)frame.extent.height;
  const RenderView view = camera_.renderView(aspect, (float)frame.extent.height);
  player_.setListener(view.cameraToWorld);

  std::vector<gracia::Scene*> objs;
  objs.reserve(group->size());
  for (const auto& s : group->scenes()) objs.push_back(&s->sdk);

  GraciaEyeView eye {};
  std::copy_n(glm::value_ptr(view.projection), 16, eye.projection);
  std::copy_n(glm::value_ptr(view.cameraToWorld), 16, eye.cameraToWorld);

  draws = renderer_.render({
    .scenes = objs,
    .views = {eye},
    .viewCount = 1,
    .targetWidth = frame.extent.width,
    .targetHeight = frame.extent.height,
    .splatsPass = makeSplatsPass(ctx_.graciaColorFormat(), GRACIA_STEREO_MODE_MULTIPASS),
  });

  if (const auto follow = group->portalFollow()) camera_.follow(*follow);
  player_.setBuffering(draws.buffering);
}

void AndroidViewer::record(const Frame& frame, VkCommandBuffer cmd) {
  auto& draws = frames_[frame.slot];
  // Draw while buffering too: the SDK holds the last decoded frame.
  if (draws.color.empty() || !draws.color[0]) return;
  GraciaRenderPass rp{};
  rp.commandBuffer = cmd;
  draws.color[0].execute(rp);
}

void AndroidViewer::pauseAudio() {
  if (SceneGroup* group = player_.group()) group->setSpeed(0.0);
}
