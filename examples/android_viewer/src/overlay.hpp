#pragma once

#include "vk_context.hpp"

#include <android/input.h>
#include <android/native_window.h>

#include <gracia_demo/player.hpp>

// Touch-friendly Dear ImGui transport overlay (play/pause, buffering spinner,
// continuous seek bar, and error banner) rendered in the swapchain pass.
class AndroidOverlay {
 public:
  void init(const AndroidVulkanContext& ctx, int32_t densityDpi);
  void attach(ANativeWindow* window, const AndroidVulkanContext& ctx);
  void detach(const AndroidVulkanContext& ctx);
  void shutdown(const AndroidVulkanContext& ctx);

  // Returns true if the overlay owns this touch/pointer event (do not move camera).
  bool handleInput(const AInputEvent* event);

  // Run after viewer.advance(dt) and before viewer.prepare(frame) (AGENTS.md rule 7).
  void draw(SplatsPlayer& player);
  void record(VkCommandBuffer cmd);

 private:
  bool hitTransport(float x, float y) const;
  void drawTransport(SplatsPlayer& player);
  void drawErrorBanner(const SplatsPlayer& player);

  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  float scale_ = 2.0f;
  bool initialized_ = false;
  bool attached_ = false;
  bool hasDrawData_ = false;

  bool barVisible_ = false;
  float barMinX_ = 0.0f, barMinY_ = 0.0f;
  float barMaxX_ = 0.0f, barMaxY_ = 0.0f;
  bool touchCaptured_ = false;
};
