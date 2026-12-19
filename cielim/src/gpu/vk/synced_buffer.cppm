// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: A device buffer synced with a CPU mirror.

module;

#include <cstdint>
#include <format>
#include <system_error>
#include <utility>
#include <vector>

#include <volk/volk.h>

export module cielim.gpu.vk:synced_buffer;

import cielim.error;
import cielim.helpers;
import cielim.result;
import :allocator;
import :context;
import :device_buffer;

export namespace cielim::gpu::vk {

/// A device-local GPU buffer synced with a CPU mirror.
///
/// This should be used for buffers whose data is global and must be accessed from the CPU. Using this type avoids
/// having to do slow GPU buffer readbacks to the CPU.
///
/// @tparam T The element type.
template <typename T>
class SyncedBuffer {
public:
    // Delete copy constructors.
    SyncedBuffer(const SyncedBuffer&) = delete;
    auto operator=(const SyncedBuffer&) -> SyncedBuffer& = delete;

    // Use default move constructor and delete move assignment.
    SyncedBuffer(SyncedBuffer&&) = default;
    auto operator=(SyncedBuffer&&) -> SyncedBuffer& = delete;

    ~SyncedBuffer() = default;

    /// Creates the synced buffer with an empty CPU mirror.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @param element_capacity The number of elements the GPU buffer can hold.
    /// @param usage_flags Intended usage flags for the GPU buffer.
    /// @return A `SyncedBuffer` object on success or an error on failure.
    static auto create(
        const Context& context,
        const Allocator& allocator,
        const uint32_t element_capacity,
        const VkBufferUsageFlags usage_flags = {}
    ) -> Result<SyncedBuffer> {
        auto buffer_result = DeviceBuffer<T>::create(context, allocator, element_capacity, usage_flags);

        if (!buffer_result.has_value()) {
            return buffer_result.propagate();
        }

        return SyncedBuffer(element_capacity, std::move(buffer_result).value());
    }

    /// Appends an element to the CPU mirror and GPU buffer.
    ///
    /// This is safe to call with frames in flight as nothing should be referencing the new element yet.
    ///
    /// @param value The element to append.
    /// @return The index of the new element on success or an error on failure.
    auto push_back(const T& value) -> Result<uint32_t> {
        // TODO: This should ideally resize the GPU buffers instead.
        if (this->cpu_mirror_.size() >= this->capacity_) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkBufferError::BufferOverflow),
                    .detail = std::format("synced buffer is full ({} elements)", this->capacity_),
                }
            );
        }

        const auto index = static_cast<uint32_t>(this->cpu_mirror_.size());

        if (const auto result = this->gpu_buffer_.write(index, value); !result.has_value()) {
            return Err(result.error().with_trace("failed to append to synced buffer"));
        }

        this->cpu_mirror_.push_back(value);

        return index;
    }

    /// Returns an element from the CPU mirror.
    ///
    /// @param index The index of the element.
    /// @return A copy of the element on success or an error on failure.
    auto at(const uint32_t index) const -> Result<T> {
        return try_at(this->cpu_mirror_, index);
    }

    /// Returns the number of elements currently in the mirror and buffer.
    [[nodiscard]] auto get_num_elements() const -> uint32_t {
        return static_cast<uint32_t>(this->cpu_mirror_.size());
    }

    /// Returns the maximum number of elements that can be held.
    [[nodiscard]] auto get_capacity() const -> uint32_t {
        return this->capacity_;
    }

    /// Returns the Vulkan buffer handle of the buffer.
    [[nodiscard]] auto get_handle() const -> VkBuffer {
        return this->gpu_buffer_.get_handle();
    }

    /// Returns the GPU device address of the buffer.
    [[nodiscard]] auto get_address() const -> VkDeviceAddress {
        return this->gpu_buffer_.get_address();
    }

private:
    SyncedBuffer(const uint32_t capacity, DeviceBuffer<T>&& gpu_buffer) :
        capacity_(capacity), gpu_buffer_(std::move(gpu_buffer)) {
        this->cpu_mirror_.reserve(capacity);
    }

    /// The max number of elements to hold.
    ///
    /// TODO: This should be replaced with buffer resizing at some point.
    uint32_t capacity_ = 0;
    /// The CPU mirror and the source of truth for the buffer.
    std::vector<T> cpu_mirror_;
    /// The GPU buffer.
    DeviceBuffer<T> gpu_buffer_;
};

} // namespace cielim::gpu::vk
