// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The readback sink.

module;

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

export module cielim.render.vk:readback_sink;

import cielim.error;
import cielim.gpu.vk;
import cielim.helpers;
import cielim.result;
import cielim.utils;

export namespace cielim::render::vk {

/// An image sink that reads back image data from the GPU to the CPU.
class ReadbackSink {
public:
    // Delete copy constructors.
    ReadbackSink(const ReadbackSink&) = delete;
    auto operator=(const ReadbackSink&) -> ReadbackSink& = delete;

    // Use default move constructor and delete move assignment.
    ReadbackSink(ReadbackSink&&) = default;
    auto operator=(ReadbackSink&&) -> ReadbackSink& = delete;

    ~ReadbackSink() = default;

    /// Creates the readback sink.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @param frames_in_flight The number of frames in flight.
    /// @param width The width of the readback images.
    /// @param height The height of the readback images.
    /// @return A `ReadbackSink` object on success or an error on failure.
    static auto create(
        const gpu::vk::Context& context,
        const gpu::vk::Allocator& allocator,
        const uint32_t frames_in_flight,
        const uint32_t width,
        const uint32_t height
    ) -> Result<ReadbackSink> {
        ReadbackSink sink;

        sink.extent_ = {.width = width, .height = height};
        const uint32_t num_elements = width * height * 4; // There are 4 channels (RGBA) per pixel.

        sink.resources_.reserve(frames_in_flight);

        for (uint32_t i = 0; i < frames_in_flight; i++) {
            auto result = gpu::vk::ReadbackBuffer<uint16_t>::create(context, allocator, num_elements);

            if (!result.has_value()) {
                return Err(result.error().with_trace("failed to create readback sink"));
            }

            sink.resources_.emplace_back(Resources{.readback_buffer = std::move(result).value()});
        }

        return sink;
    }

    /// Marks the readback for the current frame in flight with the requested frame number.
    ///
    /// This should be called after commands have been submitted to the GPU.
    ///
    /// @param frame_index The current frame index.
    /// @param frame_number The number of the frame to read back for the current frame in flight.
    /// @return Void on success or an error otherwise.
    auto mark_readback_frame(const uint32_t frame_index, const uint64_t frame_number) -> Result<void> {
        const auto result = try_at_ref_mut(this->resources_, frame_index);

        if (!result.has_value()) {
            return Err(result.error().with_trace("failed to mark readback frame"));
        }

        result.value().get().frame_number = frame_number;

        return {};
    }

    /// Reads the data from the readback buffer for the current frame in flight.
    ///
    /// This should be called after the GPU has finished writing to the readback buffer.
    ///
    /// The returned contents are a read-only view into the buffer and should not be used after the buffer's contents
    /// have been modified or destroyed.
    ///
    /// @param frame_number The number of the frame to read back for the current frame in flight.
    /// @return Readback buffer data span on success or an error otherwise.
    auto read(const uint64_t frame_number) const -> Result<std::span<const uint16_t>> {
        // Calculate the frame index from the requested frame number and the number of frames in flight.
        const auto frame_index = static_cast<uint32_t>(frame_number % this->resources_.size());

        const auto resource_result = try_at_ref(this->resources_, frame_index);

        if (!resource_result.has_value()) {
            return Err(resource_result.error().with_trace("failed to read read back data"));
        }

        if (frame_number != resource_result.value().get().frame_number) {
            return {};
        }

        const auto read_result = resource_result.value().get().readback_buffer.read(0);

        if (!read_result.has_value()) {
            return Err(read_result.error().with_trace("failed to read read back data"));
        }

        return read_result.value();
    }

    /// Returns the Vulkan buffer object for the readback buffer for the current frame in flight.
    ///
    /// @param frame_index The current frame index.
    auto get_buffer(const uint32_t frame_index) const -> Result<VkBuffer> {
        const auto result = try_at_ref(this->resources_, frame_index);

        if (!result.has_value()) {
            return Err(result.error().with_trace("failed to get readback buffer"));
        }

        return result.value().get().readback_buffer.get_handle();
    }

    /// Returns the extent of the readback images.
    [[nodiscard]] auto get_extent() const -> VkExtent2D {
        return this->extent_;
    }

private:
    ReadbackSink() = default;

    /// The resources for a readback request.
    struct Resources {
        /// The buffer containing 16-bit frame readback data.
        gpu::vk::ReadbackBuffer<uint16_t> readback_buffer;
        /// The frame number for the frame whose data is in the readback buffer.
        std::optional<uint64_t> frame_number;
    };

    /// The readback image extent.
    VkExtent2D extent_ = {.width = 0, .height = 0};

    /// The list of readback resources for each frame in flight.
    std::vector<Resources> resources_;
};

} // namespace cielim::render::vk
