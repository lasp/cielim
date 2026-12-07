// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: Creates a fullscreen triangle used for post-processing.

module fullscreen_triangle;

/// Returns the clip-space position of a vertex of a fullscreen triangle.
///
/// The vertices are (-1, -1), (-1, 3), and (3, -1).
///
/// @param vid The index of the vertex [0, 2].
/// @return The clip-space position of the vertex.
public float4 fullscreen_triangle_position(uint vid) {
    const float2 uv = float2(vid & 2, (vid << 1) & 2);
    return float4(uv * 2.0 - 1.0, 0.0, 1.0);
}
