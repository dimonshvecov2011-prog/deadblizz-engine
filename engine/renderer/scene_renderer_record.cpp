#include "core/logger.hpp"
#include "renderer/imgui_layer.hpp"
#include "renderer/scene_renderer.hpp"
#include <array>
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

bool SceneRenderer::record_frame()
{
    if (acquired_image_index_ >= swapchain_.image_count() ||
        depth_images_.size() != swapchain_.image_count() + 1U || descriptor_sets_.empty())
    {
        return false;
    }
    const VkCommandBuffer command = frame_context_.command_buffer();
    if (command == VK_NULL_HANDLE ||
        !check_vk(vkResetCommandBuffer(command, 0), "vkResetCommandBuffer"))
    {
        return false;
    }
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!check_vk(vkBeginCommandBuffer(command, &begin), "vkBeginCommandBuffer"))
    {
        return false;
    }

    const std::size_t materials = material_factors_.size();
    const std::size_t frame = frame_context_.current_frame_index();
    const VkExtent2D extent = swapchain_.extent();
    const VkImage shadow_image = depth_images_.back().handle();
    const VkImageView shadow_view = depth_images_.back().view();
    const VkExtent2D shadow_extent{ShadowSettings::MAP_SIZE, ShadowSettings::MAP_SIZE};
    const auto draw_mesh = [&](std::uint32_t mesh_id, const std::array<float, 16>& model)
    {
        if (mesh_id >= meshes_.size())
        {
            return;
        }
        const GpuMesh& mesh = meshes_[mesh_id];
        constexpr VkDeviceSize offset = 0;
        const VkBuffer vertex = mesh.vertex_buffer.handle();
        vkCmdBindVertexBuffers(command, 0, 1, &vertex, &offset);
        vkCmdBindIndexBuffer(command, mesh.index_buffer.handle(), 0, VK_INDEX_TYPE_UINT32);
        const VkDescriptorSet set = descriptor_sets_[frame * materials + mesh.material_index];
        vkCmdBindDescriptorSets(
            command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.layout(), 0, 1, &set, 0, nullptr);
        MeshPushConstants push{};
        push.model = model;
        push.base_color_factor = material_factors_[mesh.material_index];
        push.material_parameters = material_parameters_[mesh.material_index];
        vkCmdPushConstants(command,
                           pipeline_.layout(),
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0,
                           sizeof(push),
                           &push);
        vkCmdDrawIndexed(command, mesh.index_count, 1, 0, 0, 0);
    };
    const auto draw_scene = [&]()
    {
        if (use_render_instances_)
        {
            for (const RenderInstance& instance : render_instances_)
            {
                draw_mesh(instance.mesh_id, instance.model);
            }
            return;
        }
        constexpr std::array<float, 16> identity{1.0F,
                                                 0.0F,
                                                 0.0F,
                                                 0.0F,
                                                 0.0F,
                                                 1.0F,
                                                 0.0F,
                                                 0.0F,
                                                 0.0F,
                                                 0.0F,
                                                 1.0F,
                                                 0.0F,
                                                 0.0F,
                                                 0.0F,
                                                 0.0F,
                                                 1.0F};
        for (std::size_t mesh = 0; mesh < meshes_.size(); ++mesh)
        {
            draw_mesh(static_cast<std::uint32_t>(mesh), identity);
        }
    };

    VkImageMemoryBarrier2 shadow_to_depth{};
    shadow_to_depth.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    shadow_to_depth.srcStageMask = shadow_map_layout_initialized_
                                       ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT
                                       : VK_PIPELINE_STAGE_2_NONE;
    shadow_to_depth.srcAccessMask =
        shadow_map_layout_initialized_ ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT : VK_ACCESS_2_NONE;
    shadow_to_depth.dstStageMask =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    shadow_to_depth.dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    shadow_to_depth.oldLayout = shadow_map_layout_initialized_
                                    ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                                    : VK_IMAGE_LAYOUT_UNDEFINED;
    shadow_to_depth.newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    shadow_to_depth.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    shadow_to_depth.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    shadow_to_depth.image = shadow_image;
    shadow_to_depth.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    VkDependencyInfo shadow_begin_dependency{};
    shadow_begin_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    shadow_begin_dependency.imageMemoryBarrierCount = 1;
    shadow_begin_dependency.pImageMemoryBarriers = &shadow_to_depth;
    vkCmdPipelineBarrier2(command, &shadow_begin_dependency);

    VkRenderingAttachmentInfo shadow_depth{};
    shadow_depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    shadow_depth.imageView = shadow_view;
    shadow_depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    shadow_depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    shadow_depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    shadow_depth.clearValue.depthStencil = {1.0F, 0};
    VkRenderingInfo shadow_rendering{};
    shadow_rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    shadow_rendering.renderArea = {{0, 0}, shadow_extent};
    shadow_rendering.layerCount = 1;
    shadow_rendering.pDepthAttachment = &shadow_depth;
    vkCmdBeginRendering(command, &shadow_rendering);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.shadow_handle());
    const VkViewport shadow_viewport{0.0F,
                                     0.0F,
                                     static_cast<float>(shadow_extent.width),
                                     static_cast<float>(shadow_extent.height),
                                     0.0F,
                                     1.0F};
    const VkRect2D shadow_scissor{{0, 0}, shadow_extent};
    vkCmdSetViewport(command, 0, 1, &shadow_viewport);
    vkCmdSetScissor(command, 0, 1, &shadow_scissor);
    draw_scene();
    vkCmdEndRendering(command);

    VkImageMemoryBarrier2 shadow_to_sample{};
    shadow_to_sample.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    shadow_to_sample.srcStageMask =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    shadow_to_sample.srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    shadow_to_sample.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    shadow_to_sample.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    shadow_to_sample.oldLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    shadow_to_sample.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    shadow_to_sample.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    shadow_to_sample.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    shadow_to_sample.image = shadow_image;
    shadow_to_sample.subresourceRange = shadow_to_depth.subresourceRange;
    VkDependencyInfo shadow_end_dependency{};
    shadow_end_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    shadow_end_dependency.imageMemoryBarrierCount = 1;
    shadow_end_dependency.pImageMemoryBarriers = &shadow_to_sample;
    vkCmdPipelineBarrier2(command, &shadow_end_dependency);
    shadow_map_layout_initialized_ = true;

    const VkImage color_image = swapchain_.image(acquired_image_index_);
    const VkImageView color_view = swapchain_.image_view(acquired_image_index_);
    VkImageMemoryBarrier2 color_barrier{};
    color_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    color_barrier.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    color_barrier.srcAccessMask = VK_ACCESS_2_NONE;
    color_barrier.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    color_barrier.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    color_barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color_barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    color_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    color_barrier.image = color_image;
    color_barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageMemoryBarrier2 depth_barrier{};
    depth_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    depth_barrier.srcStageMask =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    depth_barrier.srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    depth_barrier.dstStageMask =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    depth_barrier.dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                  VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    depth_barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depth_barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    depth_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    depth_barrier.image = depth_images_[acquired_image_index_].handle();
    depth_barrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    const std::array barriers{color_barrier, depth_barrier};
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = static_cast<std::uint32_t>(barriers.size());
    dependency.pImageMemoryBarriers = barriers.data();
    vkCmdPipelineBarrier2(command, &dependency);

    VkRenderingAttachmentInfo color{};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = color_view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue.color = {{0.025F, 0.035F, 0.055F, 1.0F}};
    VkRenderingAttachmentInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depth.imageView = depth_images_[acquired_image_index_].view();
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.clearValue.depthStencil = {1.0F, 0};
    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{0, 0}, extent};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    rendering.pDepthAttachment = &depth;
    vkCmdBeginRendering(command, &rendering);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.handle());
    const VkViewport viewport{0.0F,
                              0.0F,
                              static_cast<float>(extent.width),
                              static_cast<float>(extent.height),
                              0.0F,
                              1.0F};
    const VkRect2D scissor{{0, 0}, extent};
    vkCmdSetViewport(command, 0, 1, &viewport);
    vkCmdSetScissor(command, 0, 1, &scissor);
    draw_scene();
    vkCmdEndRendering(command);

    VkImageMemoryBarrier2 scene_to_overlay{};
    scene_to_overlay.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    scene_to_overlay.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    scene_to_overlay.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    scene_to_overlay.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    scene_to_overlay.dstAccessMask =
        VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    scene_to_overlay.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    scene_to_overlay.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    scene_to_overlay.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    scene_to_overlay.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    scene_to_overlay.image = color_image;
    scene_to_overlay.subresourceRange = color_barrier.subresourceRange;
    VkDependencyInfo scene_to_overlay_dependency{};
    scene_to_overlay_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    scene_to_overlay_dependency.imageMemoryBarrierCount = 1;
    scene_to_overlay_dependency.pImageMemoryBarriers = &scene_to_overlay;
    vkCmdPipelineBarrier2(command, &scene_to_overlay_dependency);

    VkRenderingAttachmentInfo overlay_color{};
    overlay_color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    overlay_color.imageView = color_view;
    overlay_color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    overlay_color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    overlay_color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo overlay{};
    overlay.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    overlay.renderArea = {{0, 0}, extent};
    overlay.layerCount = 1;
    overlay.colorAttachmentCount = 1;
    overlay.pColorAttachments = &overlay_color;
    vkCmdBeginRendering(command, &overlay);
    imgui_layer_.render_draw_data(command);
    vkCmdEndRendering(command);

    VkImageMemoryBarrier2 present{};
    present.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    present.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    present.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    present.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
    present.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    present.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    present.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    present.image = color_image;
    present.subresourceRange = color_barrier.subresourceRange;
    VkDependencyInfo present_dependency{};
    present_dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    present_dependency.imageMemoryBarrierCount = 1;
    present_dependency.pImageMemoryBarriers = &present;
    vkCmdPipelineBarrier2(command, &present_dependency);
    return check_vk(vkEndCommandBuffer(command), "vkEndCommandBuffer");
}

} // namespace db::renderer
