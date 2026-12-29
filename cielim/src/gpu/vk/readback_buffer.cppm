// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The readback buffer.

module;

#include <cstdint>
#include <span>
#include <utility>

#include <volk/volk.h>

#include <vma/vk_mem_alloc.h>

export module cielim.gpu.vk:readback_buffer;

import cielim.result;
import :allocator;
import :buffer;
import :context;

export namespace cielim::gpu::vk {

/// A host-local buffer allocated in system RAM that can be written to from the GPU.
///
/// @tparam T The element type.
template <typename T>
class ReadbackBuffer {
public:
    // Delete copy constructors.
    ReadbackBuffer(const ReadbackBuffer&) = delete;
    auto operator=(const ReadbackBuffer&) -> ReadbackBuffer& = delete;

    // Use default move constructor and delete move assignment.
    ReadbackBuffer(ReadbackBuffer&&) = default;
    auto operator=(ReadbackBuffer&&) -> ReadbackBuffer& = delete;

    ~ReadbackBuffer() = default;

    /// Creates the readback buffer.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @param element_capacity The total number of elements the buffer should hold.
    /// @param usage_flags Intended usage flags for the buffer.
    /// @return A `ReadbackBuffer` object on success or an error on failure.
    static auto create(
        const Context& context,
        const Allocator& allocator,
        const uint32_t element_capacity,
        const VkBufferUsageFlags usage_flags = {}
    ) -> Result<ReadbackBuffer> {
        auto buffer_result = Buffer::create(
            context,
            allocator,
            element_capacity * sizeof(T),
            VK_BUFFER_USAGE_TRANSFER_DST_BIT | usage_flags, // Transfer destination usage is always needed for readback.
            VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
        );

        if (!buffer_result.has_value()) {
            return buffer_result.propagate();
        }

        return ReadbackBuffer(std::move(buffer_result).value());
    }

    /// Reads the contents of the readback buffer.
    ///
    /// The buffer contents should only be read when the GPU will not be writing to the buffer; otherwise, the read
    /// contents may contain stale and/or untrustworthy data.
    ///
    /// The returned contents are a read-only view into the buffer and should not be used after the buffer's contents
    /// have been modified or destroyed.
    ///
    /// @param slot_offset The slot in the buffer at which the read should start.
    /// @return The read-only buffer contents on success or an error code otherwise.
    auto read(const uint32_t slot_offset) const -> Result<std::span<const T>> {
        const auto offset = slot_offset * sizeof(T);
        const auto size = this->gpu_buffer_.get_size() - offset; // Read the whole contents starting from the offset.

        const auto result = this->gpu_buffer_.direct_read(offset, size);

        if (!result.has_value()) {
            return result.propagate();
        }

        const auto bytes = result.value();

        return std::span<const T>(reinterpret_cast<const T*>(bytes.data()), bytes.size() / sizeof(T));
    }

    /// Returns the Vulkan buffer handle.
    [[nodiscard]] auto get_handle() const -> VkBuffer {
        return this->gpu_buffer_.get_handle();
    }

private:
    explicit ReadbackBuffer(Buffer&& gpu_buffer) : gpu_buffer_(std::move(gpu_buffer)) {
    }

    /// The GPU buffer object.
    Buffer gpu_buffer_;
};

} // namespace cielim::gpu::vk
