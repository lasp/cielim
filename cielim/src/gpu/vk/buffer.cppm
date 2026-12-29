// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The VMA-allocated buffer.

module;

#include <cstddef>
#include <cstring>
#include <format>
#include <span>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

#include <vma/vk_mem_alloc.h>

export module cielim.gpu.vk:buffer;

import cielim.error;
import cielim.handle;
import cielim.result;
import :allocator;
import :context;

export namespace cielim::gpu::vk {

/// A buffer of memory allocated through VMA.
///
/// It may optionally be mapped for direct CPU access and/or given a GPU device virtual address so it can be read
/// without descriptor sets.
class Buffer {
public:
    // Delete copy constructors.
    Buffer(const Buffer&) = delete;
    auto operator=(const Buffer&) -> Buffer& = delete;

    // Use default move constructor and delete move assignment.
    Buffer(Buffer&&) = default;
    auto operator=(Buffer&&) -> Buffer& = delete;

    ~Buffer() {
        if (this->buffer_) {
            vmaDestroyBuffer(this->vma_allocator_handle_, this->buffer_.get(), this->allocation_.get());
        }
    }

    /// Creates the buffer and allocates its memory.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @param size The size of the buffer in bytes.
    /// @param usage_flags Intended usage flags for the buffer.
    /// @param alloc_flags Memory allocation flags.
    /// @param memory_usage Intended memory usage for the buffer which determines the memory type.
    /// @return A `Buffer` object on success or an error on failure.
    static auto create(
        const Context& context,
        const Allocator& allocator,
        const VkDeviceSize size,
        const VkBufferUsageFlags usage_flags,
        const VmaAllocationCreateFlags alloc_flags = {},
        const VmaMemoryUsage memory_usage = VMA_MEMORY_USAGE_AUTO
    ) -> Result<Buffer> {
        Buffer buffer;

        buffer.vma_allocator_handle_ = allocator.get_handle(); // This is specifically a non-owning (borrow) handle.

        const VkBufferCreateInfo buffer_info = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = size,
            .usage = usage_flags,
        };

        const VmaAllocationCreateInfo allocation_create_info = {
            .flags = alloc_flags,
            .usage = memory_usage,
        };

        VmaAllocationInfo allocation_info = {};

        if (const auto result = vmaCreateBuffer(
                buffer.vma_allocator_handle_,
                &buffer_info,
                &allocation_create_info,
                buffer.buffer_.put(),
                buffer.allocation_.put(),
                &allocation_info
            );
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkBufferError::BufferCreateError),
                    .detail = string_VkResult(result),
                }
            );
        }

        // The buffer can only access the requested size even if the VMA allocation is larger.
        buffer.size_ = size;

        // This is a null pointer unless mapped memory was requested in `alloc_flags`.
        buffer.mapped_data_ = static_cast<std::byte*>(allocation_info.pMappedData);

        // Get the buffer device address if one was requested.
        if ((usage_flags & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) != 0) {
            const VkBufferDeviceAddressInfo address_info = {
                .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
                .buffer = buffer.buffer_.get(),
            };

            buffer.address_ = vkGetBufferDeviceAddress(context.get_device(), &address_info);
        }

        return buffer;
    }

    /// Directly writes data into the buffer's mapped host-visible memory.
    ///
    /// Only valid if the buffer was created with persistent CPU mapping (`VMA_ALLOCATION_CREATE_MAPPED_BIT`) and the
    /// buffer's memory is host-visible. This bypasses the use of a staging buffer.
    ///
    /// This should only be called after the GPU has finished reading from or otherwise using the buffer.
    ///
    /// @param offset Byte offset into the buffer at which to begin writing.
    /// @param data Pointer to the source data to copy.
    /// @param size Number of bytes to copy.
    /// @return Void on success or an error code otherwise.
    auto direct_write(const VkDeviceSize offset, const void* data, const VkDeviceSize size) const -> Result<void> {
        if (this->mapped_data_ == nullptr) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkBufferError::NullMappedMemory),
                    .detail = "",
                }
            );
        }
        if (offset > this->size_) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkBufferError::BufferOverflow),
                    .detail = std::format("offset {} exceeds buffer size {}", offset, this->size_),
                }
            );
        }
        if (const auto available_bytes = this->size_ - offset; size > available_bytes) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkBufferError::BufferOverflow),
                    .detail = std::format("need {} bytes, only {} available", size, available_bytes),
                }
            );
        }

        std::memcpy(this->mapped_data_ + offset, data, size);

        // Make the write immediately visible for non-coherent memory.
        if (const auto result = vmaFlushAllocation(this->vma_allocator_handle_, this->allocation_.get(), offset, size);
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkBufferError::FlushAllocationError),
                    .detail = string_VkResult(result),
                }
            );
        }

        return {};
    }

    /// Directly reads data from the buffer's mapped host-visible memory.
    ///
    /// Only valid if the buffer was created with persistent CPU mapping (`VMA_ALLOCATION_CREATE_MAPPED_BIT`) and the
    /// buffer's memory is host-visible for reads, for example, by using `VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT`.
    ///
    /// This should only be called after the GPU has finished writing into the buffer.
    ///
    /// The returned contents are a read-only view into the buffer and should not be used after the buffer's contents
    /// have been modified or destroyed.
    ///
    /// @param offset Byte offset into the buffer at which to begin reading.
    /// @param size Number of bytes to read.
    /// @return Byte span with the buffer data on success or an error code otherwise.
    auto direct_read(const VkDeviceSize offset, const VkDeviceSize size) const -> Result<std::span<const std::byte>> {
        if (this->mapped_data_ == nullptr) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkBufferError::NullMappedMemory),
                    .detail = "",
                }
            );
        }
        if (offset > this->size_) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkBufferError::BufferOverflow),
                    .detail = std::format("offset {} exceeds buffer size {}", offset, this->size_),
                }
            );
        }
        if (const auto available_bytes = this->size_ - offset; size > available_bytes) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkBufferError::BufferOverflow),
                    .detail = std::format("need {} bytes, only {} available", size, available_bytes),
                }
            );
        }

        // Ensures CPU cache sees the newly written GPU data.
        if (const auto result
            = vmaInvalidateAllocation(this->vma_allocator_handle_, this->allocation_.get(), offset, size);
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkBufferError::InvalidateAllocationError),
                    .detail = string_VkResult(result),
                }
            );
        }

        return std::span(this->mapped_data_ + offset, size);
    }

    /// Returns the Vulkan buffer handle.
    [[nodiscard]] auto get_handle() const -> VkBuffer {
        return this->buffer_.get();
    }

    /// Returns the size of the buffer in bytes.
    [[nodiscard]] auto get_size() const -> VkDeviceSize {
        return this->size_;
    }

    /// Returns the size of the buffer's underlying memory allocation in bytes.
    [[nodiscard]] auto get_allocation_size() const -> VkDeviceSize {
        if (this->allocation_.get() == nullptr) {
            return 0;
        }

        VmaAllocationInfo allocation_info = {};
        vmaGetAllocationInfo(this->vma_allocator_handle_, this->allocation_.get(), &allocation_info);

        return allocation_info.size;
    }

    /// Returns a pointer to persistently-mapped host-visible memory or `nullptr` if none was created.
    [[nodiscard]] auto get_mapped_data() const -> std::byte* {
        return this->mapped_data_;
    }

    /// Returns the GPU device address or 0 if none was created.
    [[nodiscard]] auto get_device_address() const -> VkDeviceAddress {
        return this->address_;
    }

private:
    Buffer() = default;

    /// Non-owning handle for the VMA allocator.
    VmaAllocator vma_allocator_handle_ = nullptr;

    /// The buffer object.
    UniqueHandle<VkBuffer> buffer_;
    /// The memory allocation for the buffer object.
    UniqueHandle<VmaAllocation> allocation_;
    /// The size of the buffer in bytes.
    VkDeviceSize size_ = 0;

    /// Pointer to mapped memory, only valid if the buffer was created with `VMA_ALLOCATION_CREATE_MAPPED_BIT`.
    std::byte* mapped_data_ = nullptr;
    /// GPU device address, only valid if the buffer was created with `VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT`.
    VkDeviceAddress address_ = 0;
};

} // namespace cielim::gpu::vk
