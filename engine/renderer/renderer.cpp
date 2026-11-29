#include "renderer/renderer.hpp"

#include "core/logger.hpp"

#include <SDL3/SDL.h>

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

Renderer::~Renderer()
{
    shutdown();
}

bool Renderer::initialize(SDL_Window* window)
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

    if (!context_.initialize(window_) || !frame_context_.initialize(context_) ||
        !upload_context_.initialize(context_) || !recreate_swapchain())
    {
        shutdown();
        return false;
    }
    if (swapchain_.handle() != VK_NULL_HANDLE &&
        !pipeline_.initialize(context_, swapchain_.image_format()))
    {
        shutdown();
        return false;
    }

    initialized_ = true;
    suspended_ = swapchain_.handle() == VK_NULL_HANDLE;
    SPDLOG_INFO("Vulkan renderer initialized with two frames in flight");
    return true;
}

bool Renderer::recreate_swapchain()
{
    const SDL_WindowFlags window_flags = SDL_GetWindowFlags(window_);
    if ((window_flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) != 0)
    {
        suspended_ = true;
        return true;
    }

    int pixel_width = 0;
    int pixel_height = 0;
    if (!SDL_GetWindowSizeInPixels(window_, &pixel_width, &pixel_height))
    {
        SPDLOG_ERROR("SDL_GetWindowSizeInPixels failed: {}", SDL_GetError());
        return false;
    }
    if (pixel_width <= 0 || pixel_height <= 0)
    {
        suspended_ = true;
        return true;
    }

    context_.wait_idle();
    if (!swapchain_.recreate(context_, window_))
    {
        suspended_ = true;
        return false;
    }
    if (frame_context_.frame_count() != 0 &&
        !frame_context_.reset_swapchain_images(swapchain_.image_count()))
    {
        suspended_ = true;
        return false;
    }
    if (initialized_ &&
        (pipeline_.handle() == VK_NULL_HANDLE || pipeline_.format() != swapchain_.image_format()))
    {
        pipeline_.destroy();
        if (!pipeline_.initialize(context_, swapchain_.image_format()))
        {
            suspended_ = true;
            return false;
        }
    }
    suspended_ = false;
    return true;
}

bool Renderer::record_frame()
{
    const VkCommandBuffer command_buffer = frame_context_.command_buffer();
    if (command_buffer == VK_NULL_HANDLE ||
        !check_vk(vkResetCommandBuffer(command_buffer, 0), "vkResetCommandBuffer"))
    {
        return false;
    }

    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!check_vk(vkBeginCommandBuffer(command_buffer, &begin_info), "vkBeginCommandBuffer"))
    {
        return false;
    }

    const VkImage image = swapchain_.image(acquired_image_index_);
    const VkImageView image_view = swapchain_.image_view(acquired_image_index_);
    VkImageMemoryBarrier2 to_color{};
    to_color.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    to_color.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
    to_color.srcAccessMask = VK_ACCESS_2_NONE;
    to_color.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    to_color.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    to_color.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    to_color.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    to_color.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_color.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_color.image = image;
    to_color.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    to_color.subresourceRange.baseMipLevel = 0;
    to_color.subresourceRange.levelCount = 1;
    to_color.subresourceRange.baseArrayLayer = 0;
    to_color.subresourceRange.layerCount = 1;

    VkDependencyInfo to_color_dependency{};
    to_color_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    to_color_dependency.imageMemoryBarrierCount = 1;
    to_color_dependency.pImageMemoryBarriers = &to_color;
    vkCmdPipelineBarrier2(command_buffer, &to_color_dependency);

    VkRenderingAttachmentInfo color_attachment{};
    color_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color_attachment.imageView = image_view;
    color_attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color_attachment.clearValue.color = {{0.025F, 0.035F, 0.055F, 1.0F}};

    const VkExtent2D extent = swapchain_.extent();
    VkRenderingInfo rendering_info{};
    rendering_info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering_info.renderArea = {{0, 0}, extent};
    rendering_info.layerCount = 1;
    rendering_info.colorAttachmentCount = 1;
    rendering_info.pColorAttachments = &color_attachment;

    vkCmdBeginRendering(command_buffer, &rendering_info);
    vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.handle());
    VkViewport viewport{};
    viewport.x = 0.0F;
    viewport.y = 0.0F;
    viewport.width = static_cast<float>(extent.width);
    viewport.height = static_cast<float>(extent.height);
    viewport.minDepth = 0.0F;
    viewport.maxDepth = 1.0F;
    const VkRect2D scissor{{0, 0}, extent};
    vkCmdSetViewport(command_buffer, 0, 1, &viewport);
    vkCmdSetScissor(command_buffer, 0, 1, &scissor);
    vkCmdDraw(command_buffer, 3, 1, 0, 0);
    vkCmdEndRendering(command_buffer);

    VkImageMemoryBarrier2 to_present{};
    to_present.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    to_present.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    to_present.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    to_present.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
    to_present.dstAccessMask = VK_ACCESS_2_NONE;
    to_present.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    to_present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    to_present.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_present.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_present.image = image;
    to_present.subresourceRange = to_color.subresourceRange;

    VkDependencyInfo to_present_dependency{};
    to_present_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    to_present_dependency.imageMemoryBarrierCount = 1;
    to_present_dependency.pImageMemoryBarriers = &to_present;
    vkCmdPipelineBarrier2(command_buffer, &to_present_dependency);
    return check_vk(vkEndCommandBuffer(command_buffer), "vkEndCommandBuffer");
}

bool Renderer::begin_frame()
{
    if (!initialized_ || frame_recording_)
    {
        return false;
    }

    const SDL_WindowFlags window_flags = SDL_GetWindowFlags(window_);
    if ((window_flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) != 0)
    {
        suspended_ = true;
        return false;
    }

    int pixel_width = 0;
    int pixel_height = 0;
    if (!SDL_GetWindowSizeInPixels(window_, &pixel_width, &pixel_height))
    {
        SPDLOG_ERROR("SDL_GetWindowSizeInPixels failed: {}", SDL_GetError());
        return false;
    }
    if (pixel_width <= 0 || pixel_height <= 0)
    {
        suspended_ = true;
        return false;
    }

    const VkExtent2D current_extent = swapchain_.extent();
    if (suspended_ || current_extent.width != static_cast<std::uint32_t>(pixel_width) ||
        current_extent.height != static_cast<std::uint32_t>(pixel_height))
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

    if (!frame_context_.wait_current_frame())
    {
        return false;
    }

    const VkResult acquire_result =
        frame_context_.acquire_next_image(swapchain_.handle(), acquired_image_index_);
    if (acquire_result == VK_ERROR_OUT_OF_DATE_KHR)
    {
        static_cast<void>(recreate_swapchain());
        return false;
    }
    if (acquire_result != VK_SUCCESS && acquire_result != VK_SUBOPTIMAL_KHR)
    {
        static_cast<void>(check_vk(acquire_result, "vkAcquireNextImageKHR"));
        return false;
    }
    recreate_after_present_ = acquire_result == VK_SUBOPTIMAL_KHR;

    if (!frame_context_.wait_image(acquired_image_index_))
    {
        return false;
    }
    frame_context_.associate_image_with_current_frame(acquired_image_index_);

    if (!record_frame())
    {
        return false;
    }
    frame_recording_ = true;
    return true;
}

void Renderer::end_frame()
{
    if (!frame_recording_)
    {
        return;
    }

    const VkCommandBuffer command_buffer = frame_context_.command_buffer();
    const VkFence in_flight_fence = frame_context_.in_flight_fence();
    const VkSemaphore image_available = frame_context_.image_available_semaphore();
    const VkSemaphore render_finished =
        frame_context_.render_finished_semaphore(acquired_image_index_);

    VkSemaphoreSubmitInfo wait_info{};
    wait_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    wait_info.semaphore = image_available;
    wait_info.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkCommandBufferSubmitInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_info.commandBuffer = command_buffer;

    VkSemaphoreSubmitInfo signal_info{};
    signal_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signal_info.semaphore = render_finished;
    signal_info.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

    VkSubmitInfo2 submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit_info.waitSemaphoreInfoCount = 1;
    submit_info.pWaitSemaphoreInfos = &wait_info;
    submit_info.commandBufferInfoCount = 1;
    submit_info.pCommandBufferInfos = &command_info;
    submit_info.signalSemaphoreInfoCount = 1;
    submit_info.pSignalSemaphoreInfos = &signal_info;

    if (!check_vk(vkResetFences(context_.device(), 1, &in_flight_fence), "vkResetFences") ||
        !check_vk(vkQueueSubmit2(context_.graphics_queue(), 1, &submit_info, in_flight_fence),
                  "vkQueueSubmit2"))
    {
        frame_recording_ = false;
        return;
    }

    VkPresentInfoKHR present_info{};
    present_info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present_info.waitSemaphoreCount = 1;
    present_info.pWaitSemaphores = &render_finished;
    const VkSwapchainKHR swapchain_handle = swapchain_.handle();
    present_info.swapchainCount = 1;
    present_info.pSwapchains = &swapchain_handle;
    present_info.pImageIndices = &acquired_image_index_;

    const VkResult present_result = vkQueuePresentKHR(context_.present_queue(), &present_info);
    if (present_result == VK_ERROR_OUT_OF_DATE_KHR || present_result == VK_SUBOPTIMAL_KHR ||
        recreate_after_present_)
    {
        static_cast<void>(recreate_swapchain());
    }
    else if (present_result != VK_SUCCESS)
    {
        static_cast<void>(check_vk(present_result, "vkQueuePresentKHR"));
    }

    frame_context_.advance_frame();
    frame_recording_ = false;
    recreate_after_present_ = false;
}

void Renderer::shutdown() noexcept
{
    if (context_.device() != VK_NULL_HANDLE)
    {
        context_.wait_idle();
        upload_context_.destroy();
        pipeline_.destroy();
        swapchain_.destroy();
        frame_context_.destroy();
    }
    else
    {
        upload_context_.destroy();
        pipeline_.destroy();
        swapchain_.destroy();
        frame_context_.destroy();
    }

    context_.shutdown();
    window_ = nullptr;
    initialized_ = false;
    suspended_ = false;
    frame_recording_ = false;
    recreate_after_present_ = false;
    acquired_image_index_ = 0;
}

bool Renderer::is_suspended() const noexcept
{
    return suspended_;
}
} // namespace db::renderer
