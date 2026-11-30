#include "renderer/scene_renderer.hpp"

#include "core/logger.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace db::renderer
{
namespace
{
constexpr VkFormat DEPTH_FORMAT = VK_FORMAT_D32_SFLOAT;
constexpr float PI = 3.14159265358979323846F;

struct Vec3
{
    float x;
    float y;
    float z;
};

Vec3 add(Vec3 a, Vec3 b) noexcept
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 subtract(Vec3 a, Vec3 b) noexcept
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 scale(Vec3 a, float factor) noexcept
{
    return {a.x * factor, a.y * factor, a.z * factor};
}

float dot(Vec3 a, Vec3 b) noexcept
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 cross(Vec3 a, Vec3 b) noexcept
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 normalize(Vec3 value, Vec3 fallback = {0.0F, 0.0F, -1.0F}) noexcept
{
    const float length_squared = dot(value, value);
    return length_squared <= std::numeric_limits<float>::epsilon()
               ? fallback
               : scale(value, 1.0F / std::sqrt(length_squared));
}

std::array<float, 16> multiply_matrices(const std::array<float, 16>& left,
                                        const std::array<float, 16>& right) noexcept
{
    std::array<float, 16> result{};
    for (std::size_t column = 0; column < 4; ++column)
    {
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t inner = 0; inner < 4; ++inner)
            {
                result[column * 4 + row] += left[inner * 4 + row] * right[column * 4 + inner];
            }
        }
    }
    return result;
}
} // namespace

std::array<float, 16> SceneRenderer::make_view_projection(
    const FrameSettings& settings, VkExtent2D extent, std::array<float, 3>& camera_position) const
{
    const float horizontal_distance = std::max(settings.camera.horizontal_distance, 0.05F);
    const float yaw = settings.camera.yaw_radians;
    const Vec3 target{
        settings.camera.target[0], settings.camera.target[1], settings.camera.target[2]};
    const Vec3 camera{target.x + std::sin(yaw) * horizontal_distance,
                      target.y + std::max(settings.camera.height, 0.05F),
                      target.z + std::cos(yaw) * horizontal_distance};
    camera_position = {camera.x, camera.y, camera.z};
    const Vec3 forward = normalize(subtract(target, camera));
    const Vec3 right = normalize(cross(forward, {0.0F, 1.0F, 0.0F}), {1.0F, 0.0F, 0.0F});
    const Vec3 up = cross(right, forward);
    std::array<float, 16> view{};
    view[0] = right.x;
    view[1] = up.x;
    view[2] = -forward.x;
    view[4] = right.y;
    view[5] = up.y;
    view[6] = -forward.y;
    view[8] = right.z;
    view[9] = up.z;
    view[10] = -forward.z;
    view[12] = -dot(right, camera);
    view[13] = -dot(up, camera);
    view[14] = dot(forward, camera);
    view[15] = 1.0F;

    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    const float fov = std::clamp(settings.camera.vertical_fov_degrees, 10.0F, 120.0F);
    const float focal = 1.0F / std::tan(fov * (PI / 360.0F));
    constexpr float near_plane = 0.1F;
    constexpr float far_plane = 1000.0F;
    std::array<float, 16> projection{};
    projection[0] = focal / aspect;
    projection[5] = -focal;
    projection[10] = far_plane / (near_plane - far_plane);
    projection[11] = -1.0F;
    projection[14] = far_plane * near_plane / (near_plane - far_plane);
    return multiply_matrices(projection, view);
}

std::array<float, 16> SceneRenderer::make_shadow_view_projection(const FrameSettings& settings,
                                                                 VkExtent2D extent) const
{
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    const float far_distance = std::clamp(settings.shadows.orthographic_extent, 1.0F, 1000.0F);
    const float fov = std::clamp(settings.camera.vertical_fov_degrees, 10.0F, 120.0F);
    const float tangent = std::tan(fov * (PI / 360.0F));
    const float horizontal_distance = std::max(settings.camera.horizontal_distance, 0.05F);
    const Vec3 target{
        settings.camera.target[0], settings.camera.target[1], settings.camera.target[2]};
    const Vec3 camera{target.x + std::sin(settings.camera.yaw_radians) * horizontal_distance,
                      target.y + std::max(settings.camera.height, 0.05F),
                      target.z + std::cos(settings.camera.yaw_radians) * horizontal_distance};
    const Vec3 camera_forward = normalize(subtract(target, camera));
    const Vec3 camera_right =
        normalize(cross(camera_forward, {0.0F, 1.0F, 0.0F}), {1.0F, 0.0F, 0.0F});
    const Vec3 camera_up = cross(camera_right, camera_forward);
    constexpr float near_distance = 0.1F;
    std::array<Vec3, 8> corners{};
    std::size_t index = 0;
    for (const float distance : {near_distance, far_distance})
    {
        const float half_height = tangent * distance;
        const float half_width = half_height * aspect;
        const Vec3 center = add(camera, scale(camera_forward, distance));
        for (const float vertical : {-1.0F, 1.0F})
        {
            for (const float horizontal : {-1.0F, 1.0F})
            {
                corners[index++] = add(center,
                                       add(scale(camera_right, horizontal * half_width),
                                           scale(camera_up, vertical * half_height)));
            }
        }
    }

    Vec3 center{};
    for (const Vec3 corner : corners)
    {
        center = add(center, scale(corner, 1.0F / static_cast<float>(corners.size())));
    }
    const Vec3 light_direction = normalize(
        {settings.light.direction[0], settings.light.direction[1], settings.light.direction[2]},
        {0.0F, 1.0F, 0.0F});
    const Vec3 light_forward = scale(light_direction, -1.0F);
    const Vec3 light_right =
        normalize(cross(light_forward, {0.0F, 1.0F, 0.0F}), {1.0F, 0.0F, 0.0F});
    const Vec3 light_up = cross(light_right, light_forward);
    float min_x = std::numeric_limits<float>::max();
    float max_x = std::numeric_limits<float>::lowest();
    float min_y = std::numeric_limits<float>::max();
    float max_y = std::numeric_limits<float>::lowest();
    float max_depth = 0.0F;
    for (const Vec3 corner : corners)
    {
        min_x = std::min(min_x, dot(light_right, corner));
        max_x = std::max(max_x, dot(light_right, corner));
        min_y = std::min(min_y, dot(light_up, corner));
        max_y = std::max(max_y, dot(light_up, corner));
        max_depth = std::max(max_depth, dot(light_forward, subtract(corner, center)));
    }
    const float margin = std::max(0.5F, far_distance * 0.05F);
    const float width = std::max(max_x - min_x, 1.0F) + margin * 2.0F;
    const float height = std::max(max_y - min_y, 1.0F) + margin * 2.0F;
    const float texel_x = width / static_cast<float>(ShadowSettings::MAP_SIZE);
    const float texel_y = height / static_cast<float>(ShadowSettings::MAP_SIZE);
    const float center_x = std::round(((min_x + max_x) * 0.5F) / texel_x) * texel_x;
    const float center_y = std::round(((min_y + max_y) * 0.5F) / texel_y) * texel_y;
    const float eye_distance = far_distance + margin + max_depth;
    const Vec3 eye = subtract(center, scale(light_forward, eye_distance));

    std::array<float, 16> view{};
    view[0] = light_right.x;
    view[1] = light_up.x;
    view[2] = -light_forward.x;
    view[4] = light_right.y;
    view[5] = light_up.y;
    view[6] = -light_forward.y;
    view[8] = light_right.z;
    view[9] = light_up.z;
    view[10] = -light_forward.z;
    view[12] = -dot(light_right, eye);
    view[13] = -dot(light_up, eye);
    view[14] = dot(light_forward, eye);
    view[15] = 1.0F;

    const float left = center_x - width * 0.5F;
    const float right = center_x + width * 0.5F;
    const float bottom = center_y - height * 0.5F;
    const float top = center_y + height * 0.5F;
    constexpr float near_plane = 0.1F;
    const float far_plane = std::max(near_plane + 1.0F, eye_distance + max_depth + margin);
    std::array<float, 16> projection{};
    projection[0] = 2.0F / (right - left);
    projection[5] = 2.0F / (top - bottom);
    projection[10] = 1.0F / (near_plane - far_plane);
    projection[12] = -(right + left) / (right - left);
    projection[13] = -(top + bottom) / (top - bottom);
    projection[14] = near_plane / (near_plane - far_plane);
    projection[15] = 1.0F;
    return multiply_matrices(projection, view);
}

bool SceneRenderer::create_depth_images()
{
    if (context_.physical_device() == VK_NULL_HANDLE || swapchain_.handle() == VK_NULL_HANDLE)
    {
        return false;
    }
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(context_.physical_device(), DEPTH_FORMAT, &properties);
    constexpr VkFormatFeatureFlags shadow_features =
        VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if ((properties.optimalTilingFeatures & shadow_features) != shadow_features)
    {
        SPDLOG_ERROR(
            "VK_FORMAT_D32_SFLOAT lacks optimal depth-attachment or sampled-image support");
        return false;
    }
    VkPhysicalDeviceProperties device_properties{};
    vkGetPhysicalDeviceProperties(context_.physical_device(), &device_properties);
    if (ShadowSettings::MAP_SIZE > device_properties.limits.maxImageDimension2D)
    {
        SPDLOG_ERROR("{}x{} shadow map exceeds the device's 2D image limit",
                     ShadowSettings::MAP_SIZE,
                     ShadowSettings::MAP_SIZE);
        return false;
    }
    const VkExtent2D extent = swapchain_.extent();
    if (extent.width == 0 || extent.height == 0)
    {
        return false;
    }

    Image persistent_shadow;
    if (shadow_map_created_ && !depth_images_.empty())
    {
        persistent_shadow = std::move(depth_images_.back());
        depth_images_.pop_back();
        shadow_map_created_ = false;
    }
    depth_images_.clear();
    depth_images_.reserve(swapchain_.image_count() + 1U);
    for (std::size_t index = 0; index < swapchain_.image_count(); ++index)
    {
        VkImageCreateInfo image_info{};
        image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image_info.imageType = VK_IMAGE_TYPE_2D;
        image_info.format = DEPTH_FORMAT;
        image_info.extent = {extent.width, extent.height, 1};
        image_info.mipLevels = 1;
        image_info.arrayLayers = 1;
        image_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VmaAllocationCreateInfo allocation_info{};
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        Image depth;
        if (!depth.create(context_, image_info, allocation_info, VK_IMAGE_ASPECT_DEPTH_BIT))
        {
            return false;
        }
        depth_images_.push_back(std::move(depth));
    }
    if (persistent_shadow.handle() == VK_NULL_HANDLE)
    {
        VkImageCreateInfo image_info{};
        image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image_info.imageType = VK_IMAGE_TYPE_2D;
        image_info.format = DEPTH_FORMAT;
        image_info.extent = {ShadowSettings::MAP_SIZE, ShadowSettings::MAP_SIZE, 1};
        image_info.mipLevels = 1;
        image_info.arrayLayers = 1;
        image_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VmaAllocationCreateInfo allocation_info{};
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (!persistent_shadow.create(
                context_, image_info, allocation_info, VK_IMAGE_ASPECT_DEPTH_BIT))
        {
            shadow_map_created_ = false;
            return false;
        }
        shadow_map_layout_initialized_ = false;
    }
    depth_images_.push_back(std::move(persistent_shadow));
    shadow_map_created_ = true;
    return true;
}

} // namespace db::renderer
