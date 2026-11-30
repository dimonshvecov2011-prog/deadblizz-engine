#include "core/logger.hpp"
#include "renderer/imgui_layer.hpp"
#include "renderer/scene_renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <vector>

namespace db::renderer
{
namespace
{
constexpr VkFormat DEPTH_FORMAT = VK_FORMAT_D32_SFLOAT;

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

bool SceneRenderer::initialize_scene()
{
    if (scene_ready_)
    {
        return true;
    }
    if (swapchain_.handle() == VK_NULL_HANDLE || depth_images_.empty() || !initialize_pipeline() ||
        !initialize_fallback_assets() || !create_sampler_and_descriptors() ||
        !imgui_layer_.initialize(window_, context_, swapchain_))
    {
        return false;
    }
    scene_ready_ = true;
    return true;
}

bool SceneRenderer::initialize_pipeline()
{
    const char* raw_base_path = SDL_GetBasePath();
    if (raw_base_path == nullptr)
    {
        SPDLOG_ERROR("SDL_GetBasePath failed while locating shaders: {}", SDL_GetError());
        return false;
    }
    const std::filesystem::path base_path(raw_base_path);
    return pipeline_.initialize(
        context_, swapchain_.image_format(), DEPTH_FORMAT, base_path / "shaders");
}

void SceneRenderer::destroy_descriptors() noexcept
{
    descriptor_sets_.clear();
    if (context_.device() != VK_NULL_HANDLE && descriptor_pool_ != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorPool(context_.device(), descriptor_pool_, nullptr);
    }
    descriptor_pool_ = VK_NULL_HANDLE;
}

bool SceneRenderer::create_sampler_and_descriptors()
{
    if (pipeline_.handle() == VK_NULL_HANDLE || textures_.empty() || material_factors_.empty() ||
        material_parameters_.size() != material_factors_.size() ||
        material_texture_indices_.size() != material_factors_.size() || !shadow_map_created_ ||
        depth_images_.size() != swapchain_.image_count() + 1U)
    {
        return false;
    }
    if (sampler_ == VK_NULL_HANDLE)
    {
        VkSamplerCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        info.magFilter = VK_FILTER_LINEAR;
        info.minFilter = VK_FILTER_LINEAR;
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.anisotropyEnable = context_.sampler_anisotropy_enabled() ? VK_TRUE : VK_FALSE;
        info.maxAnisotropy = context_.max_sampler_anisotropy();
        info.compareEnable = VK_FALSE;
        info.compareOp = VK_COMPARE_OP_ALWAYS;
        info.minLod = 0.0F;
        info.maxLod = VK_LOD_CLAMP_NONE;
        info.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
        if (!check_vk(vkCreateSampler(context_.device(), &info, nullptr, &sampler_),
                      "vkCreateSampler"))
        {
            return false;
        }
    }
    if (shadow_sampler_ == VK_NULL_HANDLE)
    {
        VkSamplerCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        info.magFilter = VK_FILTER_NEAREST;
        info.minFilter = VK_FILTER_NEAREST;
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        info.anisotropyEnable = VK_FALSE;
        info.compareEnable = VK_FALSE;
        info.compareOp = VK_COMPARE_OP_ALWAYS;
        info.minLod = 0.0F;
        info.maxLod = 0.0F;
        info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        if (!check_vk(vkCreateSampler(context_.device(), &info, nullptr, &shadow_sampler_),
                      "vkCreateSampler(shadow)"))
        {
            return false;
        }
    }

    const std::size_t frames = frame_context_.frame_count();
    const std::size_t materials = material_factors_.size();
    if (frames == 0 || materials == 0 ||
        frames > std::numeric_limits<std::uint32_t>::max() / materials ||
        frames * materials > std::numeric_limits<std::uint32_t>::max() / 2U)
    {
        SPDLOG_ERROR("Invalid per-frame material descriptor set count");
        return false;
    }
    for (const std::uint32_t texture_index : material_texture_indices_)
    {
        if (texture_index >= textures_.size())
        {
            SPDLOG_ERROR("Material references missing GPU texture {}", texture_index);
            return false;
        }
    }
    if (frame_resources_.size() != frames)
    {
        std::vector<FrameResources> new_resources;
        new_resources.reserve(frames);
        for (std::size_t frame = 0; frame < frames; ++frame)
        {
            VkBufferCreateInfo buffer_info{};
            buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            buffer_info.size = sizeof(SceneUniform);
            buffer_info.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
            buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            VmaAllocationCreateInfo allocation_info{};
            allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
            allocation_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
            allocation_info.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
            allocation_info.preferredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            FrameResources resource;
            if (!resource.uniform_buffer.create(context_.allocator(), buffer_info, allocation_info))
            {
                return false;
            }
            VmaAllocationInfo allocation{};
            vmaGetAllocationInfo(
                context_.allocator(), resource.uniform_buffer.allocation(), &allocation);
            resource.mapped_uniform = allocation.pMappedData;
            if (resource.mapped_uniform == nullptr &&
                !check_vk(vmaMapMemory(context_.allocator(),
                                       resource.uniform_buffer.allocation(),
                                       &resource.mapped_uniform),
                          "vmaMapMemory(scene uniform)"))
            {
                return false;
            }
            new_resources.push_back(std::move(resource));
        }
        frame_resources_ = std::move(new_resources);
    }

    const std::uint32_t set_count = static_cast<std::uint32_t>(frames * materials);
    const std::array pool_sizes{
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, set_count},
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, set_count * 2U}};
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = set_count;
    pool_info.poolSizeCount = static_cast<std::uint32_t>(pool_sizes.size());
    pool_info.pPoolSizes = pool_sizes.data();
    VkDescriptorPool new_pool = VK_NULL_HANDLE;
    if (!check_vk(vkCreateDescriptorPool(context_.device(), &pool_info, nullptr, &new_pool),
                  "vkCreateDescriptorPool(scene)"))
    {
        return false;
    }
    const auto discard_new_pool = [this, &new_pool]()
    {
        if (new_pool != VK_NULL_HANDLE)
        {
            vkDestroyDescriptorPool(context_.device(), new_pool, nullptr);
            new_pool = VK_NULL_HANDLE;
        }
    };
    std::vector<VkDescriptorSetLayout> layouts(set_count, pipeline_.descriptor_set_layout());
    std::vector<VkDescriptorSet> new_sets(set_count);
    VkDescriptorSetAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate_info.descriptorPool = new_pool;
    allocate_info.descriptorSetCount = set_count;
    allocate_info.pSetLayouts = layouts.data();
    if (!check_vk(vkAllocateDescriptorSets(context_.device(), &allocate_info, new_sets.data()),
                  "vkAllocateDescriptorSets(scene)"))
    {
        discard_new_pool();
        return false;
    }
    for (std::size_t frame = 0; frame < frames; ++frame)
    {
        for (std::size_t material = 0; material < materials; ++material)
        {
            const VkDescriptorSet descriptor_set = new_sets[frame * materials + material];
            const VkDescriptorBufferInfo buffer_info{
                frame_resources_[frame].uniform_buffer.handle(), 0, sizeof(SceneUniform)};
            VkDescriptorImageInfo image_info{};
            image_info.sampler = sampler_;
            image_info.imageView = textures_[material_texture_indices_[material]].view();
            image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkDescriptorImageInfo shadow_image_info{};
            shadow_image_info.sampler = shadow_sampler_;
            shadow_image_info.imageView = depth_images_.back().view();
            shadow_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            const std::array writes{VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                                         nullptr,
                                                         descriptor_set,
                                                         0,
                                                         0,
                                                         1,
                                                         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                                                         nullptr,
                                                         &buffer_info,
                                                         nullptr},
                                    VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                                         nullptr,
                                                         descriptor_set,
                                                         1,
                                                         0,
                                                         1,
                                                         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                         &image_info,
                                                         nullptr,
                                                         nullptr},
                                    VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                                         nullptr,
                                                         descriptor_set,
                                                         2,
                                                         0,
                                                         1,
                                                         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                                         &shadow_image_info,
                                                         nullptr,
                                                         nullptr}};
            vkUpdateDescriptorSets(context_.device(),
                                   static_cast<std::uint32_t>(writes.size()),
                                   writes.data(),
                                   0,
                                   nullptr);
        }
    }
    destroy_descriptors();
    descriptor_pool_ = new_pool;
    new_pool = VK_NULL_HANDLE;
    descriptor_sets_ = std::move(new_sets);
    return true;
}

bool SceneRenderer::update_uniform(FrameSettings& settings)
{
    const std::size_t frame = frame_context_.current_frame_index();
    if (frame >= frame_resources_.size() || frame_resources_[frame].mapped_uniform == nullptr)
    {
        return false;
    }
    use_render_instances_ = settings.use_render_instances;
    render_instances_ = settings.render_instances;
    SceneUniform uniform{};
    std::array<float, 3> camera{};
    uniform.view_projection = make_view_projection(settings, swapchain_.extent(), camera);
    uniform.light_view_projection = make_shadow_view_projection(settings, swapchain_.extent());
    const float direction_length =
        std::sqrt(settings.light.direction[0] * settings.light.direction[0] +
                  settings.light.direction[1] * settings.light.direction[1] +
                  settings.light.direction[2] * settings.light.direction[2]);
    const float direction_scale =
        direction_length <= std::numeric_limits<float>::epsilon() ? 0.0F : 1.0F / direction_length;
    uniform.light_direction =
        direction_scale == 0.0F
            ? std::array<float, 4>{0.0F, 1.0F, 0.0F, 0.0F}
            : std::array<float, 4>{settings.light.direction[0] * direction_scale,
                                   settings.light.direction[1] * direction_scale,
                                   settings.light.direction[2] * direction_scale,
                                   0.0F};
    uniform.light_color_ambient = {settings.light.color[0],
                                   settings.light.color[1],
                                   settings.light.color[2],
                                   std::clamp(settings.light.ambient_strength, 0.0F, 1.0F)};
    uniform.camera_position = {camera[0], camera[1], camera[2], 1.0F};
    uniform.shadow_parameters = {std::clamp(settings.shadows.bias, 0.0F, 0.05F),
                                 std::clamp(settings.shadows.normal_offset, 0.0F, 2.0F),
                                 settings.shadows.enabled ? 1.0F : 0.0F,
                                 static_cast<float>(ShadowSettings::MAP_SIZE)};
    FrameResources& resources = frame_resources_[frame];
    std::memcpy(resources.mapped_uniform, &uniform, sizeof(uniform));
    return check_vk(
        vmaFlushAllocation(
            context_.allocator(), resources.uniform_buffer.allocation(), 0, sizeof(uniform)),
        "vmaFlushAllocation(scene uniform)");
}

} // namespace db::renderer
