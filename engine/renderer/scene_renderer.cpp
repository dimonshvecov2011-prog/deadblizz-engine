#include "renderer/scene_renderer.hpp"

#include "core/logger.hpp"

#include <array>
#include <chrono>
#include <cstdint>

namespace db::renderer
{
namespace
{
bool check_vk(VkResult result, const char* operation)
{
    if (result == VK_SUCCESS)
    {
        return true;
    }
    SPDLOG_ERROR("{} failed with VkResult {}", operation, static_cast<int>(result));
    return false;
}
} // namespace

SceneRenderer::~SceneRenderer()
{
    shutdown();
}

bool SceneRenderer::initialize(SDL_Window* window,
                               PresentModeChoice present_mode,
                               bool request_validation)
{
    if (initialized_)
    {
        return true;
    }
    if (window == nullptr)
    {
        SPDLOG_ERROR("Cannot initialize Renderer without an SDL window");
        return false;
    }
    window_ = window;
    requested_present_mode_ = present_mode;
    request_validation_ = request_validation;
    if (!context_.initialize(window_, request_validation_) ||
        !frame_context_.initialize(context_) || !upload_context_.initialize(context_) ||
        !recreate_swapchain())
    {
        shutdown();
        return false;
    }
    initialized_ = true;
    if (swapchain_.handle() != VK_NULL_HANDLE && !initialize_scene())
    {
        shutdown();
        return false;
    }
    suspended_ = swapchain_.handle() == VK_NULL_HANDLE;
    SPDLOG_INFO("Vulkan renderer initialized with two frames in flight");
    return true;
}

bool SceneRenderer::recreate_swapchain()
{
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window_);
    if ((flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) != 0)
    {
        suspended_ = true;
        return true;
    }
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSizeInPixels(window_, &width, &height))
    {
        SPDLOG_ERROR("SDL_GetWindowSizeInPixels failed: {}", SDL_GetError());
        return false;
    }
    if (width <= 0 || height <= 0)
    {
        suspended_ = true;
        return true;
    }
    context_.wait_idle();
    const VkFormat old_format = swapchain_.image_format();
    const std::size_t old_image_count = swapchain_.image_count();
    if (!swapchain_.recreate(context_, window_, requested_present_mode_))
    {
        suspended_ = true;
        return false;
    }
    applied_present_mode_request_ = requested_present_mode_;
    if (frame_context_.frame_count() != 0 &&
        !frame_context_.reset_swapchain_images(swapchain_.image_count()))
    {
        suspended_ = true;
        return false;
    }
    if (!create_depth_images())
    {
        suspended_ = true;
        return false;
    }
    const bool format_changed = old_format != swapchain_.image_format();
    const bool image_count_changed = old_image_count != swapchain_.image_count();
    if (scene_ready_ && (format_changed || image_count_changed))
    {
        if (format_changed)
        {
            destroy_descriptors();
            pipeline_.destroy();
            if (!initialize_pipeline() || !create_sampler_and_descriptors())
            {
                suspended_ = true;
                return false;
            }
        }
        if (!imgui_layer_.initialize(window_, context_, swapchain_))
        {
            suspended_ = true;
            return false;
        }
    }
    suspended_ = false;
    return true;
}

void SceneRenderer::process_event(const SDL_Event& event) noexcept
{
    imgui_layer_.process_event(event);
}
void SceneRenderer::enter_failure_state(const char* reason) noexcept
{
    if (!failed_)
    {
        SPDLOG_ERROR("Renderer entered fail-stop state after {}", reason);
    }
    failed_ = true;
    frame_recording_ = false;
    recreate_after_present_ = false;
}

bool SceneRenderer::begin_frame(FrameSettings& settings)
{
    if (!initialized_ || frame_recording_ || failed_)
    {
        return false;
    }
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window_);
    if ((flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) != 0)
    {
        suspended_ = true;
        return false;
    }
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSizeInPixels(window_, &width, &height))
    {
        SPDLOG_ERROR("SDL_GetWindowSizeInPixels failed: {}", SDL_GetError());
        return false;
    }
    if (width <= 0 || height <= 0)
    {
        suspended_ = true;
        return false;
    }
    const VkExtent2D current = swapchain_.extent();
    if (suspended_ || swapchain_.handle() == VK_NULL_HANDLE ||
        applied_present_mode_request_ != requested_present_mode_ ||
        current.width != static_cast<std::uint32_t>(width) ||
        current.height != static_cast<std::uint32_t>(height))
    {
        if (!recreate_swapchain())
        {
            return false;
        }
    }
    if (suspended_ || swapchain_.handle() == VK_NULL_HANDLE)
    {
        return false;
    }
    if (!scene_ready_ && !initialize_scene())
    {
        return false;
    }
    using Clock = std::chrono::steady_clock;
    settings.fence_wait_ms = last_fence_wait_ms_;
    settings.acquire_ms = last_acquire_ms_;
    settings.command_record_ms = last_command_record_ms_;
    settings.present_ms = last_present_ms_;
    const auto fence_started = Clock::now();
    if (!frame_context_.wait_current_frame())
    {
        enter_failure_state("waiting for the current frame fence");
        return false;
    }
    last_fence_wait_ms_ =
        std::chrono::duration<double, std::milli>(Clock::now() - fence_started).count();
    const auto acquire_started = Clock::now();
    const VkResult result =
        frame_context_.acquire_next_image(swapchain_.handle(), acquired_image_index_);
    last_acquire_ms_ =
        std::chrono::duration<double, std::milli>(Clock::now() - acquire_started).count();
    if (result == VK_ERROR_OUT_OF_DATE_KHR)
    {
        static_cast<void>(recreate_swapchain());
        return false;
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
    {
        static_cast<void>(check_vk(result, "vkAcquireNextImageKHR"));
        enter_failure_state("acquiring a swapchain image");
        return false;
    }
    recreate_after_present_ = result == VK_SUBOPTIMAL_KHR;
    if (acquired_image_index_ >= depth_images_.size() ||
        !frame_context_.wait_image(acquired_image_index_))
    {
        enter_failure_state("waiting for an acquired swapchain image");
        return false;
    }
    frame_context_.associate_image_with_current_frame(acquired_image_index_);
    imgui_layer_.build_debug_ui(settings,
                                context_.device_name(),
                                meshes_.size(),
                                textures_.empty() ? 0U : textures_.size() - 1U);
    const auto record_started = Clock::now();
    if (!update_uniform(settings) || !record_frame())
    {
        enter_failure_state("updating uniforms or recording an acquired frame");
        return false;
    }
    last_command_record_ms_ =
        std::chrono::duration<double, std::milli>(Clock::now() - record_started).count();
    current_settings_ = &settings;
    frame_recording_ = true;
    return true;
}

bool SceneRenderer::begin_frame()
{
    FrameSettings settings{};
    return begin_frame(settings);
}

void SceneRenderer::end_frame()
{
    if (!frame_recording_ || failed_)
    {
        return;
    }
    const VkCommandBuffer command = frame_context_.command_buffer();
    const VkFence fence = frame_context_.in_flight_fence();
    const VkSemaphore available = frame_context_.image_available_semaphore();
    const VkSemaphore finished = frame_context_.render_finished_semaphore(acquired_image_index_);
    VkSemaphoreSubmitInfo wait{};
    wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    wait.semaphore = available;
    wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkCommandBufferSubmitInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_info.commandBuffer = command;
    VkSemaphoreSubmitInfo signal{};
    signal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signal.semaphore = finished;
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSubmitInfo2 submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit.waitSemaphoreInfoCount = 1;
    submit.pWaitSemaphoreInfos = &wait;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &command_info;
    submit.signalSemaphoreInfoCount = 1;
    submit.pSignalSemaphoreInfos = &signal;
    if (!check_vk(vkResetFences(context_.device(), 1, &fence), "vkResetFences") ||
        !check_vk(vkQueueSubmit2(context_.graphics_queue(), 1, &submit, fence), "vkQueueSubmit2"))
    {
        enter_failure_state("resetting the frame fence or submitting the frame");
        return;
    }
    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &finished;
    const VkSwapchainKHR swapchain = swapchain_.handle();
    present.swapchainCount = 1;
    present.pSwapchains = &swapchain;
    present.pImageIndices = &acquired_image_index_;
    const auto present_started = std::chrono::steady_clock::now();
    const VkResult result = vkQueuePresentKHR(context_.present_queue(), &present);
    last_present_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                                 present_started)
                           .count();
    if (current_settings_ != nullptr)
    {
        current_settings_->present_ms = last_present_ms_;
        current_settings_ = nullptr;
    }
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR ||
        recreate_after_present_)
    {
        if (!recreate_swapchain())
        {
            enter_failure_state("recreating the swapchain after presentation");
        }
    }
    else if (result != VK_SUCCESS)
    {
        static_cast<void>(check_vk(result, "vkQueuePresentKHR"));
        enter_failure_state("presenting the submitted frame");
    }
    if (!failed_)
    {
        frame_context_.advance_frame();
        frame_recording_ = false;
        recreate_after_present_ = false;
    }
}

void SceneRenderer::shutdown() noexcept
{
    if (context_.device() != VK_NULL_HANDLE)
    {
        context_.wait_idle();
    }
    imgui_layer_.shutdown(context_);
    destroy_descriptors();
    if (context_.device() != VK_NULL_HANDLE && sampler_ != VK_NULL_HANDLE)
    {
        vkDestroySampler(context_.device(), sampler_, nullptr);
    }
    sampler_ = VK_NULL_HANDLE;
    if (context_.device() != VK_NULL_HANDLE && shadow_sampler_ != VK_NULL_HANDLE)
    {
        vkDestroySampler(context_.device(), shadow_sampler_, nullptr);
    }
    shadow_sampler_ = VK_NULL_HANDLE;
    for (FrameResources& resource : frame_resources_)
    {
        if (resource.mapped_uniform != nullptr && context_.allocator() != VK_NULL_HANDLE)
        {
            vmaUnmapMemory(context_.allocator(), resource.uniform_buffer.allocation());
            resource.mapped_uniform = nullptr;
        }
    }
    frame_resources_.clear();
    pipeline_.destroy();
    depth_images_.clear();
    swapchain_.destroy();
    meshes_.clear();
    textures_.clear();
    scene_registrations_.clear();
    material_factors_.clear();
    material_parameters_.clear();
    material_texture_indices_.clear();
    upload_context_.destroy();
    frame_context_.destroy();
    context_.shutdown();
    window_ = nullptr;
    initialized_ = false;
    scene_ready_ = false;
    suspended_ = false;
    frame_recording_ = false;
    recreate_after_present_ = false;
    failed_ = false;
    acquired_image_index_ = 0;
    fallback_material_index_ = 0;
}

bool SceneRenderer::is_suspended() const noexcept
{
    return suspended_ || failed_;
}

void SceneRenderer::set_present_mode(PresentModeChoice mode) noexcept
{
    requested_present_mode_ = mode;
}

PresentModeChoice SceneRenderer::present_mode() const noexcept
{
    return swapchain_.present_mode();
}

} // namespace db::renderer
