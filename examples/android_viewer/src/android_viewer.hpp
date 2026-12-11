#pragma once

#include "vk_context.hpp"

#include <gracia/SDK.hpp>
#include <gracia_demo/camera.hpp>
#include <gracia_demo/player.hpp>

#include <array>
#include <filesystem>
#include <string>
#include <vector>

// Android viewer core: one mono renderer and the touch-driven orbit camera.
// Everything platform agnostic (SDK context, scenes, clock, sound) lives in SplatsPlayer.
class AndroidViewer {
 public:
  explicit AndroidViewer(AndroidVulkanContext& ctx) : ctx_(ctx), input_(camera_) {}
  ~AndroidViewer() { shutdown(); }

  AndroidViewer(const AndroidViewer&) = delete;
  AndroidViewer& operator=(const AndroidViewer&) = delete;

  bool init(const std::filesystem::path& cacheDir);
  bool loadScenes(const std::vector<std::filesystem::path>& paths);
  bool loadStream(const std::string& url, const std::string& token,
                  const std::vector<uint8_t>& head = {});
  void shutdown();

  // Per frame: advance clock/camera (returns true once when late metadata settles),
  // prepare compute passes, then record draws.
  bool advance(float dt);
  void prepare(const Frame& frame);
  void record(const Frame& frame, VkCommandBuffer cmd);
  void pauseAudio();

  SplatsPlayer& player() { return player_; }
  const SplatsPlayer& player() const { return player_; }
  SceneCamera& camera() { return camera_; }
  CameraInput& input() { return input_; }

 private:
  bool afterLoad();
  bool rebuildRenderer();
  void reframe();

  AndroidVulkanContext& ctx_;
  SplatsPlayer player_;
  gracia::SdkSplatsRenderer renderer_;
  SceneCamera camera_;
  CameraInput input_;
  bool reportedProblem_ = false;
  std::array<gracia::DrawCalls, AndroidVulkanContext::kFramesInFlight> frames_;
};
