#include "renderer/imgui_layer.hpp"

#include "core/logger.hpp"

#include <array>

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

namespace db::renderer
{
namespace
{
bool check_imgui_vk(VkResult result, const char* operation)
{
    if (result == VK_SUCCESS)
    {
        return true;
    }
    SPDLOG_ERROR("{} failed with VkResult {}", operation, static_cast<int>(result));
    return false;
}
} // namespace

ImGuiLayer::~ImGuiLayer()
{
    if (vulkan_initialized_)
    {
        ImGui_ImplVulkan_Shutdown();
        vulkan_initialized_ = false;
    }
    if (sdl_initialized_)
    {
        ImGui_ImplSDL3_Shutdown();
        sdl_initialized_ = false;
    }
    if (ImGui::GetCurrentContext() != nullptr)
    {
        ImGui::DestroyContext();
    }
    if (device_ != VK_NULL_HANDLE && descriptor_pool_ != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorPool(device_, descriptor_pool_, nullptr);
        descriptor_pool_ = VK_NULL_HANDLE;
    }
}

bool ImGuiLayer::initialize(SDL_Window* window, VulkanContext& context, const Swapchain& swapchain)
{
    if (window == nullptr || context.device() == VK_NULL_HANDLE)
    {
        return false;
    }
    window_ = window;
    device_ = context.device();
    if (ImGui::GetCurrentContext() == nullptr)
    {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGui::StyleColorsDark();
    }
    if (!sdl_initialized_)
    {
        if (!ImGui_ImplSDL3_InitForVulkan(window_))
        {
            SPDLOG_ERROR("ImGui SDL3 backend initialization failed");
            return false;
        }
        sdl_initialized_ = true;
    }
    return rebuild_vulkan_backend(context, swapchain);
}

bool ImGuiLayer::rebuild_vulkan_backend(VulkanContext& context, const Swapchain& swapchain)
{
    if (vulkan_initialized_)
    {
        ImGui_ImplVulkan_Shutdown();
        vulkan_initialized_ = false;
    }
    if (descriptor_pool_ == VK_NULL_HANDLE)
    {
        constexpr std::uint32_t capacity = 1000;
        const std::array<VkDescriptorPoolSize, 11> sizes{{
            {VK_DESCRIPTOR_TYPE_SAMPLER, capacity},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, capacity},
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, capacity},
            {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, capacity},
            {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, capacity},
            {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, capacity},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, capacity},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, capacity},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, capacity},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, capacity},
            {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, capacity},
        }};
        VkDescriptorPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pool_info.maxSets = capacity * static_cast<std::uint32_t>(sizes.size());
        pool_info.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
        pool_info.pPoolSizes = sizes.data();
        if (!check_imgui_vk(
                vkCreateDescriptorPool(context.device(), &pool_info, nullptr, &descriptor_pool_),
                "vkCreateDescriptorPool(ImGui)"))
        {
            return false;
        }
    }

    swapchain_format_ = swapchain.image_format();
    image_count_ = static_cast<std::uint32_t>(swapchain.image_count());
    if (image_count_ < 2)
    {
        SPDLOG_ERROR("ImGui Vulkan backend requires at least two swapchain images");
        return false;
    }
    ImGui_ImplVulkan_InitInfo info{};
    info.ApiVersion = context.api_version();
    info.Instance = context.instance();
    info.PhysicalDevice = context.physical_device();
    info.Device = context.device();
    info.QueueFamily = context.graphics_queue_family();
    info.Queue = context.graphics_queue();
    info.DescriptorPool = descriptor_pool_;
    info.MinImageCount = 2;
    info.ImageCount = image_count_;
    info.UseDynamicRendering = true;
    info.PipelineInfoMain.PipelineRenderingCreateInfo.sType =
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    info.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    info.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &swapchain_format_;
    info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    if (!ImGui_ImplVulkan_Init(&info))
    {
        SPDLOG_ERROR("ImGui Vulkan dynamic-rendering backend initialization failed");
        return false;
    }
    vulkan_initialized_ = true;
    return true;
}

void ImGuiLayer::shutdown(VulkanContext& context) noexcept
{
    if (vulkan_initialized_)
    {
        ImGui_ImplVulkan_Shutdown();
        vulkan_initialized_ = false;
    }
    if (sdl_initialized_)
    {
        ImGui_ImplSDL3_Shutdown();
        sdl_initialized_ = false;
    }
    if (ImGui::GetCurrentContext() != nullptr)
    {
        ImGui::DestroyContext();
    }
    const VkDevice device = context.device() != VK_NULL_HANDLE ? context.device() : device_;
    if (device != VK_NULL_HANDLE && descriptor_pool_ != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorPool(device, descriptor_pool_, nullptr);
    }
    descriptor_pool_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    window_ = nullptr;
    swapchain_format_ = VK_FORMAT_UNDEFINED;
    image_count_ = 0;
}

void ImGuiLayer::process_event(const SDL_Event& event) noexcept
{
    if (sdl_initialized_)
    {
        ImGui_ImplSDL3_ProcessEvent(&event);
    }
}

void ImGuiLayer::build_debug_ui(FrameSettings& settings,
                                const std::string& gpu_name,
                                std::size_t mesh_count,
                                std::size_t texture_count)
{
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(14.0F, 14.0F), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(450.0F, 375.0F), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.86F);
    if (ImGui::Begin("Deadblizz - M3 scene"))
    {
        ImGui::Text("FPS: %.1f    Frame: %.2f ms", settings.fps, settings.frame_time_ms);
        ImGui::Text("GPU: %s", gpu_name.c_str());
        ImGui::SeparatorText("Camera");
        ImGui::SliderFloat3("Target", settings.camera.target.data(), -25.0F, 25.0F);
        ImGui::SliderFloat(
            "Horizontal distance", &settings.camera.horizontal_distance, 1.0F, 40.0F);
        ImGui::SliderFloat("Height", &settings.camera.height, 1.0F, 50.0F);
        ImGui::SliderAngle("Yaw", &settings.camera.yaw_radians, -180.0F, 180.0F);
        ImGui::SliderFloat("Vertical FOV", &settings.camera.vertical_fov_degrees, 20.0F, 100.0F);
        ImGui::SeparatorText("Lighting");
        ImGui::SliderFloat3("Direction to light", settings.light.direction.data(), -1.0F, 1.0F);
        ImGui::ColorEdit3("Light color", settings.light.color.data());
        ImGui::SliderFloat("Ambient", &settings.light.ambient_strength, 0.0F, 1.0F);
        ImGui::Text("Meshes: %zu    Textures: %zu", mesh_count, texture_count);
    }
    ImGui::End();
    ImGui::Render();
}

void ImGuiLayer::render_draw_data(VkCommandBuffer command_buffer) const
{
    if (vulkan_initialized_)
    {
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), command_buffer);
    }
}
} // namespace db::renderer
