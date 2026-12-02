#include "renderer/vulkan_context.hpp"

#include "core/environment.hpp"
#include "core/logger.hpp"

#include <SDL3/SDL_vulkan.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>
#include <vector>

namespace db::renderer
{
namespace
{
#ifndef NDEBUG
bool has_instance_extension(const char* name)
{
    std::uint32_t count = 0;
    if (vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr) != VK_SUCCESS)
    {
        return false;
    }

    std::vector<VkExtensionProperties> extensions(count);
    if (vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data()) != VK_SUCCESS)
    {
        return false;
    }

    return std::any_of(extensions.begin(),
                       extensions.end(),
                       [name](const auto& extension)
                       { return std::strcmp(extension.extensionName, name) == 0; });
}

bool has_instance_layer(const char* name)
{
    std::uint32_t count = 0;
    if (vkEnumerateInstanceLayerProperties(&count, nullptr) != VK_SUCCESS)
    {
        return false;
    }

    std::vector<VkLayerProperties> layers(count);
    if (vkEnumerateInstanceLayerProperties(&count, layers.data()) != VK_SUCCESS)
    {
        return false;
    }

    return std::any_of(layers.begin(),
                       layers.end(),
                       [name](const auto& layer)
                       { return std::strcmp(layer.layerName, name) == 0; });
}

bool has_layer_extension(const char* layer, const char* name)
{
    std::uint32_t count = 0;
    if (vkEnumerateInstanceExtensionProperties(layer, &count, nullptr) != VK_SUCCESS)
    {
        return false;
    }
    std::vector<VkExtensionProperties> extensions(count);
    if (vkEnumerateInstanceExtensionProperties(layer, &count, extensions.data()) != VK_SUCCESS)
    {
        return false;
    }
    return std::any_of(extensions.begin(),
                       extensions.end(),
                       [name](const auto& extension)
                       { return std::strcmp(extension.extensionName, name) == 0; });
}
#endif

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

VulkanContext::~VulkanContext()
{
    shutdown();
}

bool VulkanContext::initialize(SDL_Window* window, bool request_validation)
{
    validation_requested_ = request_validation;
    const auto sync_validation = db::core::read_environment_variable("VK_LAYER_VALIDATE_SYNC");
    synchronization_validation_enabled_ = sync_validation.has_value() && *sync_validation == "1";
    if (window == nullptr)
    {
        SPDLOG_ERROR("Cannot initialize Vulkan without an SDL window");
        return false;
    }

    if (!check_vk(volkInitialize(), "volkInitialize"))
    {
        return false;
    }

    std::uint32_t loader_version = VK_API_VERSION_1_0;
    if (vkEnumerateInstanceVersion != nullptr &&
        !check_vk(vkEnumerateInstanceVersion(&loader_version), "vkEnumerateInstanceVersion"))
    {
        return false;
    }

    if (loader_version < VK_API_VERSION_1_3)
    {
        SPDLOG_ERROR("Vulkan 1.3 is required, but the loader reports {}.{}.{}",
                     VK_VERSION_MAJOR(loader_version),
                     VK_VERSION_MINOR(loader_version),
                     VK_VERSION_PATCH(loader_version));
        return false;
    }

    SPDLOG_INFO("Vulkan loader version {}.{}.{}",
                VK_VERSION_MAJOR(loader_version),
                VK_VERSION_MINOR(loader_version),
                VK_VERSION_PATCH(loader_version));

    if (!create_instance(window) || !create_surface(window) || !select_physical_device() ||
        !create_logical_device() || !create_allocator())
    {
        shutdown();
        return false;
    }

    api_version_ = physical_device_properties_.apiVersion;
    device_name_ = physical_device_properties_.deviceName;
    SPDLOG_INFO("Vulkan device: {} (API {}.{}.{})",
                device_name_,
                VK_VERSION_MAJOR(api_version_),
                VK_VERSION_MINOR(api_version_),
                VK_VERSION_PATCH(api_version_));
    SPDLOG_INFO("Vulkan validation layers: {}; synchronization validation: {}",
                validation_enabled_ ? "enabled" : "disabled",
                synchronization_validation_enabled_ && validation_enabled_ ? "enabled"
                                                                           : "disabled");
    return true;
}

bool VulkanContext::create_instance(SDL_Window* window)
{
    std::uint32_t sdl_extension_count = 0;
    const char* const* sdl_extensions = SDL_Vulkan_GetInstanceExtensions(&sdl_extension_count);
    if (sdl_extensions == nullptr || sdl_extension_count == 0)
    {
        SPDLOG_ERROR("SDL_Vulkan_GetInstanceExtensions failed: {}", SDL_GetError());
        return false;
    }

    static_cast<void>(window);
    std::vector<const char*> extensions(sdl_extensions, sdl_extensions + sdl_extension_count);
    std::vector<const char*> layers;

#ifndef NDEBUG
    constexpr const char* validation_layer = "VK_LAYER_KHRONOS_validation";
    validation_enabled_ = validation_requested_ && has_instance_layer(validation_layer);
    if (validation_enabled_)
    {
        layers.push_back(validation_layer);
    }

    debug_utils_enabled_ = has_instance_extension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    if (debug_utils_enabled_ &&
        std::none_of(extensions.begin(),
                     extensions.end(),
                     [](const char* extension)
                     { return std::strcmp(extension, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0; }))
    {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    if (synchronization_validation_enabled_ &&
        (!validation_enabled_ ||
         !has_layer_extension(validation_layer, VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME)))
    {
        SPDLOG_WARN("Synchronization validation was requested but is unavailable");
        synchronization_validation_enabled_ = false;
    }
    if (synchronization_validation_enabled_)
    {
        extensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
    }
#else
    validation_enabled_ = false;
    synchronization_validation_enabled_ = false;
    debug_utils_enabled_ = false;
#endif

    if (validation_enabled_ && !debug_utils_enabled_)
    {
        SPDLOG_WARN(
            "Vulkan debug utils extension is unavailable; validation output may be limited");
    }

    VkApplicationInfo application_info{};

    application_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application_info.pApplicationName = "Deadblizz Engine";
    application_info.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    application_info.pEngineName = "Deadblizz Engine";
    application_info.engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    application_info.apiVersion = VK_API_VERSION_1_3;

#ifndef NDEBUG
    VkDebugUtilsMessengerCreateInfoEXT debug_info{};
    debug_info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    debug_info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug_info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debug_info.pfnUserCallback = debug_callback;
    VkValidationFeatureEnableEXT sync_feature =
        VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT validation_features{};
    validation_features.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
    validation_features.enabledValidationFeatureCount = 1;
    validation_features.pEnabledValidationFeatures = &sync_feature;
    validation_features.pNext = debug_utils_enabled_ ? &debug_info : nullptr;
#endif

    VkInstanceCreateInfo create_info{};

    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &application_info;
    create_info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    create_info.ppEnabledExtensionNames = extensions.data();
    create_info.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    create_info.ppEnabledLayerNames = layers.data();
#ifndef NDEBUG
    if (synchronization_validation_enabled_)
    {
        create_info.pNext = &validation_features;
    }
    else if (debug_utils_enabled_)
    {
        create_info.pNext = &debug_info;
    }
#endif

    if (!check_vk(vkCreateInstance(&create_info, nullptr, &instance_), "vkCreateInstance"))
    {
        return false;
    }
    volkLoadInstance(instance_);

#ifndef NDEBUG
    if (debug_utils_enabled_ && vkCreateDebugUtilsMessengerEXT != nullptr)
    {
        if (!check_vk(
                vkCreateDebugUtilsMessengerEXT(instance_, &debug_info, nullptr, &debug_messenger_),
                "vkCreateDebugUtilsMessengerEXT"))
        {
            return false;
        }
    }
#endif
    return true;
}

bool VulkanContext::create_surface(SDL_Window* window)
{
    if (!SDL_Vulkan_CreateSurface(window, instance_, nullptr, &surface_))
    {
        SPDLOG_ERROR("SDL_Vulkan_CreateSurface failed: {}", SDL_GetError());
        return false;
    }
    return true;
}

} // namespace db::renderer
