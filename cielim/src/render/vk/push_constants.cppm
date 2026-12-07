// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: Contains push constant structs. These contain device addresses to buffers to be used during render passes
// and should be populated every frame.

module;

#include <volk/volk.h>

export module cielim.render.vk:push_constants;

export namespace cielim::render::vk {

/// Device addresses of the buffers needed for scene rendering.
struct SceneDataPushConstants {
    /// Address to the buffer containing all unique mesh geometry info.
    VkDeviceAddress geometry_info_address{};
    /// Address to the buffer containing global scene data.
    VkDeviceAddress scene_info_address{};
    /// Address to the buffer containing all individual view info.
    VkDeviceAddress view_info_address{};
};

/// Device addresses of the buffers needed for post-processing.
struct PostProcessPushConstants {
    /// Address to the buffer containing global scene data.
    VkDeviceAddress scene_info_address{};
    /// Address to the buffer containing all individual view info.
    VkDeviceAddress view_info_address{};
};

} // namespace cielim::render::vk
