#include "splat_viewer.hpp"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cstdint>

SplatViewer::~SplatViewer() {
  ctx_.waitIdle();
  for (auto& f : frames_) f.clear();
  renderers_.clear();
  player_.reset();
}

bool SplatViewer::loadScenes(const std::vector<std::filesystem::path>& paths,
                             SceneLayout layout) {
  ctx_.waitIdle();
  if (!player_.loadScenes(paths)) return false;
  return afterLoad(layout);
}

bool SplatViewer::loadStream(const std::string& url, const std::string& token) {
  ctx_.waitIdle();
  if (!player_.loadStream(url, token)) return false;
  return afterLoad(SceneLayout::Mix);
}

bool SplatViewer::afterLoad(SceneLayout layout) {
  const size_t count = player_.sceneCount();
  layout_ = count > 1 ? layout : SceneLayout::Mix;
  if (!rebuildRenderers()) {
    player_.reset();
    return false;
  }
  appearance_.assign(count, SceneAppearance{});
  autoFrames_ = true;
  reframe();
  split_.reset(layout_ == SceneLayout::Split ? (int)count : 0);
  applyAppearance();
  return true;
}

bool SplatViewer::rebuildRenderers() {
  for (auto& f : frames_) f.clear();
  renderers_.clear();
  SceneGroup* group = player_.group();
  if (!group) return true;

  const size_t count = layout_ == SceneLayout::Mix ? 1 : group->size();
  for (size_t i = 0; i < count; ++i) {
    gracia::Renderer r(*player_.sdk());
    if (!r) {
      renderers_.clear();
      return false;
    }
    renderers_.push_back({std::move(r), gracia::DepthResolver(*player_.sdk())});
  }
  return true;
}

void SplatViewer::setLayout(SceneLayout layout) {
  if (player_.sceneCount() <= 1 || layout == layout_) return;
  ctx_.waitIdle();
  layout_ = layout;
  rebuildRenderers();
  split_.reset(layout_ == SceneLayout::Split ? (int)player_.sceneCount() : 0);
}

// Frames the box about the pivot of a .grv, then starts at its display viewpoint.
void SplatViewer::reframe() {
  SceneGroup* group = player_.group();
  if (!group) return;
  const BBox full = group->boundingBox();
  const auto pivot = group->pivot();
  const auto portalBox = group->portalBBox();
  const BBox adaptive = group->adaptiveBBox();
  const BBox subject = portalBox ? *portalBox : (adaptive.valid() ? adaptive : full);
  camera_.setBBox(full, subject, pivot, autoFrames_);
  const auto viewpoint = group->viewpoint(GRACIA_VIEWPOINT_DISPLAY);
  if (!autoFrames_ || !viewpoint) return;
  const float* p = viewpoint->position;
  const float* q = viewpoint->rotation;  // {x, y, z, w}
  camera_.place(glm::vec3(p[0], p[1], p[2]), glm::quat(q[3], q[0], q[1], q[2]));
}

void SplatViewer::applyAppearance() {
  SceneGroup* group = player_.group();
  if (!group) return;
  const auto& scenes = group->scenes();
  for (size_t i = 0; i < scenes.size() && i < appearance_.size(); ++i) {
    const SceneAppearance& a = appearance_[i];
    scenes[i]->sdk.setVisibility(a.visibility);
    scenes[i]->sdk.setColorGrade({.hue = a.hue / 360.0f, .saturation = a.saturation, .value = a.value, .weight = 1.0f});
  }
}

void SplatViewer::advance(float dt) {
  player_.advance(dt);

  // Late metadata landed: reframe on the real bounds.
  if (player_.consumeSettled()) {
    reframe();
    applyAppearance();
  }

  camera_.update(dt);
}

void SplatViewer::prepare(const Frame& frame) {
  const uint32_t slot = frame.slot;
  const size_t n = renderers_.size();
  auto& draws = frames_[slot];
  draws.clear();
  draws.resize(n);  // FrameDraws is move-only; default-construct in place
  SceneGroup* group = player_.group();
  if (!player_.hasScenes() || !camera_.isFramed() || n == 0) return;

  const auto& scenes = group->scenes();
  const float aspect = (float)frame.extent.width / (float)frame.extent.height;
  const RenderView view = camera_.renderView(aspect, (float)frame.extent.height);
  player_.setListener(view.cameraToWorld);
  const uint32_t w = frame.extent.width, h = frame.extent.height;

  const GraciaRendererSplatsPass pass =
      makeSplatsPass(GRACIA_COLOR_FORMAT_RGBA8_UNORM, GRACIA_STEREO_MODE_MULTIPASS);
  GraciaEyeView eye {};
  std::copy_n(glm::value_ptr(view.projection), 16, eye.projection);
  std::copy_n(glm::value_ptr(view.cameraToWorld), 16, eye.cameraToWorld);

  auto renderInto = [&](SceneRenderer& r, std::span<gracia::Scene* const> objs) {
    return r.splats.render({
      .scenes = objs,
      .views = {eye},
      .viewCount = 1,
      .targetWidth = w,
      .targetHeight = h,
      .splatsPass = pass,
    });
  };

  if (layout_ == SceneLayout::Mix) {
    std::vector<gracia::Scene*> objs;
    objs.reserve(scenes.size());
    for (const auto& s : scenes) objs.push_back(&s->sdk);
    draws[0].splats = renderInto(renderers_[0], objs);
    if (const auto follow = group->portalFollow()) camera_.follow(*follow);
  } else {
    for (size_t i = 0; i < n && i < scenes.size(); ++i) {
      gracia::Scene* handle = &scenes[i]->sdk;
      draws[i].splats = renderInto(renderers_[i], {&handle, 1});
    }
  }

  bool anyBuffering = false;
  for (size_t i = 0; i < n; ++i) {
    auto& fd = draws[i];
    auto& dc = fd.splats;
    // Draw while buffering too: the SDK holds the last decoded frame, so the
    // picture freezes instead of blanking. `buffering` is HUD state, not a gate.
    fd.haveColor = !dc.color.empty() && bool(dc.color[0]);
    anyBuffering = anyBuffering || dc.buffering;

    // Resolve the splat depth data into a color draw call executed in record().
    if (depthAsColor_ && fd.haveColor && !dc.depth.empty() && dc.depth[0]) {
      const glm::mat4 resolveProj = depthLinear_ ? camera_.subjectProjection() : view.projection;
      gracia::DepthResolveDesc rd {
        .views = {&dc.depth[0], nullptr},
        .viewCount = 1,
        .stereoMode = dc.depth.stereoMode,
        .width = w,
        .height = h,
        .colorFormat = GRACIA_COLOR_FORMAT_RGBA8_UNORM,
        .depthFormat = GRACIA_DEPTH_FORMAT_UNDEFINED,
        .linearizeColor = depthLinear_,
      };
      std::copy_n(glm::value_ptr(resolveProj), 16, rd.projections[0].data());
      fd.resolve = renderers_[i].resolver.render(rd);
    }
  }
  player_.setBuffering(anyBuffering);
}

void SplatViewer::record(const Frame& frame, VkCommandBuffer cmd) {
  auto& draws = frames_[frame.slot];
  if (draws.empty()) return;

  auto exec = [&](size_t i) {
    // renderPass stays null: the SDK then records with dynamic rendering.
    GraciaRenderPass rp{};
    rp.commandBuffer = cmd;
    auto& rc = draws[i].resolve.color;
    if (depthAsColor_ && !rc.empty() && rc[0])
      rc[0].execute(rp);
    else
      draws[i].splats.color[0].execute(rp);
  };

  if (layout_ == SceneLayout::Mix) {
    if (draws[0].haveColor) exec(0);
    return;
  }
  const auto rects = split_.scissorRects(frame.extent.width, frame.extent.height);
  for (size_t i = 0; i < draws.size(); ++i) {
    if (i >= rects.size() || rects[i].extent.width == 0 || !draws[i].haveColor) continue;
    vkCmdSetScissor(cmd, 0, 1, &rects[i]);
    exec(i);
  }
}

uint32_t SplatViewer::visibleSplats() const {
  uint32_t total = 0;
  for (const auto& r : renderers_) total += r.splats.visibleSplatsCount();
  return total;
}
