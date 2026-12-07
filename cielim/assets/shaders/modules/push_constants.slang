// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: Definitions of the push constants structs. Each struct must match its C++ counterpart byte for byte.

module push_constants;

// Re-export the elements so that shaders importing the push constants can use the types they point to.
__exported import elements;

/// Device addresses of the buffers needed for scene rendering.
public struct SceneDataPushConstants {
    /// Address to the buffer containing all unique mesh geometry info.
    public GeometryInfo* geometry_info_address;
    /// Address to the buffer containing global scene data.
    public SceneInfo* scene_info_address;
    /// Address to the buffer containing all individual view info.
    public ViewInfo* view_info_address;
};

/// Device addresses of the buffers needed for post-processing.
public struct PostProcessPushConstants {
    /// Address to the buffer containing global scene data.
    public SceneInfo* scene_info_address;
    /// Address to the buffer containing all individual view info.
    public ViewInfo* view_info_address;
};
