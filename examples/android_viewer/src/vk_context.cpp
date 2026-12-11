#include "vk_context.hpp"

#include <algorithm>
#include <cstdio>

namespace {

VkExtent2D extentOf(ANativeWindow* window) {
  if (!window) return {};
  return {uint32_t(std::max(ANativeWindow_getWidth(window), 0)),
          uint32_t(std::max(ANativeWindow_getHeight(window), 0))};
}

VkSurfaceFormatKHR chooseSurfaceFormat(VkPhysicalDevice gpu, VkSurfaceKHR surface) {
  uint32_t n = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &n, nullptr);
  std::vector<VkSurfaceFormatKHR> formats(n);
  vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &n, formats.data());
  for (const auto& f : formats)
    if (f.format == VK_FORMAT_R8G8B8A8_UNORM &&
        f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
      return f;
  for (const auto& f : formats)
    if (f.format == VK_FORMAT_R8G8B8A8_SRGB &&
        f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
      return f;
  return formats.empty()
             ? VkSurfaceFormatKHR{VK_FORMAT_R8G8B8A8_UNORM,
                                  VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}
             : formats[0];
}

// Android surfaces frequently support INHERIT rather than OPAQUE composite alpha.
VkCompositeAlphaFlagBitsKHR alphaOf(const VkSurfaceCapabilitiesKHR& caps) {
  return (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
             ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
             : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
}

}  // namespace

bool AndroidVulkanContext::init(const char* appName) {
  if (!createInstance(appName)) return false;
  if (!pickPhysicalDevice()) return false;
  if (!createDevice()) return false;

  frames_.init(device_, queues_.graphics, kFramesInFlight);
  imageAvailable_.resize(kFramesInFlight);
  VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  for (uint32_t i = 0; i < kFramesInFlight; ++i)
    VK_CHECK(vkCreateSemaphore(device_, &si, nullptr, &imageAvailable_[i]));
  return true;
}

bool AndroidVulkanContext::createInstance(const char* appName) {
  if (volkInitialize() != VK_SUCCESS) {
    std::fprintf(stderr, "Vulkan loader not found\n");
    return false;
  }

  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = appName;
  app.pEngineName = "gracia-demo";
  app.apiVersion = VK_API_VERSION_1_3;

  const char* exts[] = {
      VK_KHR_SURFACE_EXTENSION_NAME,
      VK_KHR_ANDROID_SURFACE_EXTENSION_NAME,
  };
  VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ci.pApplicationInfo = &app;
  ci.enabledExtensionCount = 2;
  ci.ppEnabledExtensionNames = exts;
  if (vkCreateInstance(&ci, nullptr, &instance_) != VK_SUCCESS) {
    std::fprintf(stderr, "vkCreateInstance failed\n");
    return false;
  }
  volkLoadInstanceOnly(instance_);
  return true;
}

bool AndroidVulkanContext::pickPhysicalDevice() {
  uint32_t n = 0;
  vkEnumeratePhysicalDevices(instance_, &n, nullptr);
  if (n == 0) {
    std::fprintf(stderr, "No Vulkan-capable GPU found\n");
    return false;
  }
  std::vector<VkPhysicalDevice> devices(n);
  vkEnumeratePhysicalDevices(instance_, &n, devices.data());

  physicalDevice_ = devices[0];
  queues_ = gvk::pickQueueFamilies(physicalDevice_);
  if (!queues_.valid()) {
    std::fprintf(stderr, "No graphics queue family\n");
    return false;
  }

  VkPhysicalDeviceProperties props{};
  vkGetPhysicalDeviceProperties(physicalDevice_, &props);
  std::printf("GPU: %s\n", props.deviceName);
  gvk::printQueueFamilies(queues_);
  return true;
}

bool AndroidVulkanContext::createDevice() {
  // Submit and present on graphics family index 0, the queue the SDK tracks.
  const gvk::DeviceRequest request(physicalDevice_, queues_, /*wantSwapchain=*/true);
  if (vkCreateDevice(physicalDevice_, &request.info(), nullptr, &device_) != VK_SUCCESS) {
    std::fprintf(stderr, "vkCreateDevice failed\n");
    return false;
  }
  volkLoadDevice(device_);
  vkGetDeviceQueue(device_, queues_.graphics, 0, &graphicsQueue_);
  return true;
}

bool AndroidVulkanContext::attach(ANativeWindow* window) {
  detach();
  if (!window || !device_) return false;
  window_ = window;

  VkAndroidSurfaceCreateInfoKHR sci{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
  sci.window = window;
  if (vkCreateAndroidSurfaceKHR(instance_, &sci, nullptr, &surface_) != VK_SUCCESS) {
    std::fprintf(stderr, "vkCreateAndroidSurfaceKHR failed\n");
    window_ = nullptr;
    return false;
  }

  VkBool32 present = VK_FALSE;
  vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice_, queues_.graphics, surface_, &present);
  if (!present) {
    std::fprintf(stderr, "Graphics queue does not support Android surface present\n");
    detach();
    return false;
  }
  return createSwapchain(VK_NULL_HANDLE);
}

bool AndroidVulkanContext::createSwapchain(VkSwapchainKHR oldSwapchain) {
  const VkExtent2D raw = extentOf(window_);
  if (raw.width == 0 || raw.height == 0) return false;

  VkSurfaceCapabilitiesKHR caps{};
  vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice_, surface_, &caps);
  const VkSurfaceFormatKHR fmt = chooseSurfaceFormat(physicalDevice_, surface_);
  colorFormat_ = fmt.format;

  windowExtent_ = raw;
  extent_.width = std::clamp(raw.width, caps.minImageExtent.width, caps.maxImageExtent.width);
  extent_.height = std::clamp(raw.height, caps.minImageExtent.height, caps.maxImageExtent.height);

  minImageCount_ = std::max(caps.minImageCount, kFramesInFlight);
  if (caps.maxImageCount > 0 && minImageCount_ > caps.maxImageCount)
    minImageCount_ = caps.maxImageCount;

  VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  ci.surface = surface_;
  ci.minImageCount = minImageCount_;
  ci.imageFormat = colorFormat_;
  ci.imageColorSpace = fmt.colorSpace;
  ci.imageExtent = extent_;
  ci.imageArrayLayers = 1;
  ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  // Identity lets SurfaceFlinger rotate the buffer so viewport and touch stay upright.
  ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  ci.compositeAlpha = alphaOf(caps);
  ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
  ci.clipped = VK_TRUE;
  ci.oldSwapchain = oldSwapchain;
  VK_CHECK(vkCreateSwapchainKHR(device_, &ci, nullptr, &swapchain_));

  uint32_t count = 0;
  vkGetSwapchainImagesKHR(device_, swapchain_, &count, nullptr);
  swapchainImages_.resize(count);
  vkGetSwapchainImagesKHR(device_, swapchain_, &count, swapchainImages_.data());

  swapchainViews_.resize(count);
  renderFinished_.resize(count);
  imagesInFlight_.assign(count, VK_NULL_HANDLE);

  VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  for (uint32_t i = 0; i < count; ++i) {
    swapchainViews_[i] = gvk::createColorView(device_, swapchainImages_[i], colorFormat_);
    VK_CHECK(vkCreateSemaphore(device_, &si, nullptr, &renderFinished_[i]));
  }
  return true;
}

void AndroidVulkanContext::destroySwapchainViews() {
  for (auto v : swapchainViews_) vkDestroyImageView(device_, v, nullptr);
  for (auto s : renderFinished_) vkDestroySemaphore(device_, s, nullptr);
  swapchainViews_.clear();
  renderFinished_.clear();
  swapchainImages_.clear();
  imagesInFlight_.clear();
}

bool AndroidVulkanContext::recreateSwapchain() {
  if (!surface_ || !window_) return false;
  const VkExtent2D raw = extentOf(window_);
  if (raw.width == 0 || raw.height == 0) return false;
  vkDeviceWaitIdle(device_);
  const VkSwapchainKHR old = swapchain_;
  swapchain_ = VK_NULL_HANDLE;
  destroySwapchainViews();
  const bool ok = createSwapchain(old);
  if (old) vkDestroySwapchainKHR(device_, old, nullptr);
  return ok;
}

void AndroidVulkanContext::detach() {
  if (!device_) return;
  if (swapchain_ || surface_) vkDeviceWaitIdle(device_);
  destroySwapchainViews();
  if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
  swapchain_ = VK_NULL_HANDLE;
  if (surface_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
  surface_ = VK_NULL_HANDLE;
  window_ = nullptr;
  extent_ = {};
  windowExtent_ = {};
}

GraciaColorFormat AndroidVulkanContext::graciaColorFormat() const {
  if (colorFormat_ == VK_FORMAT_R8G8B8A8_SRGB || colorFormat_ == VK_FORMAT_B8G8R8A8_SRGB)
    return GRACIA_COLOR_FORMAT_RGBA8_SRGB;
  return GRACIA_COLOR_FORMAT_RGBA8_UNORM;
}

std::optional<Frame> AndroidVulkanContext::beginFrame() {
  if (!swapchain_ || !window_) return std::nullopt;
  const VkExtent2D raw = extentOf(window_);
  if (raw.width == 0 || raw.height == 0) return std::nullopt;
  if (raw.width != windowExtent_.width || raw.height != windowExtent_.height) {
    if (!recreateSwapchain()) return std::nullopt;
  }

  frames_.waitSlot(device_);

  uint32_t imageIndex = 0;
  const VkResult acq = vkAcquireNextImageKHR(
      device_, swapchain_, UINT64_MAX, imageAvailable_[frames_.slot()],
      VK_NULL_HANDLE, &imageIndex);
  if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
    recreateSwapchain();
    return std::nullopt;
  }
  // SUBOPTIMAL is expected on Android whenever preTransform is IDENTITY in landscape.
  if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) VK_CHECK(acq);

  if (imagesInFlight_[imageIndex] != VK_NULL_HANDLE)
    VK_CHECK(vkWaitForFences(device_, 1, &imagesInFlight_[imageIndex], VK_TRUE, UINT64_MAX));
  imagesInFlight_[imageIndex] = frames_.fence();

  return Frame{frames_.beginCmd(device_), imageIndex, frames_.slot(), extent_};
}

void AndroidVulkanContext::render(const Frame& frame,
                                  const std::function<void(VkCommandBuffer)>& body) {
  gvk::barrierComputeToGraphics(frame.cmd);

  VkClearValue clear{};
  clear.color = {{0.02f, 0.02f, 0.03f, 1.0f}};
  gvk::beginColorRendering(frame.cmd, swapchainImages_[frame.imageIndex],
                           swapchainViews_[frame.imageIndex], extent_, clear);

  VkViewport vp{0.0f, 0.0f, (float)extent_.width, (float)extent_.height, 0.0f, 1.0f};
  VkRect2D scissor{{0, 0}, extent_};
  vkCmdSetViewport(frame.cmd, 0, 1, &vp);
  vkCmdSetScissor(frame.cmd, 0, 1, &scissor);

  body(frame.cmd);
  gvk::endColorRendering(frame.cmd, swapchainImages_[frame.imageIndex],
                         VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}

void AndroidVulkanContext::endFrame(const Frame& frame) {
  VK_CHECK(vkEndCommandBuffer(frame.cmd));
  const VkPipelineStageFlags wait = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.waitSemaphoreCount = 1;
  submit.pWaitSemaphores = &imageAvailable_[frame.slot];
  submit.pWaitDstStageMask = &wait;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &frame.cmd;
  submit.signalSemaphoreCount = 1;
  submit.pSignalSemaphores = &renderFinished_[frame.imageIndex];
  VK_CHECK(vkQueueSubmit(graphicsQueue_, 1, &submit, frames_.fence()));

  VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  present.waitSemaphoreCount = 1;
  present.pWaitSemaphores = &renderFinished_[frame.imageIndex];
  present.swapchainCount = 1;
  present.pSwapchains = &swapchain_;
  present.pImageIndices = &frame.imageIndex;
  const VkResult res = vkQueuePresentKHR(graphicsQueue_, &present);
  if (res == VK_ERROR_OUT_OF_DATE_KHR) {
    recreateSwapchain();
  } else if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR) {
    VK_CHECK(res);
  }
  frames_.advance();
}

void AndroidVulkanContext::shutdown() {
  if (!device_) {
    if (instance_) vkDestroyInstance(instance_, nullptr);
    instance_ = VK_NULL_HANDLE;
    return;
  }
  detach();
  vkDeviceWaitIdle(device_);
  for (auto s : imageAvailable_) vkDestroySemaphore(device_, s, nullptr);
  imageAvailable_.clear();
  frames_.destroy(device_);
  vkDestroyDevice(device_, nullptr);
  if (instance_) vkDestroyInstance(instance_, nullptr);
  device_ = VK_NULL_HANDLE;
  instance_ = VK_NULL_HANDLE;
}
