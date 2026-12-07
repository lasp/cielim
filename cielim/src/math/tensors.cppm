// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: Defines basic tensor types and operations.

module;

// Vulkan clip space uses a depth range of [0, 1], GLM assumes OpenGL's [-1, 1] by default.
#define GLM_FORCE_DEPTH_ZERO_TO_ONE

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

export module cielim.math:tensors;

// Re-export operators to make them visible via ADL.
export namespace glm {

using glm::operator+;
using glm::operator-;
using glm::operator*;
using glm::operator/;
using glm::operator==;
using glm::operator!=;

} // namespace glm

export namespace cielim::math {

/// A float 2-component vector.
using Vec2 = glm::vec2;
/// A float 3-component vector.
using Vec3 = glm::vec3;
/// A float 4-component vector.
using Vec4 = glm::vec4;

/// A double 2-component vector.
using DVec2 = glm::dvec2;
/// A double 3-component vector.
using DVec3 = glm::dvec3;
/// A double 4-component vector.
using DVec4 = glm::dvec4;

/// An integer 2-component vector.
using IVec2 = glm::ivec2;
/// An integer 3-component vector.
using IVec3 = glm::ivec3;
/// An integer 4-component vector.
using IVec4 = glm::ivec4;

/// An unsigned integer 2-component vector.
using UVec2 = glm::uvec2;
/// An unsigned integer 3-component vector.
using UVec3 = glm::uvec3;
/// An unsigned integer 4-component vector.
using UVec4 = glm::uvec4;

/// A float 3x3 matrix.
using Mat3 = glm::mat3;
/// A float 4x4 matrix.
using Mat4 = glm::mat4;
/// A float 3x4 (3 rows, 4 columns) matrix.
using Mat3x4 = glm::mat4x3;

/// A float quaternion.
using Quat = glm::quat;

// Trigonometric functions.
using glm::acos;
using glm::asin;
using glm::atan;
using glm::cos;
using glm::sin;
using glm::tan;

// Hyperbolic functions.
using glm::acosh;
using glm::asinh;
using glm::atanh;
using glm::cosh;
using glm::sinh;
using glm::tanh;

// Vector functions.
using glm::cross;
using glm::distance;
using glm::dot;
using glm::faceforward;
using glm::length;
using glm::normalize;
using glm::reflect;
using glm::refract;

// Common functions.
using glm::abs;
using glm::ceil;
using glm::clamp;
using glm::exp;
using glm::exp2;
using glm::floor;
using glm::fract;
using glm::max;
using glm::min;
using glm::mix;
using glm::mod;
using glm::pow;
using glm::round;
using glm::sign;
using glm::smoothstep;
using glm::step;

// Angle functions.
using glm::degrees;
using glm::radians;

// Matrix transform functions (glm/gtc/matrix_transform.hpp).
using glm::frustum;
using glm::infinitePerspective;
using glm::lookAt;
using glm::ortho;
using glm::perspective;
using glm::perspectiveFov;
using glm::rotate;
using glm::scale;
using glm::translate;

// Quaternion functions (glm/gtc/quaternion.hpp).
using glm::angleAxis;
using glm::conjugate;
using glm::eulerAngles;
using glm::inverse;
using glm::mat3_cast;
using glm::mat4_cast;
using glm::quat_cast;
using glm::slerp;

// GPU interop (glm/gtc/type_ptr.hpp).
using glm::value_ptr;

} // namespace cielim::math

// Check that GLM types are tightly packed to match Slang types.
static_assert(sizeof(cielim::math::Vec3) == sizeof(float) * 3);
static_assert(alignof(cielim::math::Vec3) == alignof(float));
static_assert(sizeof(cielim::math::Mat4) == sizeof(float) * 4 * 4);
static_assert(alignof(cielim::math::Mat4) == alignof(float));
static_assert(sizeof(cielim::math::Mat3x4) == sizeof(float) * 3 * 4);
static_assert(alignof(cielim::math::Mat3x4) == alignof(float));
