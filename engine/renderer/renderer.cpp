#include "renderer/renderer.hpp"

#include "core/logger.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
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

bool read_shader(const char* file_name, std::vector<char>& bytes)
{
    const char* base_path = SDL_GetBasePath();
    if (base_path == nullptr)
    {
        SPDLOG_ERROR("SDL_GetBasePath failed: {}", SDL_GetError());
        return false;
    }

    const std::filesystem::path shader_path =
        std::filesystem::path(base_path) / "shaders" / file_name;

    std::ifstream file(shader_path, std::ios::binary | std::ios::ate);
    if (!file)
    {
        SPDLOG_ERROR("Could not open shader file {}", shader_path.string());
        return false;
    }

    const std::streamsize size = file.tellg();
    if (size <= 0 || size % static_cast<std::streamsize>(sizeof(std::uint32_t)) != 0)
    {
        SPDLOG_ERROR("Shader file {} is empty or not valid SPIR-V", shader_path.string());
        return false;
    }

    bytes.resize(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    if (!file.read(bytes.data(), size))
    {
        SPDLOG_ERROR("Could not read shader file {}", shader_path.string());
        return false;
    }
    return true;
}

VkShaderModule create_shader_module(VkDevice device, const std::vector<char>& code)
{
    VkShaderModuleCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    create_info.codeSize = code.size();
    create_info.pCode = reinterpret_cast<const std::uint32_t*>(code.data());

    VkShaderModule module = VK_NULL_HANDLE;
    if (!check_vk(vkCreateShaderModule(device, &create_info, nullptr, &module),
                  "vkCreateShaderModule"))
    {
        return VK_NULL_HANDLE;
    }
    return module;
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

    if (!context_.initialize(window_) || !recreate_swapchain() || !create_command_resources() ||
        !create_graphics_pipeline())
    {
        shutdown();
        return false;
    }

    images_in_flight_.assign(swapchain_.image_count(), VK_NULL_HANDLE);
    initialized_ = true;
    suspended_ = false;
    SPDLOG_INFO("Vulkan renderer initialized with two frames in flight");
    return true;
}

bool Renderer::create_command_resources()
{
    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_info.queueFamilyIndex = context_.graphics_queue_family();
    if (!check_vk(vkCreateCommandPool(context_.device(), &pool_info, nullptr, &command_pool_),
                  "vkCreateCommandPool"))
    {
        return false;
    }

    std::array<VkCommandBuffer, 2> command_buffers{};
    VkCommandBufferAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate_info.commandPool = command_pool_;
    allocate_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate_info.commandBufferCount = static_cast<std::uint32_t>(command_buffers.size());
    if (!check_vk(
            vkAllocateCommandBuffers(context_.device(), &allocate_info, command_buffers.data()),
            "vkAllocateCommandBuffers"))
    {
        return false;
    }

    VkSemaphoreCreateInfo semaphore_info{};

    semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (std::size_t index = 0; index < frames_.size(); ++index)
    {
        FrameResources& frame = frames_[index];
        frame.command_buffer = command_buffers[index];
        if (!check_vk(vkCreateSemaphore(
                          context_.device(), &semaphore_info, nullptr, &frame.image_available),
                      "vkCreateSemaphore(image available)") ||
            !check_vk(vkCreateFence(context_.device(), &fence_info, nullptr, &frame.in_flight),
                      "vkCreateFence"))
        {
            return false;
        }
    }
    return true;
}

bool Renderer::create_render_finished_semaphores()
{
    if (swapchain_.image_count() == 0)
    {
        SPDLOG_ERROR("Cannot create presentation semaphores without swapchain images");
        return false;
    }

    VkSemaphoreCreateInfo semaphore_info{};
    semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    render_finished_semaphores_.assign(swapchain_.image_count(), VK_NULL_HANDLE);
    for (VkSemaphore& semaphore : render_finished_semaphores_)
    {
        if (!check_vk(vkCreateSemaphore(context_.device(), &semaphore_info, nullptr, &semaphore),
                      "vkCreateSemaphore(render finished)"))
        {
            destroy_render_finished_semaphores();
            return false;
        }
    }
    return true;
}

bool Renderer::create_graphics_pipeline()
{
    std::vector<char> vertex_code;
    std::vector<char> fragment_code;
    if (!read_shader("triangle.vert.spv", vertex_code) ||
        !read_shader("triangle.frag.spv", fragment_code))
    {
        return false;
    }

    const VkShaderModule vertex_module = create_shader_module(context_.device(), vertex_code);
    const VkShaderModule fragment_module = create_shader_module(context_.device(), fragment_code);
    if (vertex_module == VK_NULL_HANDLE || fragment_module == VK_NULL_HANDLE)
    {
        if (vertex_module != VK_NULL_HANDLE)
        {
            vkDestroyShaderModule(context_.device(), vertex_module, nullptr);
        }
        if (fragment_module != VK_NULL_HANDLE)
        {
            vkDestroyShaderModule(context_.device(), fragment_module, nullptr);
        }
        return false;
    }

    const std::array shader_stages{
        VkPipelineShaderStageCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                        nullptr,
                                        0,
                                        VK_SHADER_STAGE_VERTEX_BIT,
                                        vertex_module,
                                        "main",
                                        nullptr},
        VkPipelineShaderStageCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                        nullptr,
                                        0,
                                        VK_SHADER_STAGE_FRAGMENT_BIT,
                                        fragment_module,
                                        "main",
                                        nullptr}};

    VkPipelineVertexInputStateCreateInfo vertex_input{};

    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo input_assembly{};
    input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewport_state{};

    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    viewport_state.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterization{};

    rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterization.polygonMode = VK_POLYGON_MODE_FILL;
    rasterization.cullMode = VK_CULL_MODE_NONE;
    rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterization.lineWidth = 1.0F;

    VkPipelineMultisampleStateCreateInfo multisample{};

    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState color_blend_attachment{};
    color_blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo color_blend{};
    color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &color_blend_attachment;

    constexpr std::array dynamic_states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic_state{};
    dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic_state.dynamicStateCount = static_cast<std::uint32_t>(dynamic_states.size());
    dynamic_state.pDynamicStates = dynamic_states.data();

    VkPipelineLayoutCreateInfo layout_info{};

    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    const bool layout_created = check_vk(
        vkCreatePipelineLayout(context_.device(), &layout_info, nullptr, &pipeline_layout_),
        "vkCreatePipelineLayout");
    if (!layout_created)
    {
        vkDestroyShaderModule(context_.device(), fragment_module, nullptr);
        vkDestroyShaderModule(context_.device(), vertex_module, nullptr);
        return false;
    }

    const VkFormat color_format = swapchain_.image_format();
    VkPipelineRenderingCreateInfo rendering_info{};
    rendering_info.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering_info.colorAttachmentCount = 1;
    rendering_info.pColorAttachmentFormats = &color_format;

    VkGraphicsPipelineCreateInfo pipeline_info{};

    pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline_info.pNext = &rendering_info;
    pipeline_info.stageCount = static_cast<std::uint32_t>(shader_stages.size());
    pipeline_info.pStages = shader_stages.data();
    pipeline_info.pVertexInputState = &vertex_input;
    pipeline_info.pInputAssemblyState = &input_assembly;
    pipeline_info.pViewportState = &viewport_state;
    pipeline_info.pRasterizationState = &rasterization;
    pipeline_info.pMultisampleState = &multisample;
    pipeline_info.pColorBlendState = &color_blend;
    pipeline_info.pDynamicState = &dynamic_state;
    pipeline_info.layout = pipeline_layout_;

    const bool pipeline_created =
        check_vk(vkCreateGraphicsPipelines(
                     context_.device(), VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline_),
                 "vkCreateGraphicsPipelines");
    vkDestroyShaderModule(context_.device(), fragment_module, nullptr);
    vkDestroyShaderModule(context_.device(), vertex_module, nullptr);
    if (!pipeline_created)
    {
        vkDestroyPipelineLayout(context_.device(), pipeline_layout_, nullptr);
        pipeline_layout_ = VK_NULL_HANDLE;
        return false;
    }
    pipeline_format_ = color_format;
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
    destroy_render_finished_semaphores();
    if (!swapchain_.recreate(context_, window_))
    {
        suspended_ = true;
        return false;
    }
    if (!create_render_finished_semaphores())
    {
        suspended_ = true;
        return false;
    }
    images_in_flight_.assign(swapchain_.image_count(), VK_NULL_HANDLE);
    if (initialized_ &&
        (pipeline_ == VK_NULL_HANDLE || pipeline_format_ != swapchain_.image_format()))
    {
        destroy_graphics_pipeline();
        if (!create_graphics_pipeline())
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
    FrameResources& frame = frames_[current_frame_];
    if (!check_vk(vkResetCommandBuffer(frame.command_buffer, 0), "vkResetCommandBuffer"))
    {
        return false;
    }

    VkCommandBufferBeginInfo begin_info{};

    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!check_vk(vkBeginCommandBuffer(frame.command_buffer, &begin_info), "vkBeginCommandBuffer"))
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
    vkCmdPipelineBarrier2(frame.command_buffer, &to_color_dependency);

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

    vkCmdBeginRendering(frame.command_buffer, &rendering_info);
    vkCmdBindPipeline(frame.command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    VkViewport viewport{};
    viewport.x = 0.0F;
    viewport.y = 0.0F;
    viewport.width = static_cast<float>(extent.width);
    viewport.height = static_cast<float>(extent.height);
    viewport.minDepth = 0.0F;
    viewport.maxDepth = 1.0F;
    const VkRect2D scissor{{0, 0}, extent};
    vkCmdSetViewport(frame.command_buffer, 0, 1, &viewport);
    vkCmdSetScissor(frame.command_buffer, 0, 1, &scissor);
    vkCmdDraw(frame.command_buffer, 3, 1, 0, 0);
    vkCmdEndRendering(frame.command_buffer);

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
    vkCmdPipelineBarrier2(frame.command_buffer, &to_present_dependency);
    return check_vk(vkEndCommandBuffer(frame.command_buffer), "vkEndCommandBuffer");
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

    FrameResources& frame = frames_[current_frame_];
    if (!check_vk(vkWaitForFences(context_.device(), 1, &frame.in_flight, VK_TRUE, UINT64_MAX),
                  "vkWaitForFences"))
    {
        return false;
    }

    const VkResult acquire_result = vkAcquireNextImageKHR(context_.device(),
                                                          swapchain_.handle(),
                                                          UINT64_MAX,
                                                          frame.image_available,
                                                          VK_NULL_HANDLE,
                                                          &acquired_image_index_);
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

    if (acquired_image_index_ < images_in_flight_.size() &&
        images_in_flight_[acquired_image_index_] != VK_NULL_HANDLE)
    {
        const VkFence image_fence = images_in_flight_[acquired_image_index_];
        if (!check_vk(vkWaitForFences(context_.device(), 1, &image_fence, VK_TRUE, UINT64_MAX),
                      "vkWaitForFences(swapchain image)"))
        {
            return false;
        }
    }
    images_in_flight_[acquired_image_index_] = frame.in_flight;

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

    FrameResources& frame = frames_[current_frame_];
    VkSemaphoreSubmitInfo wait_info{};
    wait_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    wait_info.semaphore = frame.image_available;
    wait_info.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkCommandBufferSubmitInfo command_info{};

    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_info.commandBuffer = frame.command_buffer;

    VkSemaphoreSubmitInfo signal_info{};

    signal_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signal_info.semaphore = render_finished_semaphores_[acquired_image_index_];
    signal_info.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

    VkSubmitInfo2 submit_info{};

    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit_info.waitSemaphoreInfoCount = 1;
    submit_info.pWaitSemaphoreInfos = &wait_info;
    submit_info.commandBufferInfoCount = 1;
    submit_info.pCommandBufferInfos = &command_info;
    submit_info.signalSemaphoreInfoCount = 1;
    submit_info.pSignalSemaphoreInfos = &signal_info;

    if (!check_vk(vkResetFences(context_.device(), 1, &frame.in_flight), "vkResetFences") ||
        !check_vk(vkQueueSubmit2(context_.graphics_queue(), 1, &submit_info, frame.in_flight),
                  "vkQueueSubmit2"))
    {
        frame_recording_ = false;
        return;
    }

    VkPresentInfoKHR present_info{};

    present_info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present_info.waitSemaphoreCount = 1;
    const VkSemaphore render_finished = render_finished_semaphores_[acquired_image_index_];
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

    current_frame_ = (current_frame_ + 1) % frames_.size();
    frame_recording_ = false;
    recreate_after_present_ = false;
}

void Renderer::destroy_graphics_pipeline() noexcept
{
    if (context_.device() == VK_NULL_HANDLE)
    {
        pipeline_ = VK_NULL_HANDLE;
        pipeline_layout_ = VK_NULL_HANDLE;
        pipeline_format_ = VK_FORMAT_UNDEFINED;
        return;
    }
    if (pipeline_ != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(context_.device(), pipeline_, nullptr);
        pipeline_ = VK_NULL_HANDLE;
    }
    if (pipeline_layout_ != VK_NULL_HANDLE)
    {
        vkDestroyPipelineLayout(context_.device(), pipeline_layout_, nullptr);
        pipeline_layout_ = VK_NULL_HANDLE;
    }
    pipeline_format_ = VK_FORMAT_UNDEFINED;
}

void Renderer::destroy_render_finished_semaphores() noexcept
{
    if (context_.device() != VK_NULL_HANDLE)
    {
        for (VkSemaphore semaphore : render_finished_semaphores_)
        {
            if (semaphore != VK_NULL_HANDLE)
            {
                vkDestroySemaphore(context_.device(), semaphore, nullptr);
            }
        }
    }
    render_finished_semaphores_.clear();
}

void Renderer::shutdown() noexcept
{
    if (context_.device() != VK_NULL_HANDLE)
    {
        context_.wait_idle();
        destroy_graphics_pipeline();
        destroy_render_finished_semaphores();
        swapchain_.destroy();
        for (FrameResources& frame : frames_)
        {
            if (frame.image_available != VK_NULL_HANDLE)
            {
                vkDestroySemaphore(context_.device(), frame.image_available, nullptr);
                frame.image_available = VK_NULL_HANDLE;
            }
            if (frame.in_flight != VK_NULL_HANDLE)
            {
                vkDestroyFence(context_.device(), frame.in_flight, nullptr);
                frame.in_flight = VK_NULL_HANDLE;
            }
            frame.command_buffer = VK_NULL_HANDLE;
        }
        if (command_pool_ != VK_NULL_HANDLE)
        {
            vkDestroyCommandPool(context_.device(), command_pool_, nullptr);
            command_pool_ = VK_NULL_HANDLE;
        }
    }
    else
    {
        swapchain_.destroy();
    }

    context_.shutdown();
    images_in_flight_.clear();
    window_ = nullptr;
    initialized_ = false;
    suspended_ = false;
    frame_recording_ = false;
    recreate_after_present_ = false;
    current_frame_ = 0;
}

bool Renderer::is_suspended() const noexcept
{
    return suspended_;
}
} // namespace db::renderer
