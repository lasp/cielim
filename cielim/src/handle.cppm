// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The owning handle wrapper.

module;

#include <cassert>
#include <utility>

export module cielim.handle;

// Export to project-level namespace because this is generic enough.
export namespace cielim {

/// Wraps a raw pointer handle to add default move behavior and restrict copying.
///
/// This should only be used when one needs to claim ownership over the handle and manage its lifetime. The owning class
/// is responsible for destroying the handle.
///
/// @tparam T The raw handle type.
/// @tparam Null The value of an empty handle.
template <typename T, T Null = nullptr>
class UniqueHandle {
public:
    /// Creates an empty handle.
    UniqueHandle() = default;

    /// Takes ownership of `handle`.
    explicit UniqueHandle(T handle) : handle_ptr_(handle) {
    }

    // Delete copy constructors as two different objects shouldn't have ownership over a raw pointer.
    UniqueHandle(const UniqueHandle&) = delete;
    auto operator=(const UniqueHandle&) -> UniqueHandle& = delete;

    // Null the pointer on move to avoid a double free. Move assignment is deleted so a live handle can't be
    // overwritten.

    UniqueHandle(UniqueHandle&& other) noexcept : handle_ptr_(std::exchange(other.handle_ptr_, Null)) {
    }

    auto operator=(UniqueHandle&&) -> UniqueHandle& = delete;

    ~UniqueHandle() = default; // Destruction should be handled by the owning class.

    /// Returns whether the handle is live.
    [[nodiscard]] explicit operator bool() const {
        return handle_ptr_ != Null;
    }

    /// Returns the raw handle without giving up ownership.
    [[nodiscard]] auto get() const -> T {
        return handle_ptr_;
    }

    /// Returns a pointer to the handle so it can be written by a creation function.
    ///
    /// The handle must be null so it doesn't override a live handle and leak it.
    [[nodiscard]] auto put() -> T* {
        assert(handle_ptr_ == Null && "UniqueHandle::put() called on a live handle");
        return &handle_ptr_;
    }

    /// Sets the handle to null without destroying it.
    ///
    /// The owning class must destroy the handle first, otherwise it leaks.
    auto reset() -> void {
        handle_ptr_ = Null;
    }

private:
    /// The raw handle or `Null` if empty.
    T handle_ptr_ = Null;
};

} // namespace cielim
