#include "xr_viewer.hpp"

#include <glm/gtc/type_ptr.hpp>

#include "xr_math.hpp"

#include <algorithm>
#include <cstdio>

namespace {

// The scene is scaled to a small radius a couple of metres away. A depth
// attachment would need compareOp GREATER and a 0.0 clear (reverse-Z).
constexpr float kNearZ = 1e-5f;
constexpr float kFarZ = 1e2f;

}  // namespace

bool XrViewer::load(const XrContext& xr,
                    const std::vector<std::filesystem::path>& scenes,
                    const std::string& streamUrl, const std::string& token) {
  color_ = xr.colorFormat();
  const bool ok = scenes.empty() ? player_.loadStream(streamUrl, token)
                                 : player_.loadScenes(scenes);
  if (!ok) return false;
  for (auto& f : frames_) f = {};
  renderer_ = gracia::Renderer(*player_.sdk());
  checkedStereo_ = false;
  return bool(renderer_);
}

void XrViewer::shutdown() {
  for (auto& f : frames_) f = {};
  renderer_ = {};
  player_.reset();
}

void XrViewer::advance(float dt) {
  player_.advance(dt);
  // Late metadata: place the scene again on the real bounds.
  if (player_.consumeSettled()) placed_ = false;
  if (const std::string problem = player_.sceneProblem();
      !problem.empty() && !reportedProblem_) {
    std::fprintf(stderr, "%s\n", problem.c_str());
    reportedProblem_ = true;
  }
}

void XrViewer::placeScene(float scaleMeters, float distanceMeters,
                          float heightMeters) {
  scale_ = scaleMeters;
  distance_ = distanceMeters;
  height_ = heightMeters;
  placed_ = false;
}

void XrViewer::place(const glm::mat4& head) {
  SceneGroup* group = player_.group();
  if (placed_ || !group) return;
  const BBox box = group->boundingBox();
  if (!box.valid()) return;  // a stream has no box until its metadata lands
  const auto viewpoint = group->viewpoint(GRACIA_VIEWPOINT_VR);
  group->setTransform(viewpoint ? placeAtViewpoint(*viewpoint, head) : placeSceneForXr(box, scale_, distance_, height_));
  placed_ = true;
}

void XrViewer::prepare(const XrFrameCtx& f) {
  auto& draws = frames_[f.slot];
  draws = {};
  SceneGroup* group = player_.group();
  if (!player_.hasScenes() || !renderer_) return;
  const glm::mat4 head = xrHead(f.views[0].pose, f.views[1].pose);
  place(head);
  player_.setListener(head);

  std::array<GraciaEyeView, 2> eyes {};
  for (int i = 0; i < 2; ++i) {
    const glm::mat4 proj = xrProjection(f.views[i].fov, kNearZ, kFarZ);
    const glm::mat4 cam = xrPose(f.views[i].pose);  // camera-to-world; the SDK inverts it
    std::copy_n(glm::value_ptr(proj), 16, eyes[i].projection);
    std::copy_n(glm::value_ptr(cam), 16, eyes[i].cameraToWorld);
  }

  std::vector<gracia::Scene*> objs;
  objs.reserve(group->size());
  for (const auto& s : group->scenes()) objs.push_back(&s->sdk);

  // One call for both eyes: per eye would burn two of the SDK's three ring slots.
  draws = renderer_.render({
    .scenes = objs,
    .views = eyes,
    .viewCount = 2,
    .targetWidth = f.eyeExtent.width,
    .targetHeight = f.eyeExtent.height,
    .splatsPass = makeSplatsPass(color_, GRACIA_STEREO_MODE_MULTIPASS),
  });

  player_.setBuffering(draws.buffering);

  // One view back means stereo is off: a stable mono picture, and no error.
  if (!checkedStereo_ && !draws.color.empty()) {
    checkedStereo_ = true;
    if (draws.color.size() < XrContext::kEyes)
      std::fprintf(stderr,
                   "WARNING: the SDK returned %u view(s), not 2. Stereo is off; "
                   "check viewCount == 2 in FrameDesc.\n",
                   draws.color.size());
  }
}

void XrViewer::record(uint32_t slot, uint32_t eye, VkCommandBuffer cmd) {
  auto& draws = frames_[slot];
  // Draw while buffering too: the SDK holds the last decoded frame.
  if (eye >= draws.color.size() || !draws.color[eye]) return;

  // renderPass stays null: the SDK then records with dynamic rendering.
  GraciaRenderPass rp{};
  rp.commandBuffer = cmd;
  draws.color[eye].execute(rp);
}
