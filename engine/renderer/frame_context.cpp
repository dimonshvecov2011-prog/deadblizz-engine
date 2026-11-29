#include "renderer/frame_context.hpp"

#include "core/logger.hpp"

#include <array>
#include <limits>
#include <vector>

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

FrameContext::~FrameContext()
{
    destroy();
}

bool FrameContext::initialize(VulkanContext& context, std::size_t frames_in_flight)
{
    destroy();
    if (context.device() == VK_NULL_HANDLE || frames_in_flight == 0 ||
        frames_in_flight > std::numeric_limits<std::uint32_t>::max())
    {
        SPDLOG_ERROR("Cannot initialize frame resources with an invalid device or frame count");
        return false;
    }

    device_ = context.device();
    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_info.queueFamilyIndex = context.graphics_queue_family();
    if (!check_vk(vkCreateCommandPool(device_, &pool_info, nullptr, &command_pool_),
                  "vkCreateCommandPool"))
    {
        destroy();
        return false;
    }

    command_buffers_.resize(frames_in_flight, VK_NULL_HANDLE);
    VkCommandBufferAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate_info.commandPool = command_pool_;
    allocate_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate_info.commandBufferCount = static_cast<std::uint32_t>(command_buffers_.size());
    if (!check_vk(vkAllocateCommandBuffers(device_, &allocate_info, command_buffers_.data()),
                  "vkAllocateCommandBuffers"))
    {
        destroy();
        return false;
    }

    image_available_semaphores_.assign(frames_in_flight, VK_NULL_HANDLE);
    in_flight_fences_.assign(frames_in_flight, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo semaphore_info{};
    semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (std::size_t index = 0; index < frames_in_flight; ++index)
    {
        if (!check_vk(vkCreateSemaphore(
                          device_, &semaphore_info, nullptr, &image_available_semaphores_[index]),
                      "vkCreateSemaphore(image available)") ||
            !check_vk(vkCreateFence(device_, &fence_info, nullptr, &in_flight_fences_[index]),
                      "vkCreateFence"))
        {
            destroy();
            return false;
        }
    }
    current_frame_ = 0;
    return true;
}

bool FrameContext::reset_swapchain_images(std::size_t image_count)
{
    if (device_ == VK_NULL_HANDLE || image_count == 0 ||
        image_count > std::numeric_limits<std::uint32_t>::max())
    {
        SPDLOG_ERROR("Cannot create presentation synchronization without swapchain images");
        return false;
    }

    for (VkSemaphore semaphore : render_finished_semaphores_)
    {
        if (semaphore != VK_NULL_HANDLE)
        {
            vkDestroySemaphore(device_, semaphore, nullptr);
        }
    }
    render_finished_semaphores_.clear();
    images_in_flight_.clear();

    render_finished_semaphores_.assign(image_count, VK_NULL_HANDLE);
    images_in_flight_.assign(image_count, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo semaphore_info{};
    semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (VkSemaphore& semaphore : render_finished_semaphores_)
    {
        if (!check_vk(vkCreateSemaphore(device_, &semaphore_info, nullptr, &semaphore),
                      "vkCreateSemaphore(render finished)"))
        {
            for (VkSemaphore created : render_finished_semaphores_)
            {
                if (created != VK_NULL_HANDLE)
                {
                    vkDestroySemaphore(device_, created, nullptr);
                }
            }
            render_finished_semaphores_.clear();
            images_in_flight_.clear();
            return false;
        }
    }
    return true;
}

void FrameContext::destroy() noexcept
{
    if (device_ != VK_NULL_HANDLE)
    {
        for (VkSemaphore semaphore : render_finished_semaphores_)
        {
            if (semaphore != VK_NULL_HANDLE)
            {
                vkDestroySemaphore(device_, semaphore, nullptr);
            }
        }
        for (VkSemaphore semaphore : image_available_semaphores_)
        {
            if (semaphore != VK_NULL_HANDLE)
            {
                vkDestroySemaphore(device_, semaphore, nullptr);
            }
        }
        for (VkFence fence : in_flight_fences_)
        {
            if (fence != VK_NULL_HANDLE)
            {
                vkDestroyFence(device_, fence, nullptr);
            }
        }
        if (command_pool_ != VK_NULL_HANDLE)
        {
            vkDestroyCommandPool(device_, command_pool_, nullptr);
        }
    }
    command_pool_ = VK_NULL_HANDLE;
    command_buffers_.clear();
    image_available_semaphores_.clear();
    in_flight_fences_.clear();
    render_finished_semaphores_.clear();
    images_in_flight_.clear();
    device_ = VK_NULL_HANDLE;
    current_frame_ = 0;
}

bool FrameContext::wait_current_frame() const
{
    if (device_ == VK_NULL_HANDLE || current_frame_ >= in_flight_fences_.size())
    {
        return false;
    }
    return check_vk(
        vkWaitForFences(device_, 1, &in_flight_fences_[current_frame_], VK_TRUE, UINT64_MAX),
        "vkWaitForFences");
}

VkResult FrameContext::acquire_next_image(VkSwapchainKHR swapchain,
                                          std::uint32_t& image_index) const
{
    if (device_ == VK_NULL_HANDLE || current_frame_ >= image_available_semaphores_.size() ||
        swapchain == VK_NULL_HANDLE)
    {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    return vkAcquireNextImageKHR(device_,
                                 swapchain,
                                 UINT64_MAX,
                                 image_available_semaphores_[current_frame_],
                                 VK_NULL_HANDLE,
                                 &image_index);
}

bool FrameContext::wait_image(std::uint32_t image_index) const
{
    if (device_ == VK_NULL_HANDLE || image_index >= images_in_flight_.size())
    {
        return false;
    }
    const VkFence image_fence = images_in_flight_[image_index];
    if (image_fence == VK_NULL_HANDLE)
    {
        return true;
    }
    return check_vk(vkWaitForFences(device_, 1, &image_fence, VK_TRUE, UINT64_MAX),
                    "vkWaitForFences(swapchain image)");
}

void FrameContext::associate_image_with_current_frame(std::uint32_t image_index) noexcept
{
    if (image_index < images_in_flight_.size() && current_frame_ < in_flight_fences_.size())
    {
        images_in_flight_[image_index] = in_flight_fences_[current_frame_];
    }
}

void FrameContext::advance_frame() noexcept
{
    if (!command_buffers_.empty())
    {
        current_frame_ = (current_frame_ + 1) % command_buffers_.size();
    }
}

VkCommandBuffer FrameContext::command_buffer() const noexcept
{
    return current_frame_ < command_buffers_.size() ? command_buffers_[current_frame_]
                                                    : VK_NULL_HANDLE;
}

VkSemaphore FrameContext::image_available_semaphore() const noexcept
{
    return current_frame_ < image_available_semaphores_.size()
               ? image_available_semaphores_[current_frame_]
               : VK_NULL_HANDLE;
}

VkSemaphore FrameContext::render_finished_semaphore(std::uint32_t image_index) const noexcept
{
    return image_index < render_finished_semaphores_.size()
               ? render_finished_semaphores_[image_index]
               : VK_NULL_HANDLE;
}

VkFence FrameContext::in_flight_fence() const noexcept
{
    return current_frame_ < in_flight_fences_.size() ? in_flight_fences_[current_frame_]
                                                     : VK_NULL_HANDLE;
}

std::size_t FrameContext::current_frame_index() const noexcept
{
    return current_frame_;
}

std::size_t FrameContext::frame_count() const noexcept
{
    return command_buffers_.size();
}
} // namespace db::renderer
