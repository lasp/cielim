// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The program entry point.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <SDL3/SDL_main.h> // This has to be the last SDL include.

import cielim.error;
import cielim.gpu.vk;
import cielim.math;
import cielim.mesh;
import cielim.platform;
import cielim.render.vk;
import cielim.result;
import cielim.snapshot;
import cielim.utils;

static auto fatal_error(const cielim::platform::Window* window, const std::string& message) -> void {
    cielim::utils::log::critical("{}", message);

    if (window != nullptr) {
        window->error_popup(message);
    }
}

static auto run(const std::filesystem::path& base_path) -> int;

auto main(int argc, char* argv[]) -> int {
    // Create Vulkan specific log for validation layers.
    cielim::utils::log::init_log("log-vulkan");

    // Create default main log.
    cielim::utils::log::init_log("log-cielim");

    // Set global log format.
    cielim::utils::log::set_pattern("[%Y-%m-%d %H:%M:%S.%e] %n - %^%l%$: %v");

    // Set lowest rendered level to trace, i.e., everything is logged.
    cielim::utils::log::set_level(cielim::utils::log::level::trace);

    // Flush warnings and above immediately instead of buffering.
    cielim::utils::log::flush_on(cielim::utils::log::level::warn);

    if (volkInitialize() != VK_SUCCESS) {
        fatal_error(nullptr, "Volk failed to initialize!");
        return EXIT_FAILURE;
    }

    const char* base_path_raw = SDL_GetBasePath();

    if (base_path_raw == nullptr) {
        fatal_error(nullptr, fmt::format("Failed to find executable location: {}", SDL_GetError()));
        return EXIT_FAILURE;
    }

    // Path to the executable.
    const std::filesystem::path base_path(base_path_raw);

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        fatal_error(nullptr, fmt::format("Failed to initialize SDL3: {}", SDL_GetError()));
        return EXIT_FAILURE;
    }

    const int return_val = run(base_path);

    SDL_Quit();

    return return_val;
}

auto run(const std::filesystem::path& base_path) -> int {
    constexpr int WINDOW_WIDTH = 1280;
    constexpr int WINDOW_HEIGHT = 720;

    // The resolution the scene is rendered at
    constexpr uint32_t RENDER_WIDTH = 1280;
    constexpr uint32_t RENDER_HEIGHT = 720;

    constexpr bool TRIPLE_BUFFER = false;

    auto window_result = cielim::platform::Window::create(
        "cielim", WINDOW_WIDTH, WINDOW_HEIGHT, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE
    );

    if (!window_result.has_value()) {
        fatal_error(nullptr, window_result.error().message());
        return EXIT_FAILURE;
    }

    auto window = std::move(window_result).value();

    auto context_result = cielim::gpu::vk::Context::create();

    if (!context_result.has_value()) {
        fatal_error(&window, context_result.error().message());
        return EXIT_FAILURE;
    }

    auto vk_context = std::move(context_result).value();

    auto allocator_result = cielim::gpu::vk::Allocator::create(vk_context);

    if (!allocator_result.has_value()) {
        fatal_error(&window, allocator_result.error().message());
        return EXIT_FAILURE;
    }

    auto vk_allocator = std::move(allocator_result).value();

    auto swapchain_result = cielim::render::vk::Swapchain::create(vk_context, window);

    if (!swapchain_result.has_value()) {
        fatal_error(&window, swapchain_result.error().message());
        return EXIT_FAILURE;
    }

    auto vk_swapchain = std::move(swapchain_result).value();

    auto present_sink_result = cielim::render::vk::PresentSink::create(vk_context, vk_swapchain, TRIPLE_BUFFER);

    if (!present_sink_result.has_value()) {
        fatal_error(&window, present_sink_result.error().message());
        return EXIT_FAILURE;
    }

    auto present_sink = std::move(present_sink_result).value();

    auto render_target_result
        = cielim::render::vk::RenderTarget::create(vk_context, vk_allocator, RENDER_WIDTH, RENDER_HEIGHT);

    if (!render_target_result.has_value()) {
        fatal_error(&window, render_target_result.error().message());
        return EXIT_FAILURE;
    }

    auto render_target = std::move(render_target_result).value();

    auto frame_resources_result = cielim::render::vk::FrameResources::create(vk_context, TRIPLE_BUFFER);

    if (!frame_resources_result.has_value()) {
        fatal_error(&window, frame_resources_result.error().message());
        return EXIT_FAILURE;
    }

    auto vk_frame_resources = std::move(frame_resources_result).value();

    const uint32_t frames_in_flight = vk_frame_resources.get_frames_in_flight();

    const std::filesystem::path shader_dir = base_path / "content" / "shaders";

    auto scene_shader_result = cielim::render::vk::Shader::create(vk_context, shader_dir / "lighting.spv");

    if (!scene_shader_result.has_value()) {
        fatal_error(&window, scene_shader_result.error().message());
        return EXIT_FAILURE;
    }

    const auto scene_shader = std::move(scene_shader_result).value();

    const std::array scene_shader_stages = {
        cielim::render::vk::ShaderStage{
            .stage_flag = VK_SHADER_STAGE_VERTEX_BIT,
            .shader_module = scene_shader,
            .entry_point = "VertMain",
        },
        cielim::render::vk::ShaderStage{
            .stage_flag = VK_SHADER_STAGE_FRAGMENT_BIT,
            .shader_module = scene_shader,
            .entry_point = "FragMain",
        },
    };

    const cielim::render::vk::PipelineConfig scene_pipeline_config = {
        .color_format = cielim::render::vk::RenderTarget::RADIANCE_FORMAT,
        .depth_format = cielim::render::vk::RenderTarget::DEPTH_FORMAT,
        .push_stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .push_size = sizeof(cielim::render::vk::SceneDataPushConstants),
    };

    auto scene_pipeline_result
        = cielim::render::vk::Pipeline::create(vk_context, scene_pipeline_config, scene_shader_stages);

    if (!scene_pipeline_result.has_value()) {
        fatal_error(&window, scene_pipeline_result.error().message());
        return EXIT_FAILURE;
    }

    const auto scene_pipeline = std::move(scene_pipeline_result).value();

    // Each post pass reads its input image through a push descriptor.
    constexpr std::array INPUT_IMAGE_BINDING = {
        VkDescriptorSetLayoutBinding{
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        },
    };

    auto sensor_shader_result = cielim::render::vk::Shader::create(vk_context, shader_dir / "sensor.spv");

    if (!sensor_shader_result.has_value()) {
        fatal_error(&window, sensor_shader_result.error().message());
        return EXIT_FAILURE;
    }

    const auto sensor_shader = std::move(sensor_shader_result).value();

    const std::array sensor_shader_stages = {
        cielim::render::vk::ShaderStage{
            .stage_flag = VK_SHADER_STAGE_VERTEX_BIT,
            .shader_module = sensor_shader,
            .entry_point = "VertMain",
        },
        cielim::render::vk::ShaderStage{
            .stage_flag = VK_SHADER_STAGE_FRAGMENT_BIT,
            .shader_module = sensor_shader,
            .entry_point = "FragMain",
        },
    };

    const cielim::render::vk::PipelineConfig sensor_pipeline_config = {
        .color_format = cielim::render::vk::RenderTarget::RADIANCE_FORMAT,
        .depth_format = VK_FORMAT_UNDEFINED,
        .push_stages = VK_SHADER_STAGE_FRAGMENT_BIT,
        .push_size = sizeof(cielim::render::vk::PostProcessPushConstants),
        .push_descriptor_bindings = INPUT_IMAGE_BINDING,
    };

    auto sensor_pipeline_result
        = cielim::render::vk::Pipeline::create(vk_context, sensor_pipeline_config, sensor_shader_stages);

    if (!sensor_pipeline_result.has_value()) {
        fatal_error(&window, sensor_pipeline_result.error().message());
        return EXIT_FAILURE;
    }

    const auto sensor_pipeline = std::move(sensor_pipeline_result).value();

    auto gamma_shader_result = cielim::render::vk::Shader::create(vk_context, shader_dir / "gamma.spv");

    if (!gamma_shader_result.has_value()) {
        fatal_error(&window, gamma_shader_result.error().message());
        return EXIT_FAILURE;
    }

    const auto gamma_shader = std::move(gamma_shader_result).value();

    const std::array gamma_shader_stages = {
        cielim::render::vk::ShaderStage{
            .stage_flag = VK_SHADER_STAGE_VERTEX_BIT,
            .shader_module = gamma_shader,
            .entry_point = "VertMain",
        },
        cielim::render::vk::ShaderStage{
            .stage_flag = VK_SHADER_STAGE_FRAGMENT_BIT,
            .shader_module = gamma_shader,
            .entry_point = "FragMain",
        },
    };

    const cielim::render::vk::PipelineConfig gamma_pipeline_config = {
        .color_format = cielim::render::vk::RenderTarget::OUTPUT_FORMAT,
        .depth_format = VK_FORMAT_UNDEFINED,
        .push_stages = VK_SHADER_STAGE_FRAGMENT_BIT,
        .push_size = sizeof(cielim::render::vk::PostProcessPushConstants),
        .push_descriptor_bindings = INPUT_IMAGE_BINDING,
    };

    auto gamma_pipeline_result
        = cielim::render::vk::Pipeline::create(vk_context, gamma_pipeline_config, gamma_shader_stages);

    if (!gamma_pipeline_result.has_value()) {
        fatal_error(&window, gamma_pipeline_result.error().message());
        return EXIT_FAILURE;
    }

    const auto gamma_pipeline = std::move(gamma_pipeline_result).value();

    const cielim::render::vk::RenderPipelines render_pipelines = {
        .scene_pipeline = scene_pipeline,
        .sensor_pipeline = sensor_pipeline,
        .gamma_pipeline = gamma_pipeline,
    };

    auto frame_counter_result = cielim::render::vk::FrameCounter::create(vk_context);

    if (!frame_counter_result.has_value()) {
        fatal_error(&window, frame_counter_result.error().message());
        return EXIT_FAILURE;
    }

    auto vk_frame_counter = std::move(frame_counter_result).value();

    auto mesh_registry_result
        = cielim::render::vk::MeshRegistry::create(vk_context, vk_allocator, frames_in_flight, {});

    if (!mesh_registry_result.has_value()) {
        fatal_error(&window, mesh_registry_result.error().message());
        return EXIT_FAILURE;
    }

    auto mesh_registry = std::move(mesh_registry_result).value();

    std::filesystem::path shape_path = base_path / "content" / "meshes" / "vesta.glb";

    auto shape_result = cielim::mesh::Loader::load_mesh(shape_path);

    if (!shape_result.has_value()) {
        fatal_error(&window, shape_result.error().message());
        return EXIT_FAILURE;
    }

    const cielim::mesh::MeshData shape = std::move(shape_result).value();

    auto upload_result = mesh_registry.upload(shape);

    if (!upload_result.has_value()) {
        fatal_error(&window, upload_result.error().message());
        return EXIT_FAILURE;
    }

    const cielim::mesh::MeshHandle mesh_handle = std::move(upload_result).value();

    std::vector<cielim::snapshot::Instance> instances;

    instances.push_back(
        cielim::snapshot::Instance{
            .mesh_handle = mesh_handle,
            .position = cielim::math::DVec3(0.0f, 0.0f, 0.0f),
            .orientation = cielim::math::Quat(1.0f, 0.0f, 0.0f, 0.0f),
            .scale = cielim::math::Vec3(1.0f, 1.0f, 1.0f),
        }
    );

    auto tables_result = cielim::render::vk::SceneTables::create(
        vk_context, vk_allocator, frames_in_flight, static_cast<uint32_t>(instances.size())
    );

    if (!tables_result.has_value()) {
        fatal_error(&window, tables_result.error().message());
        return EXIT_FAILURE;
    }

    const auto tables = std::move(tables_result).value();

    cielim::snapshot::Camera camera;

    float camera_yaw = 0.0f;
    float camera_pitch = 0.0f;

    constexpr auto START_POS = cielim::math::DVec3(0.0f, -250.0f, 0.0f);
    camera.set_position(START_POS);
    camera.set_orientation(camera_yaw, camera_pitch, 0.0f);

    constexpr float START_FOV = 60.0f;
    camera.set_fov_aspect(cielim::math::radians(START_FOV));

    camera.set_resolution(RENDER_WIDTH, RENDER_HEIGHT);

    constexpr float EXPOSURE = 1e-6;
    camera.optics_.exposure_time = EXPOSURE;

    auto view_result = cielim::render::vk::SceneView::create(
        vk_context, vk_allocator, frames_in_flight, static_cast<uint32_t>(instances.size())
    );

    if (!view_result.has_value()) {
        fatal_error(&window, view_result.error().message());
        return EXIT_FAILURE;
    }

    auto view = std::move(view_result).value();

    bool mouse_capture = true;

    // Capture the mouse in the window.
    SDL_SetWindowRelativeMouseMode(window.get_handle(), mouse_capture);

    uint64_t previous_time_ms = SDL_GetTicks();
    float delta_time = 0.0f;

    bool swapchain_dirty = vk_swapchain.is_empty();
    bool is_running = true;

    while (is_running) {
        // Horizontal mouse movement captured this loop.
        float mouse_x = 0.0f;
        // Vertical mouse movement captured this loop.
        float mouse_y = 0.0f;

        // Check for window events.
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_EVENT_QUIT: is_running = false; break;

                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: swapchain_dirty = true; break;

                case SDL_EVENT_KEY_DOWN:
                    if (event.key.scancode == SDL_SCANCODE_ESCAPE) {
                        mouse_capture = !mouse_capture;
                        SDL_SetWindowRelativeMouseMode(window.get_handle(), mouse_capture);
                    }
                    break;

                case SDL_EVENT_MOUSE_MOTION:
                    if (mouse_capture) {
                        mouse_x = event.motion.xrel;
                        mouse_y = event.motion.yrel;
                    }
                    break;

                default: break;
            }
        }

        const bool window_minimized = (SDL_GetWindowFlags(window.get_handle()) & SDL_WINDOW_MINIMIZED) != 0;

        // Check if the swapchain needs to be recreated.
        if (swapchain_dirty && !window_minimized) {
            if (const auto result = vk_swapchain.recreate(vk_context, window); result.has_value()) {
                swapchain_dirty = false;
            } else {
                fatal_error(&window, result.error().message());
                return EXIT_FAILURE;
            }
        }

        // Skip rendering if the swapchain can't currently be rendered to.
        if (window_minimized || vk_swapchain.is_empty()) {
            constexpr uint32_t STALL_DELAY = 8;
            SDL_Delay(STALL_DELAY); // Wait a bit to reduce CPU usage when not rendering.
            continue;
        }

        // Check for user keyboard input.

        cielim::math::Vec3 move_direction(0.0f, 0.0f, 0.0f);

        int keys;
        const bool* key_state = SDL_GetKeyboardState(&keys);

        if (key_state[SDL_SCANCODE_W]) {
            move_direction += camera.get_look_at();
        }
        if (key_state[SDL_SCANCODE_S]) {
            move_direction -= camera.get_look_at();
        }
        if (key_state[SDL_SCANCODE_D]) {
            move_direction += cielim::math::cross(camera.get_look_at(), camera.get_up());
        }
        if (key_state[SDL_SCANCODE_A]) {
            move_direction -= cielim::math::cross(camera.get_look_at(), camera.get_up());
        }
        if (key_state[SDL_SCANCODE_LSHIFT]) {
            move_direction += camera.get_up();
        }
        if (key_state[SDL_SCANCODE_LCTRL]) {
            move_direction -= camera.get_up();
        }

        // Update camera.

        uint64_t current_time_ms = SDL_GetTicks();
        constexpr float SECOND_IN_MS = 1000.0f;
        delta_time = static_cast<float>(current_time_ms - previous_time_ms) / SECOND_IN_MS;
        previous_time_ms = current_time_ms;

        constexpr float CAMERA_SPEED = 100.0f;

        move_direction *= delta_time * CAMERA_SPEED;

        camera.move(move_direction);

        constexpr float MOUSE_SENSITIVITY = 0.005f;
        constexpr float PITCH_LIMIT = cielim::math::radians(90.0f);

        camera_yaw += -mouse_x * MOUSE_SENSITIVITY;
        camera_pitch = std::clamp(camera_pitch + (-mouse_y * MOUSE_SENSITIVITY), -PITCH_LIMIT, PITCH_LIMIT);

        camera.set_orientation(camera_yaw, camera_pitch, 0.0f);

        // Update the scene view.

        // The slot in the frame-in-flight buffer to render to; 0-1 for double-buffering, 0-2 for triple-buffering.
        const uint32_t frame_index = vk_frame_counter.get_current_index(frames_in_flight);

        // Wait until the frame that last used this slot has finished on the GPU (no-op for the first frames).
        if (const auto result = vk_frame_counter.wait_for_slot(frames_in_flight); !result.has_value()) {
            fatal_error(&window, result.error().message());
            return EXIT_FAILURE;
        }

        if (const auto result = mesh_registry.update(frame_index); !result.has_value()) {
            fatal_error(&window, result.error().message());
            return EXIT_FAILURE;
        }

        const auto geometry_info_address_result = mesh_registry.get_geometry_info_address(frame_index);

        if (!geometry_info_address_result.has_value()) {
            fatal_error(&window, geometry_info_address_result.error().message());
            return EXIT_FAILURE;
        }

        constexpr std::array WAVELENGTHS = {450.0f, 550.0f, 650.0f};

        static_assert(
            WAVELENGTHS[1] == (WAVELENGTHS[0] + WAVELENGTHS[2]) / 2.0f,
            "the middle wavelength must be the arithmetic mean of the other two"
        );

        if (const auto result = tables.update(frame_index, instances, WAVELENGTHS); !result.has_value()) {
            fatal_error(&window, result.error().message());
            return EXIT_FAILURE;
        }

        const auto scene_info_address_result = tables.get_scene_info_address(frame_index);

        if (!scene_info_address_result.has_value()) {
            fatal_error(&window, scene_info_address_result.error().message());
            return EXIT_FAILURE;
        }

        constexpr double AU = 1.496e11;

        cielim::math::DVec3 sun_position(AU, 0.0f, 0.0f);

        if (const auto result = view.update(frame_index, instances, camera, sun_position); !result.has_value()) {
            fatal_error(&window, result.error().message());
            return EXIT_FAILURE;
        }

        // Render the frame.

        // Skip rendering if the sink isn't available.
        if (!present_sink.is_available()) {
            continue;
        }

        const auto acquire_result = present_sink.acquire_image(frame_index);

        if (!acquire_result.has_value()) {
            fatal_error(&window, acquire_result.error().message());
            return EXIT_FAILURE;
        }

        if (acquire_result.value() == cielim::render::vk::PresentStatus::SwapchainOutOfDate) {
            swapchain_dirty = true;
            continue; // Skip rendering if the swapchain is out of date.
        }
        if (acquire_result.value() == cielim::render::vk::PresentStatus::SwapchainSubOptimal) {
            swapchain_dirty = true;
        }

        // Get GPU command resources for the frame in the frame buffer we're rendering to.

        const auto command_pool_result = vk_frame_resources.get_command_pool(frame_index);

        if (!command_pool_result.has_value()) {
            fatal_error(&window, command_pool_result.error().message());
            return EXIT_FAILURE;
        }

        VkCommandPool command_pool = command_pool_result.value();

        const auto command_buffer_result = vk_frame_resources.get_command_buffer(frame_index);

        if (!command_buffer_result.has_value()) {
            fatal_error(&window, command_buffer_result.error().message());
            return EXIT_FAILURE;
        }

        VkCommandBuffer command_buffer = command_buffer_result.value();

        if (const auto result = cielim::render::vk::Recorder::begin_commands(vk_context, command_pool, command_buffer);
            !result.has_value()) {
            fatal_error(&window, result.error().message());
            return EXIT_FAILURE;
        }

        const auto view_info_address_result = view.get_view_info_address(frame_index);

        if (!view_info_address_result.has_value()) {
            fatal_error(&window, view_info_address_result.error().message());
            return EXIT_FAILURE;
        }

        const cielim::render::vk::SceneDataPushConstants scene_data_push_constants = {
            .geometry_info_address = geometry_info_address_result.value(),
            .scene_info_address = scene_info_address_result.value(),
            .view_info_address = view_info_address_result.value(),
        };

        const cielim::render::vk::PostProcessPushConstants post_process_push_constants = {
            .scene_info_address = scene_info_address_result.value(),
            .view_info_address = view_info_address_result.value(),
        };

        cielim::render::vk::Recorder::record_view(
            command_buffer,
            render_target,
            render_pipelines,
            scene_data_push_constants,
            post_process_push_constants,
            mesh_registry,
            instances
        );

        if (const auto result
            = cielim::render::vk::Recorder::record_present(command_buffer, render_target, present_sink);
            !result.has_value()) {
            fatal_error(&window, result.error().message());
            return EXIT_FAILURE;
        }

        if (const auto result = cielim::render::vk::Recorder::submit_commands(
                vk_context, frame_index, present_sink, command_buffer, vk_frame_counter
            );
            !result.has_value()) {
            fatal_error(&window, result.error().message());
            return EXIT_FAILURE;
        }

        const auto present_result = present_sink.present_to_swapchain(vk_context);

        if (!present_result.has_value()) {
            fatal_error(&window, present_result.error().message());
            return EXIT_FAILURE;
        }

        if (present_result.value() != cielim::render::vk::PresentStatus::Success) {
            swapchain_dirty = true;
        }
    }

    vkDeviceWaitIdle(vk_context.get_device()); // Wait for device to finish whatever it's doing before quitting.

    return EXIT_SUCCESS;
}
