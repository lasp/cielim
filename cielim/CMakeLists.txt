cmake_minimum_required(VERSION 3.28)

project(cielim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Export compile_commands.json for clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Find dependencies

find_package(fastgltf CONFIG REQUIRED) # From vcpkg
find_package(glm CONFIG REQUIRED) # From vcpkg
find_package(SDL3 CONFIG REQUIRED) # From vcpkg
find_package(spdlog CONFIG REQUIRED) # From vcpkg
find_package(Vulkan REQUIRED COMPONENTS volk) # From VulkanSDK

# Vendored dependencies

set(THIRD_PARTY_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/third_party")

add_library(tinybvh INTERFACE)
add_library(tinybvh::tinybvh ALIAS tinybvh)
target_include_directories(tinybvh SYSTEM INTERFACE "${THIRD_PARTY_SOURCE}/tinybvh")

# Enable AVX2 and FMA extensions for tinybvh and linked targets
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
    if(MSVC)
        target_compile_options(tinybvh INTERFACE /arch:AVX2)
    else()
        target_compile_options(tinybvh INTERFACE -mavx2 -mfma)
    endif()
endif()

add_executable(cielim)

# Cielim c++ source code path
set(CIELIM_CPP_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src")

# Add C++ source files
target_sources(cielim
    PRIVATE
        ${CIELIM_CPP_SOURCE}/main.cpp
        ${CIELIM_CPP_SOURCE}/gpu/vk/vma.cpp
        ${CIELIM_CPP_SOURCE}/mesh/tinybvh.cpp
)

# Add C++20 module files
target_sources(cielim
    PRIVATE
        FILE_SET CXX_MODULES
        BASE_DIRS "${CIELIM_CPP_SOURCE}"
        FILES
            ${CIELIM_CPP_SOURCE}/error.cppm
            ${CIELIM_CPP_SOURCE}/handle.cppm
            ${CIELIM_CPP_SOURCE}/helpers.cppm
            ${CIELIM_CPP_SOURCE}/math.cppm
            ${CIELIM_CPP_SOURCE}/mesh.cppm
            ${CIELIM_CPP_SOURCE}/platform.cppm
            ${CIELIM_CPP_SOURCE}/result.cppm
            ${CIELIM_CPP_SOURCE}/snapshot.cppm
            ${CIELIM_CPP_SOURCE}/utils.cppm
            ${CIELIM_CPP_SOURCE}/math/projection.cppm
            ${CIELIM_CPP_SOURCE}/math/tensors.cppm
            ${CIELIM_CPP_SOURCE}/mesh/bvh.cppm
            ${CIELIM_CPP_SOURCE}/mesh/elements.cppm
            ${CIELIM_CPP_SOURCE}/mesh/loader.cppm
            ${CIELIM_CPP_SOURCE}/snapshot/camera.cppm
            ${CIELIM_CPP_SOURCE}/snapshot/instance.cppm
            ${CIELIM_CPP_SOURCE}/utils/file.cppm
            ${CIELIM_CPP_SOURCE}/utils/log.cppm
            ${CIELIM_CPP_SOURCE}/gpu/vk.cppm
            ${CIELIM_CPP_SOURCE}/gpu/vk/allocator.cppm
            ${CIELIM_CPP_SOURCE}/gpu/vk/buffer.cppm
            ${CIELIM_CPP_SOURCE}/gpu/vk/buffer_ring.cppm
            ${CIELIM_CPP_SOURCE}/gpu/vk/context.cppm
            ${CIELIM_CPP_SOURCE}/gpu/vk/device_buffer.cppm
            ${CIELIM_CPP_SOURCE}/gpu/vk/image.cppm
            ${CIELIM_CPP_SOURCE}/gpu/vk/readback_buffer.cppm
            ${CIELIM_CPP_SOURCE}/gpu/vk/synced_buffer.cppm
            ${CIELIM_CPP_SOURCE}/gpu/vk/synced_ring.cppm
            ${CIELIM_CPP_SOURCE}/render/vk.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/command_resources.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/elements.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/frame_counter.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/mesh_registry.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/pipeline.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/present_sink.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/push_constants.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/readback_sink.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/recorder.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/render_stream.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/render_target.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/scene_tables.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/scene_view.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/shader.cppm
            ${CIELIM_CPP_SOURCE}/render/vk/swapchain.cppm
)

# Link dependencies

target_link_libraries(cielim PRIVATE fastgltf::fastgltf)
target_link_libraries(cielim PRIVATE glm::glm)
target_link_libraries(cielim PRIVATE SDL3::SDL3)
target_link_libraries(cielim PRIVATE spdlog::spdlog)
target_link_libraries(cielim PRIVATE tinybvh::tinybvh)
target_link_libraries(cielim PRIVATE Vulkan::volk)
