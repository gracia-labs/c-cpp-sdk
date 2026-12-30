#include "overlay.hpp"

#include <android/configuration.h>

#include <imgui.h>
#include <backends/imgui_impl_android.h>
#include <backends/imgui_impl_vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

VkDescriptorPool createImGuiPool(VkDevice device) {
  VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16};
  VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
  pi.maxSets = 16;
  pi.poolSizeCount = 1;
  pi.pPoolSizes = &size;
  VkDescriptorPool pool = VK_NULL_HANDLE;
  VK_CHECK(vkCreateDescriptorPool(device, &pi, nullptr, &pool));
  return pool;
}

float scaleFromDensity(int32_t dpi) {
  if (dpi <= 0 || dpi == ACONFIGURATION_DENSITY_NONE || dpi == ACONFIGURATION_DENSITY_ANY)
    return 2.0f;
  return std::clamp((float)dpi / 160.0f, 1.5f, 3.5f);
}

// Replaces the play/pause button while buffering so the transport keeps its layout.
void drawSpinner(float buttonWidth, float scale) {
  const ImVec2 size(buttonWidth, ImGui::GetFrameHeight());
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const ImVec2 centre(at.x + size.x * 0.5f, at.y + size.y * 0.5f);
  const float t = (float)ImGui::GetTime() * 6.0f;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->PathArcTo(centre, size.y * 0.3f, t, t + 4.7f, 24);
  dl->PathStroke(ImGui::GetColorU32(ImGuiCol_Text), 0, 2.0f * scale);
  ImGui::Dummy(size);
}

}  // namespace

void AndroidOverlay::init(const AndroidVulkanContext& ctx, int32_t densityDpi) {
  if (initialized_) return;
  scale_ = scaleFromDensity(densityDpi);
  pool_ = createImGuiPool(ctx.gpu().device);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;

  ImFontConfig fontCfg{};
  fontCfg.SizePixels = 13.0f * std::max(std::round(scale_), 2.0f);
  io.Fonts->AddFontDefault(&fontCfg);

  ImGui::StyleColorsDark();
  ImGuiStyle& style = ImGui::GetStyle();
  style.WindowRounding = 12.0f;
  style.FrameRounding = 8.0f;
  style.GrabRounding = 8.0f;
  style.WindowBorderSize = 0.0f;
  style.WindowPadding = ImVec2(14.0f, 10.0f);
  style.FramePadding = ImVec2(12.0f, 10.0f);
  style.ItemSpacing = ImVec2(12.0f, 8.0f);
  style.GrabMinSize = 20.0f;
  style.ScaleAllSizes(scale_);

  initialized_ = true;
}

void AndroidOverlay::attach(ANativeWindow* window, const AndroidVulkanContext& ctx) {
  if (!initialized_ || !window || !ctx.hasSwapchain()) return;
  detach(ctx);

  ImGui_ImplAndroid_Init(window);
  const gvk::Gpu gpu = ctx.gpu();
  ImGui_ImplVulkan_LoadFunctions(
      [](const char* name, void* user) {
        return vkGetInstanceProcAddr(reinterpret_cast<VkInstance>(user), name);
      },
      reinterpret_cast<void*>(gpu.instance));

  const VkFormat colorFormat = ctx.colorFormat();
  ImGui_ImplVulkan_InitInfo info{};
  info.Instance = gpu.instance;
  info.PhysicalDevice = gpu.physicalDevice;
  info.Device = gpu.device;
  info.QueueFamily = gpu.queues.graphics;
  info.Queue = ctx.graphicsQueue();
  info.DescriptorPool = pool_;
  info.UseDynamicRendering = true;
  info.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
  info.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
  info.PipelineRenderingCreateInfo.pColorAttachmentFormats = &colorFormat;
  info.MinImageCount = ctx.minImageCount();
  info.ImageCount = ctx.imageCount();
  info.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
  ImGui_ImplVulkan_Init(&info);
  attached_ = true;
}

void AndroidOverlay::detach(const AndroidVulkanContext& ctx) {
  if (!attached_) return;
  ctx.waitIdle();
  ImGui_ImplVulkan_Shutdown();
  ImGui_ImplAndroid_Shutdown();
  attached_ = false;
  hasDrawData_ = false;
  barVisible_ = false;
  touchCaptured_ = false;
}

void AndroidOverlay::shutdown(const AndroidVulkanContext& ctx) {
  if (!initialized_) return;
  detach(ctx);
  ImGui::DestroyContext();
  if (pool_) vkDestroyDescriptorPool(ctx.gpu().device, pool_, nullptr);
  pool_ = VK_NULL_HANDLE;
  initialized_ = false;
}

bool AndroidOverlay::hitTransport(float x, float y) const {
  if (!barVisible_) return false;
  const float pad = 12.0f * scale_;
  return x >= barMinX_ - pad && x <= barMaxX_ + pad &&
         y >= barMinY_ - pad && y <= barMaxY_ + pad;
}

bool AndroidOverlay::handleInput(const AInputEvent* event) {
  if (!attached_ || AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) return false;
  const int32_t action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
  const float x = AMotionEvent_getX(event, 0);
  const float y = AMotionEvent_getY(event, 0);

  // Decide ownership on touch-down before ImGui processes the next frame, so a
  // scrub drag never orbits the camera and a camera drag never hits the slider.
  if (action == AMOTION_EVENT_ACTION_DOWN) {
    touchCaptured_ = hitTransport(x, y);
    if (!touchCaptured_) return false;
    ImGui_ImplAndroid_HandleInputEvent(event);
    return true;
  }
  if (touchCaptured_) {
    ImGui_ImplAndroid_HandleInputEvent(event);
    if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL)
      touchCaptured_ = false;
    return true;
  }
  if (action == AMOTION_EVENT_ACTION_HOVER_MOVE ||
      action == AMOTION_EVENT_ACTION_BUTTON_PRESS ||
      action == AMOTION_EVENT_ACTION_BUTTON_RELEASE) {
    if (hitTransport(x, y) || ImGui::GetIO().WantCaptureMouse) {
      ImGui_ImplAndroid_HandleInputEvent(event);
      return true;
    }
  }
  return false;
}

void AndroidOverlay::draw(SplatsPlayer& player) {
  if (!attached_) return;
  ImGui_ImplVulkan_NewFrame();
  ImGui_ImplAndroid_NewFrame();
  ImGui::NewFrame();

  barVisible_ = false;
  drawErrorBanner(player);
  drawTransport(player);

  ImGui::Render();
  hasDrawData_ = true;
}

void AndroidOverlay::drawErrorBanner(const SplatsPlayer& player) {
  const std::string msg = !player.lastError().empty() ? player.lastError() : player.sceneProblem();
  if (msg.empty()) return;
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                                 vp->WorkPos.y + 20.0f * scale_),
                          ImGuiCond_Always, ImVec2(0.5f, 0.0f));
  ImGui::SetNextWindowBgAlpha(0.75f);
  const ImGuiWindowFlags flags =
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs;
  ImGui::Begin("Status", nullptr, flags);
  ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", msg.c_str());
  ImGui::End();
}

void AndroidOverlay::drawTransport(SplatsPlayer& player) {
  if (!player.hasDynamic()) return;
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const float marginX = 36.0f * scale_;
  const float marginBottom = 24.0f * scale_;
  const float barW = std::clamp(vp->WorkSize.x - marginX * 2.0f, 220.0f, 760.0f * scale_);

  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                                 vp->WorkPos.y + vp->WorkSize.y - marginBottom),
                          ImGuiCond_Always, ImVec2(0.5f, 1.0f));
  ImGui::SetNextWindowSize(ImVec2(barW, 0.0f), ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.65f);
  const ImGuiWindowFlags flags =
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
      ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
  ImGui::Begin("Transport", nullptr, flags);

  const ImGuiStyle& style = ImGui::GetStyle();
  const float buttonW = ImGui::CalcTextSize("Pause").x + style.FramePadding.x * 2.0f;
  if (player.isBuffering()) {
    drawSpinner(buttonW, scale_);
  } else if (ImGui::Button(player.isPlaying() ? "Pause" : "Play", ImVec2(buttonW, 0.0f))) {
    player.togglePlay();
  }
  ImGui::SameLine();

  char timeBuf[48];
  std::snprintf(timeBuf, sizeof(timeBuf), "%.1f / %.1f s", player.playhead(), player.duration());
  const float timeW = ImGui::CalcTextSize("999.9 / 999.9 s").x;
  const float sliderW = std::max(80.0f, ImGui::GetContentRegionAvail().x - timeW - style.ItemSpacing.x);

  float t = (float)player.playhead();
  const float dur = (float)player.duration();
  ImGui::SetNextItemWidth(sliderW);
  // NoRoundToFormat: keep the scrub bar continuous (AGENTS.md rule 26).
  const bool moved = ImGui::SliderFloat("##time", &t, 0.0f, dur > 0.0f ? dur : 1.0f,
                                        "", ImGuiSliderFlags_NoRoundToFormat);
  // Hold scrubbing for the entire drag, not only frames with a new value (rule 27).
  player.setScrubbing(ImGui::IsItemActive());
  if (moved) player.seek(t);

  ImGui::SameLine();
  ImGui::TextUnformatted(timeBuf);

  const ImVec2 pos = ImGui::GetWindowPos();
  const ImVec2 size = ImGui::GetWindowSize();
  barVisible_ = true;
  barMinX_ = pos.x;
  barMinY_ = pos.y;
  barMaxX_ = pos.x + size.x;
  barMaxY_ = pos.y + size.y;
  ImGui::End();
}

void AndroidOverlay::record(VkCommandBuffer cmd) {
  if (!attached_ || !hasDrawData_) return;
  if (ImDrawData* data = ImGui::GetDrawData())
    ImGui_ImplVulkan_RenderDrawData(data, cmd);
}
