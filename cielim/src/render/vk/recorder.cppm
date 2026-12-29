// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The Vulkan frame recorder.

module;

#include <cstdint>
#include <span>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

export module cielim.render.vk:recorder;

import cielim.error;
import cielim.gpu.vk;
import cielim.result;
import cielim.snapshot;
import :mesh_registry;
import :pipeline;
import :present_sink;
import :push_constants;
import :readback_sink;
import :render_target;

export namespace cielim::render::vk {

/// The pipelines used for a full render.
struct RenderPipelines {
    /// The pipeline for the scene rendering shaders.
    Pipeline scene_pipeline;
    /// The pipeline for the sensor shaders.
    Pipeline sensor_pipeline;
    /// The pipeline for the gamma correction shaders.
    Pipeline gamma_pipeline;
};

/// Records and submits a frame's rendering commands using Vulkan objects.
class Recorder {
public:
    Recorder() = default;

    // Delete copy constructors.
    Recorder(const Recorder&) = delete;
    auto operator=(const Recorder&) -> Recorder& = delete;

    // Use default move constructors.
    Recorder(Recorder&&) = default;
    auto operator=(Recorder&&) -> Recorder& = default;

    /// Records commands to render a scene to a view.
    ///
    /// @param command_buffer The command buffer into which rendering commands are to be recorded.
    /// @param render_target The render target holding the images to render to.
    /// @param render_pipelines The pipelines to be used for rendering.
    /// @param scene_data_addresses Push constant struct containing scene data device addresses.
    /// @param post_process_addresses Push constant struct containing post-processing data device addresses.
    /// @param mesh_registry The mesh registry from which the meshes to be rendered are pulled.
    /// @param instances The list of instances to render.
    static auto record_view(
        const VkCommandBuffer command_buffer,
        RenderTarget& render_target,
        const RenderPipelines& render_pipelines,
        const SceneDataPushConstants& scene_data_addresses,
        const PostProcessPushConstants& post_process_addresses,
        const MeshRegistry& mesh_registry,
        const std::span<const snapshot::Instance> instances
    ) -> void {
        gpu::vk::Image& depth_buffer_image = render_target.get_depth_ref();
        gpu::vk::Image& radiance1_image = render_target.get_radiance1_ref();
        gpu::vk::Image& radiance2_image = render_target.get_radiance2_ref();
        gpu::vk::Image& output_image = render_target.get_output_ref();

        const VkExtent2D target_extent = render_target.get_extent();

        record_scene_pass(
            command_buffer,
            render_pipelines.scene_pipeline,
            radiance1_image,
            depth_buffer_image,
            target_extent,
            scene_data_addresses,
            mesh_registry,
            instances
        );

        record_post_pass(
            command_buffer,
            render_pipelines.sensor_pipeline,
            radiance1_image,
            radiance2_image,
            target_extent,
            post_process_addresses
        );

        record_post_pass(
            command_buffer,
            render_pipelines.gamma_pipeline,
            radiance2_image,
            output_image,
            target_extent,
            post_process_addresses
        );
    }

    /// Records commands to present an image to a swapchain.
    ///
    /// @param command_buffer The command buffer into which rendering commands are to be recorded.
    /// @param render_target The render target holding the images to render to.
    /// @param present_sink The image sink that presents a rendered image to the swapchain.
    /// @return Void on success or an error code otherwise.
    static auto
    record_present(const VkCommandBuffer command_buffer, RenderTarget& render_target, const PresentSink& present_sink)
        -> Result<void> {
        // Transition the output image to transfer source.
        transition_image(command_buffer, render_target.get_output_ref(), TRANSFER_READ_STATE, false);

        const auto swapchain_image_result = present_sink.get_dest_image();

        if (!swapchain_image_result.has_value()) {
            return Err(swapchain_image_result.error().with_trace("failed to record presentation commands"));
        }

        const VkImage swapchain_image = swapchain_image_result.value();

        // Transition the swapchain image to transfer destination.
        transition_image_state(
            command_buffer,
            swapchain_image,
            {
                .layout = VK_IMAGE_LAYOUT_UNDEFINED,
                .stages = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                .access = {},
            },
            {
                .layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .stages = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                .access = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            },
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        const auto swapchain_extent_result = present_sink.get_dest_extent();

        if (!swapchain_extent_result.has_value()) {
            return Err(swapchain_extent_result.error().with_trace("failed to record presentation commands"));
        }

        const auto [swap_ext_width, swap_ext_height] = swapchain_extent_result.value();
        const auto [target_ext_width, target_ext_height] = render_target.get_extent();

        VkImageBlit2 blit_region = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_BLIT_2,
            .srcSubresource
            = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1},
            .srcOffsets
            = {{.x = 0, .y = 0, .z = 0},
               {.x = static_cast<int32_t>(target_ext_width),
                .y = static_cast<int32_t>(target_ext_height),
                .z = 1,},},
            .dstSubresource
            = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1},
            .dstOffsets
            = {{.x = 0, .y = 0, .z = 0},
               {.x = static_cast<int32_t>(swap_ext_width),
                .y = static_cast<int32_t>(swap_ext_height),
                .z = 1,},},
        };

        const VkBlitImageInfo2 blit_info = {
            .sType = VK_STRUCTURE_TYPE_BLIT_IMAGE_INFO_2,
            .srcImage = render_target.get_output_ref().get_image(),
            .srcImageLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            .dstImage = swapchain_image,
            .dstImageLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .regionCount = 1,
            .pRegions = &blit_region,
            .filter = VK_FILTER_LINEAR,
        };

        vkCmdBlitImage2(command_buffer, &blit_info);

        // Transition the swapchain image to presentation.
        transition_image_state(
            command_buffer,
            swapchain_image,
            {
                .layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .stages = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                .access = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            },
            {
                .layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                .stages = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT,
                .access = {},
            },
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        return {};
    }

    /// Records commands to copy an output image to a readback buffer.
    ///
    /// @param command_buffer The command buffer into which rendering commands are to be recorded.
    /// @param render_target The render target holding the images to render to.
    /// @param frame_index The current frame index.
    /// @param readback_sink The image sink that holds the readback buffers.
    /// @return Void on success or an error code otherwise.
    static auto record_readback(
        const VkCommandBuffer command_buffer,
        RenderTarget& render_target,
        const uint32_t frame_index,
        const ReadbackSink& readback_sink
    ) -> Result<void> {
        // Transition the output image to transfer source.
        transition_image(command_buffer, render_target.get_output_ref(), TRANSFER_READ_STATE, false);

        const auto readback_result = readback_sink.get_buffer(frame_index);

        if (!readback_result.has_value()) {
            return Err(readback_result.error().with_trace("failed to record readback commands"));
        }

        const VkBuffer readback_buffer = readback_result.value();

        const auto [width, height] = render_target.get_extent();

        const VkBufferImageCopy copy_region {
            .bufferOffset = 0,      // Copy image contents into the whole buffer.
            .bufferRowLength = 0,   // Pack tightly since the readback buffer should be sized exactly to image extent.
            .bufferImageHeight = 0, // " ".
            .imageSubresource = {
                .aspectMask = render_target.get_output_ref().get_aspect(),
                .mipLevel = 0,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
            .imageOffset = {.x = 0, .y = 0, .z = 0},
            .imageExtent = {.width = width, .height = height, .depth = 1},
        };

        vkCmdCopyImageToBuffer(
            command_buffer,
            render_target.get_output_ref().get_image(),
            render_target.get_output_ref().state_.layout,
            readback_buffer,
            1,
            &copy_region
        );

        // Transition the buffer to host (CPU) read. A transition isn't needed before the image copy to buffer because
        // waiting on the timeline semaphore with the frame counter prevents the GPU from writing while the CPU reads.
        transition_buffer_state(
            command_buffer,
            readback_buffer,
            VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_HOST_BIT,
            VK_ACCESS_2_HOST_READ_BIT
        );

        return {};
    }

    /// Begins command recording and set up command pool and buffer.
    ///
    /// This function does not wait on the timeline semaphore for the current frame. It is assumed this has already been
    /// done by the caller and all of the resources are up-to-date.
    ///
    /// @param context The Vulkan context.
    /// @param command_pool The command pool containing the command buffer to be used for rendering.
    /// @param command_buffer The command buffer into which rendering commands are to be recorded.
    /// @return Void on success or an error code otherwise.
    static auto begin_commands(
        const gpu::vk::Context& context, const VkCommandPool command_pool, const VkCommandBuffer command_buffer
    ) -> Result<void> {
        const VkDevice vk_device_handle = context.get_device();

        // Flush all commands from previous rendering.
        if (const auto result = vkResetCommandPool(vk_device_handle, command_pool, 0); result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkResourcesError::CommandPoolResetError),
                    .detail = string_VkResult(result),
                    .trace = "failed to begin command recording",
                }
            );
        }

        constexpr VkCommandBufferBeginInfo BEGIN_INFO = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        };

        // Start recording commands to the command buffer.
        if (const auto result = vkBeginCommandBuffer(command_buffer, &BEGIN_INFO); result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkResourcesError::CommandBufferBeginError),
                    .detail = string_VkResult(result),
                    .trace = "failed to begin command recording",
                }
            );
        }

        return {};
    }

    /// Ends command recording and submits to the GPU.
    ///
    /// @param context The Vulkan context.
    /// @param command_buffer The command buffer whose commands are to be submitted.
    /// @param wait_semaphores The list of info structs for the wait semaphores.
    /// @param signal_semaphores The list of info structs for the signal semaphores.
    /// @return Void on success or an error code otherwise.
    static auto submit_commands(
        const gpu::vk::Context& context,
        const VkCommandBuffer command_buffer,
        const std::span<const VkSemaphoreSubmitInfo> wait_semaphores,
        const std::span<const VkSemaphoreSubmitInfo> signal_semaphores
    ) -> Result<void> {
        if (const auto result = vkEndCommandBuffer(command_buffer); result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkResourcesError::CommandBufferEndError),
                    .detail = string_VkResult(result),
                    .trace = "failed to submit commands",
                }
            );
        }

        const VkCommandBufferSubmitInfo buffer_submit_info = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
            .commandBuffer = command_buffer,
        };

        const VkSubmitInfo2 submit_info = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
            .waitSemaphoreInfoCount = static_cast<uint32_t>(wait_semaphores.size()),
            .pWaitSemaphoreInfos = wait_semaphores.data(),
            .commandBufferInfoCount = 1,
            .pCommandBufferInfos = &buffer_submit_info,
            .signalSemaphoreInfoCount = static_cast<uint32_t>(signal_semaphores.size()),
            .pSignalSemaphoreInfos = signal_semaphores.data(),
        };

        const VkQueue graphics_queue = context.get_queue();

        if (const auto result = vkQueueSubmit2(graphics_queue, 1, &submit_info, nullptr); result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkRenderError::QueueSubmitError),
                    .detail = string_VkResult(result),
                    .trace = "failed to submit commands",
                }
            );
        }

        return {};
    }

private:
    /// Records a scene rendering pass.
    ///
    /// @param command_buffer The command buffer into which rendering commands are to be recorded.
    /// @param pipeline The shader pipeline to use for rendering the scene.
    /// @param radiance_image The image into which the scene radiance values are to be rendered.
    /// @param depth_image The image into which depth values are written.
    /// @param target_extent The extent of the render target images.
    /// @param push_constants The push constants to inject into the shader pipeline.
    /// @param mesh_registry The mesh registry from which the meshes to be rendered are pulled.
    /// @param instances The list of instances to render.
    static auto record_scene_pass(
        const VkCommandBuffer command_buffer,
        const Pipeline& pipeline,
        gpu::vk::Image& radiance_image,
        gpu::vk::Image& depth_image,
        const VkExtent2D target_extent,
        const SceneDataPushConstants& push_constants,
        const MeshRegistry& mesh_registry,
        const std::span<const snapshot::Instance> instances
    ) -> void {
        // Transition the radiance image to color write.
        transition_image(command_buffer, radiance_image, COLOR_WRITE_STATE, true);

        VkRenderingAttachmentInfo radiance_attachment_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = radiance_image.get_view(),
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = {.color = CLEAR_COLOR},
        };

        // Transition the depth image to depth write.
        transition_image(command_buffer, depth_image, DEPTH_WRITE_STATE, true);

        VkRenderingAttachmentInfo depth_attachment_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = depth_image.get_view(),
            .imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, // This could be changed to STORE if sampling is later added.
            .clearValue = {.depthStencil = CLEAR_DEPTH},
        };

        // Set up the rendering attachments.
        const VkRenderingInfo scene_render_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {.offset = {.x = 0, .y = 0}, .extent = target_extent},
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &radiance_attachment_info,
            .pDepthAttachment = &depth_attachment_info,
        };

        vkCmdBeginRendering(command_buffer, &scene_render_info);

        vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.get_handle());

        const VkViewport viewport = {
            .x = 0.0f,
            .y = 0.0f,
            .width = static_cast<float>(target_extent.width),
            .height = static_cast<float>(target_extent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };

        vkCmdSetViewport(command_buffer, 0, 1, &viewport);

        const VkRect2D scissor = {
            .offset = {.x = 0, .y = 0},
            .extent = target_extent,
        };

        vkCmdSetScissor(command_buffer, 0, 1, &scissor);

        // Inject the scene data push constants.
        vkCmdPushConstants(
            command_buffer,
            pipeline.get_layout(),
            pipeline.get_push_stages(),
            0,
            sizeof(push_constants),
            &push_constants
        );

        vkCmdBindIndexBuffer(command_buffer, mesh_registry.get_index_handle(), 0, VK_INDEX_TYPE_UINT32);

        // Render instances with the same mesh with a single draw call. This assumes all instances with a given mesh are
        // contiguous, otherwise each instance will use a single draw call which is inefficient.
        for (uint32_t first_instance = 0; first_instance < instances.size();) {
            uint32_t next_mesh_instance = first_instance + 1;
            while (
                next_mesh_instance < instances.size()
                && instances[next_mesh_instance].mesh_handle.index == instances[first_instance].mesh_handle.index
            ) {
                next_mesh_instance++;
            }

            if (const auto mesh = mesh_registry.get_mesh(instances[first_instance].mesh_handle); mesh.has_value()) {
                const uint32_t instance_count = next_mesh_instance - first_instance;
                vkCmdDrawIndexed(
                    command_buffer,
                    mesh->index_count,
                    instance_count,
                    mesh->index_offset,
                    mesh->vertex_offset,
                    first_instance
                );
            }

            first_instance = next_mesh_instance;
        }

        vkCmdEndRendering(command_buffer);
    }

    /// Records a post-processing rendering pass.
    ///
    /// @param command_buffer The command buffer into which rendering commands are to be recorded.
    /// @param pipeline The shader pipeline to use for post-processing the input image.
    /// @param input_image The image from which full-frame values are read.
    /// @param output_image The image into which full-frame post-processed values are written.
    /// @param target_extent The extent of the render target images.
    /// @param push_constants The push constants to inject into the shader pipeline.
    static auto record_post_pass(
        const VkCommandBuffer command_buffer,
        const Pipeline& pipeline,
        gpu::vk::Image& input_image,
        gpu::vk::Image& output_image,
        const VkExtent2D target_extent,
        const PostProcessPushConstants& push_constants
    ) -> void {
        // Transition the input image to shader read.
        transition_image(command_buffer, input_image, SHADER_READ_STATE, false);

        // Transition the output image to color write.
        transition_image(command_buffer, output_image, COLOR_WRITE_STATE, true);

        VkRenderingAttachmentInfo output_attachment_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = output_image.get_view(),
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        };

        const VkRenderingInfo post_render_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {.offset = {.x = 0, .y = 0}, .extent = target_extent},
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &output_attachment_info,
        };

        vkCmdBeginRendering(command_buffer, &post_render_info);

        vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.get_handle());

        const VkViewport viewport = {
            .x = 0.0f,
            .y = 0.0f,
            .width = static_cast<float>(target_extent.width),
            .height = static_cast<float>(target_extent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };

        vkCmdSetViewport(command_buffer, 0, 1, &viewport);

        const VkRect2D scissor = {
            .offset = {.x = 0, .y = 0},
            .extent = target_extent,
        };

        vkCmdSetScissor(command_buffer, 0, 1, &scissor);

        // Inject the push constants.
        vkCmdPushConstants(
            command_buffer,
            pipeline.get_layout(),
            pipeline.get_push_stages(),
            0,
            sizeof(push_constants),
            &push_constants
        );

        // Every image in the render target has the same extent, so the shader uses `Load` and needs no sampler.
        const VkDescriptorImageInfo image_info = {
            .sampler = VK_NULL_HANDLE,
            .imageView = input_image.get_view(),
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };

        const VkWriteDescriptorSet descriptor_write = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .pImageInfo = &image_info,
        };

        // Push the input image as set 0 binding 0 of the pipeline's push descriptor set so it can be read from shaders.
        vkCmdPushDescriptorSet(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.get_layout(), 0, 1, &descriptor_write
        );

        vkCmdDraw(command_buffer, 3, 1, 0, 0);

        vkCmdEndRendering(command_buffer);
    }

    /// Transitions an image from one layout to another.
    ///
    /// @param command_buffer The command buffer into which this transition should be recorded.
    /// @param image The image to be transitioned.
    /// @param new_state The new state into which the image should be transitioned.
    /// @param discard Whether the previous image data can be discarded.
    static auto transition_image(
        const VkCommandBuffer command_buffer,
        gpu::vk::Image& image,
        const gpu::vk::ImageState& new_state,
        const bool discard
    ) -> void {
        // If the previous image data can be discarded (i.e., new frame), the layout can be set to undefined so that the
        // GPU doesn't do extra work to try and convert layouts.
        if (discard) {
            image.state_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        }

        transition_image_state(command_buffer, image.get_image(), image.state_, new_state, image.get_aspect());
        image.state_ = new_state;
    }

    /// Transitions an image from one state to another.
    ///
    /// @param command_buffer The command buffer into which this transition should be recorded.
    /// @param image The image whose layout is to be transitioned.
    /// @param old_state The current (old) state of the image before the transition.
    /// @param new_state The desired (new) state of the image after the transition.
    /// @param aspect_flags The type of data contained in the image being transitioned.
    static auto transition_image_state(
        const VkCommandBuffer command_buffer,
        const VkImage image,
        const gpu::vk::ImageState& old_state,
        const gpu::vk::ImageState& new_state,
        const VkImageAspectFlags aspect_flags
    ) -> void {
        VkImageMemoryBarrier2 barrier = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = old_state.stages,
            .srcAccessMask = old_state.access,
            .dstStageMask = new_state.stages,
            .dstAccessMask = new_state.access,
            .oldLayout = old_state.layout,
            .newLayout = new_state.layout,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = {
                .aspectMask = aspect_flags,
                .baseMipLevel = 0,
                .levelCount = 1, // TODO: This needs to be changed when multiple mipped textures are supported.
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
        };

        const VkDependencyInfo dependency_info = {
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .dependencyFlags = {},
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &barrier,
        };

        vkCmdPipelineBarrier2(command_buffer, &dependency_info);
    }

    /// Transitions a buffer from one state to another.
    ///
    /// @param command_buffer The command buffer into which this transition should be recorded.
    /// @param buffer The buffer whose layout is to be transitioned.
    /// @param old_stages The current (old) stage flags of the buffer.
    /// @param old_access The current (old) access flags of the buffer.
    /// @param new_stages The desired (new) stage flags of the buffer.
    /// @param new_access The desired (new) access flags of the buffer.
    static auto transition_buffer_state(
        const VkCommandBuffer command_buffer,
        const VkBuffer buffer,
        const VkPipelineStageFlags2 old_stages,
        const VkAccessFlags2 old_access,
        const VkPipelineStageFlags2 new_stages,
        const VkAccessFlags2 new_access
    ) -> void {
        VkBufferMemoryBarrier2 barrier = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
            .srcStageMask = old_stages,
            .srcAccessMask = old_access,
            .dstStageMask = new_stages,
            .dstAccessMask = new_access,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, // Ignored because everything uses the same queue family.
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = buffer,
            .offset = 0,           // Transition the whole buffer.
            .size = VK_WHOLE_SIZE, // " ".
        };

        const VkDependencyInfo dependency_info = {
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .dependencyFlags = {},
            .bufferMemoryBarrierCount = 1,
            .pBufferMemoryBarriers = &barrier,
        };

        vkCmdPipelineBarrier2(command_buffer, &dependency_info);
    }

    // Image state for color write.
    static constexpr gpu::vk::ImageState COLOR_WRITE_STATE = {
        .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .stages = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .access = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    };
    // Image state for depth write.
    static constexpr gpu::vk::ImageState DEPTH_WRITE_STATE = {
        .layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
        .stages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
    };
    // Image state for shader read.
    static constexpr gpu::vk::ImageState SHADER_READ_STATE = {
        .layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .stages = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .access = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
    };
    // Image state for transfer read.
    static constexpr gpu::vk::ImageState TRANSFER_READ_STATE = {
        .layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .stages = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
        .access = VK_ACCESS_2_TRANSFER_READ_BIT,
    };

    // The clear color is set to black with an alpha of 1.0f.
    static constexpr VkClearColorValue CLEAR_COLOR = {0.0f, 0.0f, 0.0f, 1.0f};
    // The clear depth is set to 0.0f, i.e., the far-plane value.
    static constexpr VkClearDepthStencilValue CLEAR_DEPTH = {.depth = 0.0f, .stencil = 0};
};

} // namespace cielim::render::vk
