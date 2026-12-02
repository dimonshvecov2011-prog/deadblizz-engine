#pragma once

#include <SDL3/SDL.h>
#include <volk.h>

#include <cstdint>
#include <string>

struct VmaAllocator_T;

namespace db::renderer
{
class VulkanContext final
{
  public:
    VulkanContext() = default;
    ~VulkanContext();

    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    bool initialize(SDL_Window* window, bool request_validation = true);
    void shutdown() noexcept;
    void wait_idle() const noexcept;

    [[nodiscard]] VkInstance instance() const noexcept;
    [[nodiscard]] VkPhysicalDevice physical_device() const noexcept;
    [[nodiscard]] VkDevice device() const noexcept;
    [[nodiscard]] VkSurfaceKHR surface() const noexcept;
    [[nodiscard]] VkQueue graphics_queue() const noexcept;
    [[nodiscard]] VkQueue present_queue() const noexcept;
    [[nodiscard]] std::uint32_t graphics_queue_family() const noexcept;
    [[nodiscard]] std::uint32_t present_queue_family() const noexcept;
    [[nodiscard]] VmaAllocator_T* allocator() const noexcept;
    [[nodiscard]] bool sampler_anisotropy_enabled() const noexcept;
    [[nodiscard]] float max_sampler_anisotropy() const noexcept;
    [[nodiscard]] const std::string& device_name() const noexcept;
    [[nodiscard]] std::uint32_t api_version() const noexcept;
    [[nodiscard]] bool validation_enabled() const noexcept;
    [[nodiscard]] bool synchronization_validation_enabled() const noexcept;

  private:
    bool create_instance(SDL_Window* window);
    bool create_surface(SDL_Window* window);
    bool select_physical_device();
    bool create_logical_device();
    bool create_allocator();

    static VKAPI_ATTR VkBool32 VKAPI_CALL
    debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                   VkDebugUtilsMessageTypeFlagsEXT type,
                   const VkDebugUtilsMessengerCallbackDataEXT* callback_data,
                   void* user_data);

    VkInstance instance_{VK_NULL_HANDLE};
    VkDebugUtilsMessengerEXT debug_messenger_{VK_NULL_HANDLE};
    VkSurfaceKHR surface_{VK_NULL_HANDLE};
    VkPhysicalDevice physical_device_{VK_NULL_HANDLE};
    VkDevice device_{VK_NULL_HANDLE};
    VkQueue graphics_queue_{VK_NULL_HANDLE};
    VkQueue present_queue_{VK_NULL_HANDLE};
    std::uint32_t graphics_queue_family_{0};
    std::uint32_t present_queue_family_{0};
    std::uint32_t api_version_{VK_API_VERSION_1_0};
    VkPhysicalDeviceProperties physical_device_properties_{};
    VmaAllocator_T* allocator_{nullptr};
    std::string device_name_;
    bool sampler_anisotropy_supported_{false};
    bool sampler_anisotropy_enabled_{false};
    bool validation_enabled_{false};
    bool validation_requested_{true};
    bool synchronization_validation_enabled_{false};
    bool debug_utils_enabled_{false};
};
} // namespace db::renderer
