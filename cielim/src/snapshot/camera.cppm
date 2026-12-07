// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The snapshot camera.

module;

#include <cmath>
#include <utility>

export module cielim.snapshot:camera;

import cielim.math;

constexpr float DEFAULT_FOV = cielim::math::radians(90.0f);
constexpr float DEFAULT_NEAR_CLIP = 0.1f;

export namespace cielim::snapshot {

/// Navigates the scene and provides view and projection matrices.
///
/// Camera (view) space is right-handed and Z-up.
class Camera {
public:
    /// Sets the absolute position in the global inertial frame in meters.
    auto set_position(const math::DVec3& new_position) -> void {
        this->position_ = new_position;
    }

    /// Offsets the position in the global inertial frame by `delta_position` in meters.
    auto move(const math::DVec3& delta_position) -> void {
        this->position_ += delta_position;
    }

    /// Sets the absolute orientation relative to the global inertial frame.
    ///
    /// The quaternion is normalized before use, so `new_orientation` need not be a unit quaternion.
    auto set_orientation(const math::Quat& new_orientation) -> void {
        // Normalize the input as orientation should have unit magnitude.
        this->orientation_ = math::normalize(new_orientation);

        // Apply the new absolute orientation to the default look-at and up vectors.
        this->looking_at_ = math::normalize(this->orientation_ * math::Vec3(0.0f, 1.0f, 0.0f));
        this->up_vec_ = math::normalize(this->orientation_ * math::Vec3(0.0f, 0.0f, 1.0f));
    }

    /// Sets the absolute orientation relative to the global inertial frame from Euler angles.
    ///
    /// The rotations are composed as `yaw * pitch * roll`.
    ///
    /// @param new_yaw Rotation about +Z in radians.
    /// @param new_pitch Rotation about +X in radians.
    /// @param new_roll Rotation about +Y in radians.
    auto set_orientation(const float new_yaw, const float new_pitch, const float new_roll) -> void {
        // Convert the Euler angles to quaternions and combine them.
        const math::Quat new_yaw_q = math::angleAxis(new_yaw, math::Vec3(0, 0, 1));
        const math::Quat new_pitch_q = math::angleAxis(new_pitch, math::Vec3(1, 0, 0));
        const math::Quat new_roll_q = math::angleAxis(new_roll, math::Vec3(0, 1, 0));
        const math::Quat new_orientation = new_yaw_q * new_pitch_q * new_roll_q;

        // Normalize as orientation should have a unit magnitude.
        this->orientation_ = math::normalize(new_orientation);

        // Apply the new absolute orientation to the default look-at and up vectors.
        this->looking_at_ = math::normalize(this->orientation_ * math::Vec3(0.0f, 1.0f, 0.0f));
        this->up_vec_ = math::normalize(this->orientation_ * math::Vec3(0.0f, 0.0f, 1.0f));
    }

    /// Rotates the camera relative to its own local frame.
    ///
    /// The quaternion is normalized before use, so `delta_orientation` need not be a unit quaternion.
    auto rotate(const math::Quat& delta_orientation) -> void {
        // The delta is multiplied on the right so that it is a relative rotation.
        this->orientation_ = math::normalize(this->orientation_ * math::normalize(delta_orientation));

        // Apply the new absolute orientation to the default look-at and up vectors.
        this->looking_at_ = math::normalize(this->orientation_ * math::Vec3(0.0f, 1.0f, 0.0f));
        this->up_vec_ = math::normalize(this->orientation_ * math::Vec3(0.0f, 0.0f, 1.0f));
    }

    /// Rotates the camera relative to its own local frame by Euler angles.
    ///
    /// The rotations are composed as `yaw * pitch * roll`.
    ///
    /// @param delta_yaw Rotation about +Z in radians.
    /// @param delta_pitch Rotation about +X in radians.
    /// @param delta_roll Rotation about +Y in radians.
    auto rotate(const float delta_yaw, const float delta_pitch, const float delta_roll) -> void {
        // Convert the Euler angles to quaternions and combine them.
        const math::Quat delta_yaw_q = math::angleAxis(delta_yaw, math::Vec3(0, 0, 1));
        const math::Quat delta_pitch_q = math::angleAxis(delta_pitch, math::Vec3(1, 0, 0));
        const math::Quat delta_roll_q = math::angleAxis(delta_roll, math::Vec3(0, 1, 0));
        const math::Quat delta_orientation = delta_yaw_q * delta_pitch_q * delta_roll_q;

        // The delta is multiplied on the right so that it is a relative rotation.
        this->orientation_ = math::normalize(this->orientation_ * math::normalize(delta_orientation));

        // Apply the new absolute orientation to the default look-at and up vectors.
        this->looking_at_ = math::normalize(this->orientation_ * math::Vec3(0.0f, 1.0f, 0.0f));
        this->up_vec_ = math::normalize(this->orientation_ * math::Vec3(0.0f, 0.0f, 1.0f));
    }

    /// Sets independent horizontal and vertical fields of view in radians.
    ///
    /// This turns off the aspect ratio, so the projection uses both angles as given.
    auto set_fov(const float fov_x, const float fov_y) -> void {
        this->fov_x_ = fov_x;
        this->fov_y_ = fov_y;
        this->use_aspect_ = false;
    }

    /// Sets the field of view from a vertical angle and an aspect ratio.
    ///
    /// The horizontal field of view is derived from the aspect ratio.
    ///
    /// @param fov Vertical field of view in radians.
    /// @param aspect Width-to-height aspect ratio.
    auto set_fov_aspect(const float fov, const float aspect) -> void {
        this->fov_y_ = fov;
        this->aspect_ = aspect;
        this->use_aspect_ = true;
    }

    /// Sets the distance from the camera to the near clipping plane in meters.
    auto set_near_plane(const float distance) -> void {
        this->near_plane_distance_ = distance;
    }

    /// Returns the view matrix that takes camera-relative world space to view space.
    ///
    /// There is no translation component as camera-relative world space is centered on the camera.
    [[nodiscard]] auto get_view_rotation_matrix() const -> math::Mat4 {
        const math::Quat inverse_orientation = math::conjugate(this->orientation_);
        const math::Mat4 rotation_matrix = math::mat4_cast(inverse_orientation);

        return rotation_matrix;
    }

    /// Returns `world_position` in camera-relative world space.
    ///
    /// The subtraction is done in double precision before narrowing to float to maintain precision even far from the
    /// global origin.
    [[nodiscard]] auto get_relative_position(const math::DVec3& world_position) const -> math::Vec3 {
        return {world_position - this->position_};
    }

    /// Returns the infinite reverse-Z perspective projection matrix for the camera's perspective.
    ///
    /// Uses aspect ratio and vertical fov if it was set with `set_fov_aspect` or both fov otherwise.
    [[nodiscard]] auto get_projection_matrix() const -> math::Mat4 {
        if (!this->use_aspect_) {
            return math::perspective_infinite_reverse_z(this->fov_x_, this->fov_y_, this->near_plane_distance_);
        }
        return math::perspective_infinite_reverse_z_aspect(this->aspect_, this->fov_y_, this->near_plane_distance_);
    }

    /// Returns the absolute position in the global inertial frame in meters.
    [[nodiscard]] auto get_position() const -> math::DVec3 {
        return this->position_;
    }

    /// Returns the normalized orientation in the global inertial frame.
    [[nodiscard]] auto get_orientation() const -> math::Quat {
        return this->orientation_;
    }

    /// Returns the normalized direction the camera is looking.
    [[nodiscard]] auto get_look_at() const -> math::Vec3 {
        return this->looking_at_;
    }

    /// Returns the normalized up direction.
    [[nodiscard]] auto get_up() const -> math::Vec3 {
        return this->up_vec_;
    }

    /// Returns the horizontal and vertical fov in radians.
    ///
    /// The horizontal fov is stale if `set_fov_aspect` was used to set the camera's fov.
    [[nodiscard]] auto get_fov() const -> std::pair<float, float> {
        return std::make_pair(this->fov_x_, this->fov_y_);
    }

private:
    /// Position in the global inertial frame in meters.
    math::DVec3 position_ = math::DVec3(0.0, 0.0, 0.0);
    /// Normalized orientation in the global inertial frame.
    math::Quat orientation_ = math::Quat(1.0f, 0.0f, 0.0f, 0.0f);
    /// Normalized direction the camera is looking.
    math::Vec3 looking_at_ = math::Vec3(0.0f, 1.0f, 0.0f);
    /// Normalized up direction.
    math::Vec3 up_vec_ = math::Vec3(0.0f, 0.0f, 1.0f);

    /// Horizontal field of view in radians, used only when `use_aspect_` is false.
    float fov_x_ = DEFAULT_FOV;
    /// Vertical field of view in radians.
    float fov_y_ = DEFAULT_FOV;
    /// Width-to-height aspect ratio, used only when `use_aspect_` is true.
    float aspect_ = 1.0f;
    /// Whether the projection derives the horizontal field of view from `aspect_`.
    bool use_aspect_ = true;
    /// Distance from the camera to the near clipping plane in meters.
    float near_plane_distance_ = DEFAULT_NEAR_CLIP;
};

} // namespace cielim::snapshot
