#pragma once

#include "vulkan_context.hpp"

#include <filesystem>

namespace db::renderer
{
class Pipeline final
{
  public:
    Pipeline() = default;
    ~Pipeline();

    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    bool initialize(VulkanContext& context,
                    VkFormat color_format,
                    VkFormat depth_format,
                    const std::filesystem::path& shader_directory);
    void destroy() noexcept;

    [[nodiscard]] VkPipeline handle() const noexcept;
    [[nodiscard]] VkPipeline shadow_handle() const noexcept;
    [[nodiscard]] VkPipelineLayout layout() const noexcept;
    [[nodiscard]] VkDescriptorSetLayout descriptor_set_layout() const noexcept;
    [[nodiscard]] VkFormat format() const noexcept;
    [[nodiscard]] VkFormat depth_format() const noexcept;

  private:
    VkDevice device_{VK_NULL_HANDLE};
    VkPipeline pipeline_{VK_NULL_HANDLE};
    VkPipeline shadow_pipeline_{VK_NULL_HANDLE};
    VkPipelineLayout layout_{VK_NULL_HANDLE};
    VkDescriptorSetLayout descriptor_set_layout_{VK_NULL_HANDLE};
    VkFormat format_{VK_FORMAT_UNDEFINED};
    VkFormat depth_format_{VK_FORMAT_UNDEFINED};
};
} // namespace db::renderer
