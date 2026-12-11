#pragma once

#include <android/native_window.h>

#include <gracia/SDK.h>
#include <gracia_demo/frame_ring.hpp>
#include <gracia_demo/vk_common.hpp>

#include <functional>
#include <optional>
#include <vector>

struct Frame {
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  uint32_t imageIndex = 0;
  uint32_t slot = 0;
  VkExtent2D extent{};
};

// Vulkan device and ANativeWindow swapchain for Android.
// The instance and device outlive each window across attach/detach cycles.
class AndroidVulkanContext {
 public:
  // Matches the SDK's per-frame ring depth (3).
  static constexpr uint32_t kFramesInFlight = 3;

  bool init(const char* appName);
  bool attach(ANativeWindow* window);
  void detach();
  void shutdown();

  bool hasSwapchain() const { return swapchain_ != VK_NULL_HANDLE; }
  gvk::Gpu gpu() const { return {instance_, physicalDevice_, device_, queues_}; }
  VkQueue graphicsQueue() const { return graphicsQueue_; }
  VkFormat colorFormat() const { return colorFormat_; }
  uint32_t minImageCount() const { return minImageCount_; }
  uint32_t imageCount() const { return (uint32_t)swapchainImages_.size(); }
  GraciaColorFormat graciaColorFormat() const;

  // Returns nullopt while the surface has zero extent or just recreated.
  std::optional<Frame> beginFrame();
  void render(const Frame& frame, const std::function<void(VkCommandBuffer)>& body);
  void endFrame(const Frame& frame);

  void waitIdle() const {
    if (device_) vkDeviceWaitIdle(device_);
  }

 private:
  bool createInstance(const char* appName);
  bool pickPhysicalDevice();
  bool createDevice();
  bool createSwapchain(VkSwapchainKHR oldSwapchain);
  void destroySwapchainViews();
  bool recreateSwapchain();

  VkInstance instance_ = VK_NULL_HANDLE;
  VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
  VkDevice device_ = VK_NULL_HANDLE;

  gvk::QueueFamilies queues_;
  VkQueue graphicsQueue_ = VK_NULL_HANDLE;

  ANativeWindow* window_ = nullptr;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
  VkFormat colorFormat_ = VK_FORMAT_UNDEFINED;
  VkExtent2D extent_{};
  VkExtent2D windowExtent_{};
  uint32_t minImageCount_ = kFramesInFlight;
  std::vector<VkImage> swapchainImages_;
  std::vector<VkImageView> swapchainViews_;

  gvk::FrameRing frames_;
  std::vector<VkSemaphore> imageAvailable_;
  std::vector<VkSemaphore> renderFinished_;
  std::vector<VkFence> imagesInFlight_;
};
