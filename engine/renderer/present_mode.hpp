#pragma once

#include <volk.h>

#include <span>
#include <string_view>

namespace db::renderer
{
enum class PresentModeChoice
{
    Fifo,
    Mailbox,
    Immediate,
};

struct PresentModeSelection
{
    VkPresentModeKHR mode{VK_PRESENT_MODE_FIFO_KHR};
    bool requested_mode_supported{true};
};

[[nodiscard]] inline VkPresentModeKHR to_vk_present_mode(PresentModeChoice choice) noexcept
{
    switch (choice)
    {
    case PresentModeChoice::Mailbox:
        return VK_PRESENT_MODE_MAILBOX_KHR;
    case PresentModeChoice::Immediate:
        return VK_PRESENT_MODE_IMMEDIATE_KHR;
    case PresentModeChoice::Fifo:
    default:
        return VK_PRESENT_MODE_FIFO_KHR;
    }
}

[[nodiscard]] inline PresentModeSelection
select_present_mode(PresentModeChoice requested,
                    std::span<const VkPresentModeKHR> supported) noexcept
{
    const VkPresentModeKHR desired = to_vk_present_mode(requested);
    for (const VkPresentModeKHR mode : supported)
    {
        if (mode == desired)
        {
            return {mode, true};
        }
    }
    return {VK_PRESENT_MODE_FIFO_KHR, false};
}

[[nodiscard]] inline std::string_view present_mode_name(PresentModeChoice mode) noexcept
{
    switch (mode)
    {
    case PresentModeChoice::Mailbox:
        return "MAILBOX";
    case PresentModeChoice::Immediate:
        return "IMMEDIATE";
    case PresentModeChoice::Fifo:
    default:
        return "FIFO";
    }
}

[[nodiscard]] inline PresentModeChoice present_mode_choice(VkPresentModeKHR mode) noexcept
{
    switch (mode)
    {
    case VK_PRESENT_MODE_MAILBOX_KHR:
        return PresentModeChoice::Mailbox;
    case VK_PRESENT_MODE_IMMEDIATE_KHR:
        return PresentModeChoice::Immediate;
    case VK_PRESENT_MODE_FIFO_KHR:
    default:
        return PresentModeChoice::Fifo;
    }
}
} // namespace db::renderer
