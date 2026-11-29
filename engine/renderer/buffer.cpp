#include "renderer/buffer.hpp"

#include "core/logger.hpp"

#include <utility>

namespace db::renderer
{
Buffer::~Buffer()
{
    destroy();
}

Buffer::Buffer(Buffer&& other) noexcept
    : allocator_(std::exchange(other.allocator_, VK_NULL_HANDLE)),
      buffer_(std::exchange(other.buffer_, VK_NULL_HANDLE)),
      allocation_(std::exchange(other.allocation_, VK_NULL_HANDLE)),
      size_(std::exchange(other.size_, 0))
{
}

Buffer& Buffer::operator=(Buffer&& other) noexcept
{
    if (this != &other)
    {
        destroy();
        allocator_ = std::exchange(other.allocator_, VK_NULL_HANDLE);
        buffer_ = std::exchange(other.buffer_, VK_NULL_HANDLE);
        allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
        size_ = std::exchange(other.size_, 0);
    }
    return *this;
}

bool Buffer::create(VmaAllocator allocator,
                    const VkBufferCreateInfo& buffer_info,
                    const VmaAllocationCreateInfo& allocation_info)
{
    destroy();
    if (allocator == VK_NULL_HANDLE || buffer_info.size == 0)
    {
        SPDLOG_ERROR("Cannot create a buffer with an invalid allocator or zero size");
        return false;
    }

    VkBuffer created_buffer = VK_NULL_HANDLE;
    VmaAllocation created_allocation = VK_NULL_HANDLE;
    const VkResult result = vmaCreateBuffer(
        allocator, &buffer_info, &allocation_info, &created_buffer, &created_allocation, nullptr);
    if (result != VK_SUCCESS)
    {
        SPDLOG_ERROR("vmaCreateBuffer failed with VkResult {}", static_cast<int>(result));
        return false;
    }
    allocator_ = allocator;
    buffer_ = created_buffer;
    allocation_ = created_allocation;
    size_ = buffer_info.size;
    return true;
}

void Buffer::destroy() noexcept
{
    if (allocator_ != VK_NULL_HANDLE && buffer_ != VK_NULL_HANDLE && allocation_ != VK_NULL_HANDLE)
    {
        vmaDestroyBuffer(allocator_, buffer_, allocation_);
    }
    allocator_ = VK_NULL_HANDLE;
    buffer_ = VK_NULL_HANDLE;
    allocation_ = VK_NULL_HANDLE;
    size_ = 0;
}

VkBuffer Buffer::handle() const noexcept
{
    return buffer_;
}

VmaAllocation Buffer::allocation() const noexcept
{
    return allocation_;
}

VmaAllocator Buffer::allocator() const noexcept
{
    return allocator_;
}

VkDeviceSize Buffer::size() const noexcept
{
    return size_;
}
} // namespace db::renderer
