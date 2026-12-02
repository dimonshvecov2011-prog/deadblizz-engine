#include "renderer/vulkan_context.hpp"

#include "core/logger.hpp"

#include <SDL3/SDL_vulkan.h>

#include <vk_mem_alloc.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace db::renderer
{
namespace
{
bool has_device_extension(VkPhysicalDevice physical_device, const char* name)
{
    std::uint32_t count = 0;
    if (vkEnumerateDeviceExtensionProperties(physical_device, nullptr, &count, nullptr) !=
        VK_SUCCESS)
    {
        return false;
    }

    std::vector<VkExtensionProperties> extensions(count);
    if (vkEnumerateDeviceExtensionProperties(physical_device, nullptr, &count, extensions.data()) !=
        VK_SUCCESS)
    {
        return false;
    }

    return std::any_of(extensions.begin(),
                       extensions.end(),
                       [name](const auto& extension)
                       { return std::strcmp(extension.extensionName, name) == 0; });
}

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

bool VulkanContext::select_physical_device()
{
    std::uint32_t device_count = 0;
    if (!check_vk(vkEnumeratePhysicalDevices(instance_, &device_count, nullptr),
                  "vkEnumeratePhysicalDevices") ||
        device_count == 0)
    {
        SPDLOG_ERROR("No Vulkan physical devices were found");
        return false;
    }

    std::vector<VkPhysicalDevice> devices(device_count);
    if (!check_vk(vkEnumeratePhysicalDevices(instance_, &device_count, devices.data()),
                  "vkEnumeratePhysicalDevices"))
    {
        return false;
    }

    int best_score = -1;
    for (VkPhysicalDevice candidate : devices)
    {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(candidate, &properties);
        if (properties.apiVersion < VK_API_VERSION_1_3 ||
            !has_device_extension(candidate, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
        {
            continue;
        }

        VkPhysicalDeviceVulkan13Features features13{};

        features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        VkPhysicalDeviceFeatures2 features{};
        features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        features.pNext = &features13;
        vkGetPhysicalDeviceFeatures2(candidate, &features);
        if (features13.dynamicRendering != VK_TRUE || features13.synchronization2 != VK_TRUE)
        {
            continue;
        }

        std::uint32_t queue_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queue_count, nullptr);
        std::vector<VkQueueFamilyProperties> queue_families(queue_count);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queue_count, queue_families.data());

        std::uint32_t graphics_family = UINT32_MAX;
        std::uint32_t present_family = UINT32_MAX;
        for (std::uint32_t index = 0; index < queue_count; ++index)
        {
            if ((queue_families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 &&
                graphics_family == UINT32_MAX)
            {
                graphics_family = index;
            }

            VkBool32 supports_present = VK_FALSE;
            if (vkGetPhysicalDeviceSurfaceSupportKHR(
                    candidate, index, surface_, &supports_present) != VK_SUCCESS ||
                supports_present != VK_TRUE)
            {
                continue;
            }
            if (present_family == UINT32_MAX)
            {
                present_family = index;
            }
            if ((queue_families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0)
            {
                graphics_family = index;
                present_family = index;
                break;
            }
        }

        if (graphics_family == UINT32_MAX || present_family == UINT32_MAX)
        {
            continue;
        }

        std::uint32_t format_count = 0;
        std::uint32_t present_mode_count = 0;
        if (vkGetPhysicalDeviceSurfaceFormatsKHR(candidate, surface_, &format_count, nullptr) !=
                VK_SUCCESS ||
            format_count == 0 ||
            vkGetPhysicalDeviceSurfacePresentModesKHR(
                candidate, surface_, &present_mode_count, nullptr) != VK_SUCCESS ||
            present_mode_count == 0)
        {
            continue;
        }

        int score = 0;
        if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
        {
            score += 1000;
        }
        else if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU)
        {
            score += 500;
        }
        else if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU)
        {
            score += 100;
        }
        score += static_cast<int>(properties.limits.maxImageDimension2D / 1024);

        if (score > best_score)
        {
            best_score = score;
            physical_device_ = candidate;
            physical_device_properties_ = properties;
            graphics_queue_family_ = graphics_family;
            present_queue_family_ = present_family;
            sampler_anisotropy_supported_ = features.features.samplerAnisotropy == VK_TRUE;
        }
    }

    if (physical_device_ == VK_NULL_HANDLE)
    {
        SPDLOG_ERROR(
            "No Vulkan 1.3 device supports dynamic rendering, synchronization2 and presentation");
        return false;
    }
    return true;
}

bool VulkanContext::create_logical_device()
{
    constexpr float queue_priority = 1.0F;
    std::vector<std::uint32_t> unique_families{graphics_queue_family_};
    if (present_queue_family_ != graphics_queue_family_)
    {
        unique_families.push_back(present_queue_family_);
    }

    std::vector<VkDeviceQueueCreateInfo> queue_create_infos;
    queue_create_infos.reserve(unique_families.size());
    for (const std::uint32_t family : unique_families)
    {
        VkDeviceQueueCreateInfo queue_info{};
        queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue_info.queueFamilyIndex = family;
        queue_info.queueCount = 1;
        queue_info.pQueuePriorities = &queue_priority;
        queue_create_infos.push_back(queue_info);
    }

    VkPhysicalDeviceVulkan13Features enabled_features{};

    enabled_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    enabled_features.dynamicRendering = VK_TRUE;
    enabled_features.synchronization2 = VK_TRUE;

    VkPhysicalDeviceFeatures enabled_device_features{};
    enabled_device_features.samplerAnisotropy = sampler_anisotropy_supported_ ? VK_TRUE : VK_FALSE;

    constexpr std::array device_extensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    create_info.pNext = &enabled_features;
    create_info.pEnabledFeatures = &enabled_device_features;
    create_info.queueCreateInfoCount = static_cast<std::uint32_t>(queue_create_infos.size());
    create_info.pQueueCreateInfos = queue_create_infos.data();
    create_info.enabledExtensionCount = static_cast<std::uint32_t>(device_extensions.size());
    create_info.ppEnabledExtensionNames = device_extensions.data();

    if (!check_vk(vkCreateDevice(physical_device_, &create_info, nullptr, &device_),
                  "vkCreateDevice"))
    {
        return false;
    }
    sampler_anisotropy_enabled_ = enabled_device_features.samplerAnisotropy == VK_TRUE;
    volkLoadDevice(device_);
    vkGetDeviceQueue(device_, graphics_queue_family_, 0, &graphics_queue_);
    vkGetDeviceQueue(device_, present_queue_family_, 0, &present_queue_);
    return true;
}

bool VulkanContext::create_allocator()
{
    VmaAllocatorCreateInfo create_info{};
    create_info.instance = instance_;
    create_info.physicalDevice = physical_device_;
    create_info.device = device_;
    create_info.vulkanApiVersion = VK_API_VERSION_1_3;

    VmaVulkanFunctions functions{};
    const VkResult import_result = vmaImportVulkanFunctionsFromVolk(&create_info, &functions);
    if (!check_vk(import_result, "vmaImportVulkanFunctionsFromVolk"))
    {
        return false;
    }
    create_info.pVulkanFunctions = &functions;

    VmaAllocator allocator = VK_NULL_HANDLE;
    if (!check_vk(vmaCreateAllocator(&create_info, &allocator), "vmaCreateAllocator"))
    {
        return false;
    }
    allocator_ = allocator;
    return true;
}

VKAPI_ATTR VkBool32 VKAPI_CALL
VulkanContext::debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                              VkDebugUtilsMessageTypeFlagsEXT type,
                              const VkDebugUtilsMessengerCallbackDataEXT* callback_data,
                              void* user_data)
{
    static_cast<void>(type);
    static_cast<void>(user_data);
    const char* message = callback_data != nullptr && callback_data->pMessage != nullptr
                              ? callback_data->pMessage
                              : "Unknown Vulkan validation message";
    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0)
    {
        SPDLOG_ERROR("Vulkan validation: {}", message);
    }
    else
    {
        SPDLOG_WARN("Vulkan validation: {}", message);
    }
    return VK_FALSE;
}

void VulkanContext::shutdown() noexcept
{
    if (device_ != VK_NULL_HANDLE)
    {
        static_cast<void>(vkDeviceWaitIdle(device_));
        if (allocator_ != nullptr)
        {
            vmaDestroyAllocator(allocator_);
            allocator_ = nullptr;
        }
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }

    if (surface_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE)
    {
        SDL_Vulkan_DestroySurface(instance_, surface_, nullptr);
        surface_ = VK_NULL_HANDLE;
    }

    if (debug_messenger_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE &&
        vkDestroyDebugUtilsMessengerEXT != nullptr)
    {
        vkDestroyDebugUtilsMessengerEXT(instance_, debug_messenger_, nullptr);
        debug_messenger_ = VK_NULL_HANDLE;
    }

    if (instance_ != VK_NULL_HANDLE)
    {
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }

    physical_device_ = VK_NULL_HANDLE;
    graphics_queue_ = VK_NULL_HANDLE;
    present_queue_ = VK_NULL_HANDLE;
    device_name_.clear();
    sampler_anisotropy_supported_ = false;
    sampler_anisotropy_enabled_ = false;
    validation_enabled_ = false;
    debug_utils_enabled_ = false;
}

void VulkanContext::wait_idle() const noexcept
{
    if (device_ != VK_NULL_HANDLE)
    {
        static_cast<void>(vkDeviceWaitIdle(device_));
    }
}

VkInstance VulkanContext::instance() const noexcept
{
    return instance_;
}

VkPhysicalDevice VulkanContext::physical_device() const noexcept
{
    return physical_device_;
}

VkDevice VulkanContext::device() const noexcept
{
    return device_;
}

VkSurfaceKHR VulkanContext::surface() const noexcept
{
    return surface_;
}

VkQueue VulkanContext::graphics_queue() const noexcept
{
    return graphics_queue_;
}

VkQueue VulkanContext::present_queue() const noexcept
{
    return present_queue_;
}

std::uint32_t VulkanContext::graphics_queue_family() const noexcept
{
    return graphics_queue_family_;
}

std::uint32_t VulkanContext::present_queue_family() const noexcept
{
    return present_queue_family_;
}

VmaAllocator_T* VulkanContext::allocator() const noexcept
{
    return allocator_;
}

bool VulkanContext::sampler_anisotropy_enabled() const noexcept
{
    return sampler_anisotropy_enabled_;
}

float VulkanContext::max_sampler_anisotropy() const noexcept
{
    return sampler_anisotropy_enabled_ ? physical_device_properties_.limits.maxSamplerAnisotropy
                                       : 1.0F;
}

const std::string& VulkanContext::device_name() const noexcept
{
    return device_name_;
}

std::uint32_t VulkanContext::api_version() const noexcept
{
    return api_version_;
}

bool VulkanContext::validation_enabled() const noexcept
{
    return validation_enabled_;
}

bool VulkanContext::synchronization_validation_enabled() const noexcept
{
    return synchronization_validation_enabled_ && validation_enabled_;
}
} // namespace db::renderer
