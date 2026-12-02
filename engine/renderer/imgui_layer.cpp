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
    ImGui::SetNextWindowSize(ImVec2(450.0F, 540.0F), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.86F);
    if (ImGui::Begin("Deadblizz - M5b editor"))
    {
        ImGui::Text("FPS: %.1f    Frame: %.2f ms", settings.fps, settings.frame_time_ms);
        ImGui::Text("Frame update: %.3f ms    Ticks/frame: %u",
                    settings.update_time_ms,
                    settings.ticks_per_frame);
        ImGui::Text("Fence/acquire/record/present: %.2f / %.2f / %.2f / %.2f ms",
                    settings.fence_wait_ms,
                    settings.acquire_ms,
                    settings.command_record_ms,
                    settings.present_ms);
        ImGui::Text("Dropped ticks: %llu    Network polls/s: %.1f",
                    static_cast<unsigned long long>(settings.dropped_ticks),
                    settings.network_polls_per_second);
        int present_mode = static_cast<int>(settings.requested_present_mode);
        constexpr const char* present_modes[] = {"FIFO", "MAILBOX", "IMMEDIATE"};
        if (ImGui::Combo("Present mode", &present_mode, present_modes, 3))
        {
            settings.requested_present_mode = static_cast<PresentModeChoice>(present_mode);
        }
        ImGui::Text("Active present mode: %s",
                    present_mode_name(settings.active_present_mode).data());
        ImGui::SliderInt("Artificial FPS limit", &settings.artificial_fps_limit, 0, 240);
        ImGui::SameLine();
        ImGui::TextDisabled("0 = unlimited");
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
        ImGui::SeparatorText("Directional shadows");
        ImGui::Checkbox("Enabled", &settings.shadows.enabled);
        ImGui::SliderFloat("Shadow bias", &settings.shadows.bias, 0.0F, 0.02F, "%.5f");
        ImGui::SliderFloat("Normal offset", &settings.shadows.normal_offset, 0.0F, 0.5F, "%.3f");
        ImGui::SliderFloat(
            "Map / fitting extent", &settings.shadows.orthographic_extent, 10.0F, 250.0F);
        ImGui::Text("Map: %u x %u", ShadowSettings::MAP_SIZE, ShadowSettings::MAP_SIZE);
        ImGui::SeparatorText("World");
        ImGui::Text("Meshes: %zu    Textures: %zu", mesh_count, texture_count);
        ImGui::Text("Active chunks: %zu", settings.active_chunks.size());
        for (std::size_t index = 0; index < settings.active_chunks.size(); ++index)
        {
            if (index != 0 && index % 5U != 0U)
            {
                ImGui::SameLine();
            }
            ImGui::Text(
                "(%d,%d)", settings.active_chunks[index].x, settings.active_chunks[index].z);
        }
        if (settings.network.active)
        {
            ImGui::SeparatorText("Network");
            ImGui::Text("Ping: %.1f ms    Snapshot loss: %.1f%%",
                        settings.network.ping_ms,
                        settings.network.snapshot_loss_percent);
            ImGui::Text("Poll/prediction/reconcile: %.3f / %.3f / %.3f ms",
                        settings.network.poll_ms,
                        settings.network.prediction_ms,
                        settings.network.reconcile_ms);
            ImGui::Text("Bandwidth in/out: %.0f / %.0f B/s",
                        settings.network.bytes_per_second_in,
                        settings.network.bytes_per_second_out);
            ImGui::Text("Server tick: %llu    Client tick: %llu",
                        static_cast<unsigned long long>(settings.network.server_tick),
                        static_cast<unsigned long long>(settings.network.client_tick));
            ImGui::Text("Estimated server/client tick offset: %.2f ticks",
                        settings.network.server_tick_offset);
            ImGui::Text("Reconciliation corrections: %llu    Interest entities: %zu",
                        static_cast<unsigned long long>(settings.network.prediction_corrections),
                        settings.network.interest_entity_count);
        }
    }
    ImGui::End();
    if (settings.editor_ui_callback)
    {
        settings.editor_ui_callback();
    }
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
