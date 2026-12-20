#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

namespace teserra {

// Fixed-width aliases used throughout the engine (ADR-0021). Use usize for sizes and container
// indices, fixed-width types for data formats and GPU-visible structs.

/// An unsigned 8-bit integer.
using u8 = std::uint8_t;
/// An unsigned 16-bit integer.
using u16 = std::uint16_t;
/// An unsigned 32-bit integer.
using u32 = std::uint32_t;
/// An unsigned 64-bit integer.
using u64 = std::uint64_t;

/// A signed 8-bit integer.
using i8 = std::int8_t;
/// A signed 16-bit integer.
using i16 = std::int16_t;
/// A signed 32-bit integer.
using i32 = std::int32_t;
/// A signed 64-bit integer.
using i64 = std::int64_t;

/// An IEEE-754 binary32 floating-point number.
using f32 = float;
/// An IEEE-754 binary64 floating-point number.
using f64 = double;

/// A size or a container index (`std::size_t`).
using usize = std::size_t;

static_assert(sizeof(f32) == 4 && std::numeric_limits<f32>::is_iec559, "f32 must be IEEE-754 binary32");
static_assert(sizeof(f64) == 8 && std::numeric_limits<f64>::is_iec559, "f64 must be IEEE-754 binary64");

} // namespace teserra
