#pragma once

#include "vulkan_context.hpp"

namespace db::renderer
{
class Pipeline final
{
  public:
    Pipeline() = default;
    ~Pipeline();

    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    bool initialize(VulkanContext& context, VkFormat color_format);
    void destroy() noexcept;

    [[nodiscard]] VkPipeline handle() const noexcept;
    [[nodiscard]] VkPipelineLayout layout() const noexcept;
    [[nodiscard]] VkFormat format() const noexcept;

  private:
    VkDevice device_{VK_NULL_HANDLE};
    VkPipelineLayout layout_{VK_NULL_HANDLE};
    VkPipeline pipeline_{VK_NULL_HANDLE};
    VkFormat format_{VK_FORMAT_UNDEFINED};
};
} // namespace db::renderer
