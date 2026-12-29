// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The render stream.

module;

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <volk/volk.h>

export module cielim.render.vk:render_stream;

import cielim.error;
import cielim.result;
import cielim.utils;
import :command_resources;
import :frame_counter;
import :pipeline;
import :present_sink;
import :readback_sink;
import :recorder;
import :render_target;
import :scene_tables;
import :scene_view;
import :shader;

export namespace cielim::render::vk {

/// The outcome flags of a render stream drawing a frame.
struct FrameStatus {
    /// The frame was drawn successfully.
    bool success{};
    /// There is no sink attached to which an image can be given.
    bool no_sink{};
    /// The render stream's sink is unavailable.
    bool sink_unavailable{};
    /// The render stream's sink's swapchain is dirty and needs to be recreated; the frame may not have been drawn.
    bool swapchain_dirty{};
};

/// A single rendering stream with a source render target into which images are rendered and a sink to which they are
/// given.
class RenderStream {
public:
    // Delete copy constructors.
    RenderStream(const RenderStream&) = delete;
    auto operator=(const RenderStream&) -> RenderStream& = delete;

    // Use default move constructor and delete move assignment.
    RenderStream(RenderStream&&) = default;
    auto operator=(RenderStream&&) -> RenderStream& = delete;

    ~RenderStream() {
        // The stream can't be destroyed until every frame is finished.
        if (const auto result = this->frame_counter_.wait_for_all(); !result.has_value()) {
            utils::log::error("{}", result.error().with_trace("failed to properly destroy render stream").message());
        }
    }

    /// Creates a render stream.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @param triple_buffer Whether rendering should be triple buffered. If not, it will be double buffered.
    /// @param shader_dir The path to the directory with the shaders to use for rendering.
    /// @param target_width The width of the render target images.
    /// @param target_height The height of the render target images.
    /// @param instance_capacity The initial instance capacity of the stream's scene view.
    /// @return A `RenderStream` object on success or an error on failure.
    static auto create(
        const gpu::vk::Context& context,
        const gpu::vk::Allocator& allocator,
        const bool triple_buffer,
        const std::filesystem::path& shader_dir,
        const uint32_t target_width,
        const uint32_t target_height,
        const uint32_t instance_capacity
    ) -> Result<RenderStream> {
        // Frames in flight are two for double buffering or three for triple buffering.
        const uint32_t frames_in_flight = triple_buffer ? 3 : 2;

        auto command_resources_result = CommandResources::create(context, frames_in_flight);

        if (!command_resources_result.has_value()) {
            return Err(command_resources_result.error().with_trace("failed to create render stream"));
        }

        auto frame_counter_result = FrameCounter::create(context);

        if (!frame_counter_result.has_value()) {
            return Err(frame_counter_result.error().with_trace("failed to create render stream"));
        }

        auto render_pipelines_result = create_view_pipelines(context, shader_dir);

        if (!render_pipelines_result.has_value()) {
            return Err(render_pipelines_result.error().with_trace("failed to create render stream"));
        }

        auto render_target_result = RenderTarget::create(context, allocator, target_width, target_height);

        if (!render_target_result.has_value()) {
            return Err(render_target_result.error().with_trace("failed to create render stream"));
        }

        auto scene_view_result = SceneView::create(context, allocator, frames_in_flight, instance_capacity);

        if (!scene_view_result.has_value()) {
            return Err(scene_view_result.error().with_trace("failed to create render stream"));
        }

        auto scene_tables_result = SceneTables::create(context, allocator, frames_in_flight, instance_capacity);

        if (!scene_tables_result.has_value()) {
            return Err(scene_tables_result.error().with_trace("failed to create render stream"));
        }

        utils::log::info(
            "Created render stream ({}x{}, {} frames in flight)", target_width, target_height, frames_in_flight
        );

        return RenderStream(
            std::move(command_resources_result).value(),
            std::move(frame_counter_result).value(),
            std::move(render_pipelines_result).value(),
            std::move(render_target_result).value(),
            std::move(scene_view_result).value(),
            std::move(scene_tables_result).value(),
            frames_in_flight
        );
    }

    /// Attaches a presentation sink to the render stream.
    ///
    /// This doesn't do anything if a presentation sink is already attached to the render stream.
    ///
    /// @param context The Vulkan context.
    /// @param swapchain The swapchain to link to the presentation sink. This must outlive the render stream or at least
    /// until the presentation sink is reset.
    /// @return Void on success or an error code otherwise.
    auto attach_present_sink(const gpu::vk::Context& context, const Swapchain& swapchain) -> Result<void> {
        if (this->present_sink_.has_value()) {
            utils::log::warn("Could not attach presentation sink to render stream because one was already attached");
            return {};
        }

        auto result = PresentSink::create(context, swapchain, this->frames_in_flight_);

        if (!result.has_value()) {
            return Err(result.error().with_trace("failed to attach presentation sink to render stream"));
        }

        this->present_sink_.emplace(std::move(result).value());

        if (swapchain.is_empty()) {
            utils::log::info("Attached presentation sink for empty swapchain to render stream");
        } else {
            const auto [width, height] = swapchain.get_extent().value();
            const auto num_images = swapchain.get_num_images().value();
            utils::log::info(
                "Attached presentation sink for swapchain ({}x{}, {} images) to render stream",
                width,
                height,
                num_images
            );
        }

        return {};
    }

    /// Attaches a readback sink to the render stream.
    ///
    /// This doesn't do anything if a readback sink is already attached to the render stream.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @return Void on success or an error code otherwise.
    auto attach_readback_sink(const gpu::vk::Context& context, const gpu::vk::Allocator& allocator) -> Result<void> {
        if (this->readback_sink_.has_value()) {
            utils::log::warn("Could not attach readback sink to render stream because one was already attached");
            return {};
        }

        const auto [width, height] = this->render_target_.get_extent();
        auto result = ReadbackSink::create(context, allocator, this->frames_in_flight_, width, height);

        if (!result.has_value()) {
            return Err(result.error().with_trace("failed to attach readback sink to render stream"));
        }

        this->readback_sink_.emplace(std::move(result).value());

        utils::log::info("Attached readback sink to render stream");

        return {};
    }

    /// Detaches the presentation sink.
    ///
    /// This necessarily waits for every frame in flight to finish rendering before the sink can reset.
    ///
    /// @return Void on success or an error code otherwise.
    auto detach_present_sink() -> Result<void> {
        // The sink can't be reset until every frame in flight is finished.
        if (const auto result = this->frame_counter_.wait_for_all(); !result.has_value()) {
            return Err(result.error().with_trace("failed to reset presentation sink"));
        }

        this->present_sink_.reset();

        return {};
    }

    /// Detaches the readback sink.
    ///
    /// This necessarily waits for every frame in flight to finish rendering before the sink can reset.
    ///
    /// @return Void on success or an error code otherwise.
    auto detach_readback_sink() -> Result<void> {
        // The sink can't be reset until every frame in flight is finished.
        if (const auto result = this->frame_counter_.wait_for_all(); !result.has_value()) {
            return Err(result.error().with_trace("failed to reset readback sink"));
        }

        this->readback_sink_.reset();

        return {};
    }

    /// Draws a frame to the render stream's render target and gives it to the sink.
    ///
    /// @param context The Vulkan context.
    /// @param mesh_registry The mesh registry from which the meshes to be rendered are pulled.
    /// @param instances The list of instances to render.
    /// @return A `FrameStatus` on success or an error code otherwise.
    auto draw_frame(
        const gpu::vk::Context& context,
        const MeshRegistry& mesh_registry,
        const std::span<const snapshot::Instance> instances
    ) -> Result<FrameStatus> {
        FrameStatus status{};

        // Skip rendering if there is no sink.
        if (!this->present_sink_.has_value() && !this->readback_sink_.has_value()) {
            status.no_sink = true;
            return status;
        }

        // The slot in the frame-in-flight buffer to render to; 0-1 for double-buffering, 0-2 for triple-buffering.
        const uint32_t frame_index = this->frame_counter_.get_current_index(this->frames_in_flight_);

        // Wait until the frame that last used this slot has finished on the GPU (no-op for the first frames).
        if (const auto result = this->frame_counter_.wait_for_slot(this->frames_in_flight_); !result.has_value()) {
            return Err(result.error().with_trace("failed to draw frame"));
        }

        if (this->present_sink_.has_value()) {
            auto& present_sink = this->present_sink_.value();

            // Skip rendering if the sink isn't otherwise available.
            if (!present_sink.is_available()) {
                status.sink_unavailable = true;
                return status;
            }

            const auto acquire_result = present_sink.acquire_image(frame_index);

            if (!acquire_result.has_value()) {
                return Err(acquire_result.error().with_trace("failed to draw frame"));
            }

            if (acquire_result.value() == PresentStatus::SwapchainOutOfDate) {
                status.swapchain_dirty = true;
                return status; // Skip rendering if the swapchain is out of date.
            }
            if (acquire_result.value() == PresentStatus::SwapchainSubOptimal) {
                status.swapchain_dirty = true;
            }
        }

        // Get GPU command resources for the frame in the frame buffer we're rendering to.

        const auto command_pool_result = this->command_resources_.get_command_pool(frame_index);

        if (!command_pool_result.has_value()) {
            return Err(command_pool_result.error().with_trace("failed to draw frame"));
        }

        VkCommandPool command_pool = command_pool_result.value();

        const auto command_buffer_result = this->command_resources_.get_command_buffer(frame_index);

        if (!command_buffer_result.has_value()) {
            return Err(command_buffer_result.error().with_trace("failed to draw frame"));
        }

        VkCommandBuffer command_buffer = command_buffer_result.value();

        if (const auto result = Recorder::begin_commands(context, command_pool, command_buffer); !result.has_value()) {
            return Err(result.error().with_trace("failed to draw frame"));
        }

        const auto geometry_info_address = mesh_registry.get_geometry_info_address();

        const auto scene_info_address_result = this->scene_tables_.get_scene_info_address(frame_index);

        if (!scene_info_address_result.has_value()) {
            return Err(scene_info_address_result.error().with_trace("failed to draw frame"));
        }

        const auto view_info_address_result = this->scene_view_.get_view_info_address(frame_index);

        if (!view_info_address_result.has_value()) {
            return Err(view_info_address_result.error().with_trace("failed to draw frame"));
        }

        const SceneDataPushConstants scene_data_push_constants = {
            .geometry_info_address = geometry_info_address,
            .scene_info_address = scene_info_address_result.value(),
            .view_info_address = view_info_address_result.value(),
        };

        const PostProcessPushConstants post_process_push_constants = {
            .scene_info_address = scene_info_address_result.value(),
            .view_info_address = view_info_address_result.value(),
        };

        Recorder::record_view(
            command_buffer,
            this->render_target_,
            this->render_pipelines_,
            scene_data_push_constants,
            post_process_push_constants,
            mesh_registry,
            instances
        );

        std::vector<VkSemaphoreSubmitInfo> wait_info;
        std::vector<VkSemaphoreSubmitInfo> signal_info;

        // The frame counter should be signaled when all commands have been executed and the command pool can be reused.
        signal_info.emplace_back(this->frame_counter_.get_signal_info(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT));

        if (this->present_sink_.has_value()) {
            auto& present_sink = this->present_sink_.value();

            if (const auto result = Recorder::record_present(command_buffer, this->render_target_, present_sink);
                !result.has_value()) {
                return Err(result.error().with_trace("failed to draw frame"));
            }

            const auto present_wait_result = present_sink.get_wait_info(frame_index);

            if (!present_wait_result.has_value()) {
                return Err(present_wait_result.error().with_trace("failed to draw frame"));
            }

            const auto present_signal_result = present_sink.get_signal_info();

            if (!present_signal_result.has_value()) {
                return Err(present_signal_result.error().with_trace("failed to draw frame"));
            }

            wait_info.emplace_back(present_wait_result.value());
            signal_info.emplace_back(present_signal_result.value());
        }

        if (const auto result = Recorder::submit_commands(context, command_buffer, wait_info, signal_info);
            !result.has_value()) {
            return Err(result.error().with_trace("failed to draw frame"));
        }

        // The frame's commands have been submitted, so its slot in the frame counter is now spoken for.
        this->frame_counter_.increment();

        if (this->present_sink_.has_value()) {
            auto& present_sink = this->present_sink_.value();

            const auto present_result = present_sink.present_to_swapchain(context);

            if (!present_result.has_value()) {
                return Err(present_result.error().with_trace("failed to draw frame"));
            }

            if (present_result.value() != PresentStatus::Success) {
                status.swapchain_dirty = true;
            }
        }

        status.success = true;

        return status;
    }

    /// Updates the render stream's scene data for the current frame in flight.
    ///
    /// The current frame in flight is advanced only after a frame draw.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @param instances The instance list from which the scene view and tables are to be updated.
    /// @param camera The camera from which the scene view is to be updated.
    /// @param sun_position The scene inertial frame position of the sun from which the scene view is to be updated.
    /// @param wavelengths The sample wavelengths in nanometers from which the scene tables are to be updated.
    /// @return Void on success or an error code otherwise.
    auto update(
        const gpu::vk::Context& context,
        const gpu::vk::Allocator& allocator,
        const std::span<const snapshot::Instance> instances,
        const snapshot::Camera& camera,
        const math::DVec3& sun_position,
        const std::span<const float, 3> wavelengths
    ) -> Result<void> {
        const auto [curr_width, curr_height] = this->render_target_.get_extent();
        const auto [camera_width, camera_height] = camera.get_resolution();

        // Update the render target resolution if the view's camera resolution does not match the current resolution.
        if (curr_width != camera_width || curr_height != camera_height) {
            const auto result = this->render_target_.recreate(context, allocator, camera_width, camera_height);
            if (!result.has_value()) {
                return Err(result.error().with_trace("failed to update render stream"));
            }
            utils::log::info("Recreated render target with extent {}x{}", camera_width, camera_height);
        }

        // The slot in the frame-in-flight buffer to update; 0-1 for double-buffering, 0-2 for triple-buffering.
        const uint32_t frame_index = this->frame_counter_.get_current_index(this->frames_in_flight_);

        // Wait until the frame that last used this slot has finished on the GPU (no-op for the first frames).
        if (const auto result = this->frame_counter_.wait_for_slot(this->frames_in_flight_); !result.has_value()) {
            return Err(result.error().with_trace("failed to update render stream"));
        }

        if (const auto result = this->scene_view_.update(frame_index, instances, camera, sun_position);
            !result.has_value()) {
            return Err(result.error().with_trace("failed to update render stream"));
        }

        if (const auto result = this->scene_tables_.update(frame_index, instances, wavelengths); !result.has_value()) {
            return Err(result.error().with_trace("failed to update render stream"));
        }

        return {};
    }

private:
    RenderStream(
        CommandResources&& command_resources,
        FrameCounter&& frame_counter,
        RenderPipelines&& render_pipelines,
        RenderTarget&& render_target,
        SceneView&& scene_view,
        SceneTables&& scene_tables,
        const uint32_t frames_in_flight
    ) :
        command_resources_(std::move(command_resources)), frame_counter_(std::move(frame_counter)),
        render_pipelines_(std::move(render_pipelines)), render_target_(std::move(render_target)),
        scene_view_(std::move(scene_view)), scene_tables_(std::move(scene_tables)) {
        this->frames_in_flight_ = frames_in_flight;
    }

    /// Creates the shader pipelines for the render stream.
    static auto create_view_pipelines(const gpu::vk::Context& context, const std::filesystem::path& shader_dir)
        -> Result<RenderPipelines> {
        auto scene_pipeline_result = create_pipeline(
            context,
            shader_dir / "lighting.spv",
            {
                .color_format = RenderTarget::RADIANCE_FORMAT,
                .depth_format = RenderTarget::DEPTH_FORMAT,
                .push_stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                .push_size = sizeof(SceneDataPushConstants),
            }
        );

        if (!scene_pipeline_result.has_value()) {
            return scene_pipeline_result.propagate();
        }

        // Each post pass reads its input image through a push descriptor.
        constexpr std::array INPUT_IMAGE_BINDING = {
            VkDescriptorSetLayoutBinding{
                .binding = 0,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            },
        };

        auto sensor_pipeline_result = create_pipeline(
            context,
            shader_dir / "sensor.spv",
            {
                .color_format = RenderTarget::RADIANCE_FORMAT,
                .depth_format = VK_FORMAT_UNDEFINED,
                .push_stages = VK_SHADER_STAGE_FRAGMENT_BIT,
                .push_size = sizeof(PostProcessPushConstants),
                .push_descriptor_bindings = INPUT_IMAGE_BINDING,
            }
        );

        if (!sensor_pipeline_result.has_value()) {
            return sensor_pipeline_result.propagate();
        }

        auto gamma_pipeline_result = create_pipeline(
            context,
            shader_dir / "gamma.spv",
            {
                .color_format = RenderTarget::OUTPUT_FORMAT,
                .depth_format = VK_FORMAT_UNDEFINED,
                .push_stages = VK_SHADER_STAGE_FRAGMENT_BIT,
                .push_size = sizeof(PostProcessPushConstants),
                .push_descriptor_bindings = INPUT_IMAGE_BINDING,
            }
        );

        if (!gamma_pipeline_result.has_value()) {
            return gamma_pipeline_result.propagate();
        }

        return RenderPipelines{
            .scene_pipeline = std::move(scene_pipeline_result).value(),
            .sensor_pipeline = std::move(sensor_pipeline_result).value(),
            .gamma_pipeline = std::move(gamma_pipeline_result).value(),
        };
    }

    /// Creates a pipeline for the render stream.
    static auto create_pipeline(
        const gpu::vk::Context& context, const std::filesystem::path& shader_path, const PipelineConfig& pipeline_config
    ) -> Result<Pipeline> {
        auto shader_result = Shader::create(context, shader_path);

        if (!shader_result.has_value()) {
            return shader_result.propagate();
        }

        const auto shader = std::move(shader_result).value();

        // Hard-code two-stage shaders; this could be changed if the need ever comes up.
        const std::array shader_stages = {
            ShaderStage{
                .stage_flag = VK_SHADER_STAGE_VERTEX_BIT,
                .shader_module = shader,
                .entry_point = "VertMain",
            },
            ShaderStage{
                .stage_flag = VK_SHADER_STAGE_FRAGMENT_BIT,
                .shader_module = shader,
                .entry_point = "FragMain",
            },
        };

        return Pipeline::create(context, pipeline_config, shader_stages);
    }

    /// The number of frames in flight for the render stream.
    uint32_t frames_in_flight_;
    /// The command pools and command buffers used for GPU command recording and submission.
    CommandResources command_resources_;
    /// The counter used to pace frame rendering.
    FrameCounter frame_counter_;
    /// The pipelines used for rendering.
    RenderPipelines render_pipelines_;
    /// The render target whose images are to be rendered into.
    RenderTarget render_target_;
    /// The scene view used for rendering.
    SceneView scene_view_;
    /// The info tables corresponding to the view used for rendering.
    SceneTables scene_tables_;

    /// A sink that presents rendered images to a swapchain.
    std::optional<PresentSink> present_sink_;
    /// A sink that reads back image data from the GPU to host RAM.
    std::optional<ReadbackSink> readback_sink_;
};

} // namespace cielim::render::vk
