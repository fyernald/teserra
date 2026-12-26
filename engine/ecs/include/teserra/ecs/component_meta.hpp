#pragma once

// Component metadata (docs/architecture/ecs.md#component-types-and-metadata): name, size, alignment and
// type-erased lifecycle functions of a component type, plus optional field descriptors. The editor inspector
// reads the fields today; scene files (ADR-0034) and scripting bindings will (ADR-0014).
//
//   struct Health { i32 current = 10; f32 regeneration = 0.5F; Faction faction = Faction::Player; };
//   TESERRA_COMPONENT(Health, "Health");
//   TESERRA_ENUM(Faction, Player, Enemy, Neutral);       // the names an enum field shows and saves
//   TESERRA_FIELDS(Health, current, regeneration, faction);   // one entry per field, in this order

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace teserra::ecs {

// GCC's -Wshadow reports the scoped enumerator FieldType::Entity as shadowing ecs::Entity when
// <teserra/ecs/entity.hpp> is included first. Scoped enumerators cannot shadow anything, so the warning is
// turned off around the enum and include order does not matter.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
#endif
/// The type of a described field.
enum class FieldType : u8 {
    Bool,
    I32,
    U32,
    F32,
    Vec2,
    Vec3,
    Vec4,
    Quat,
    Color,
    Entity,
    I16,
    U8,
    /// A std::string.
    String,
    /// A teserra::Rect.
    Rect,
    /// An enumeration, with the names of its values (FieldDescriptor::enumValues).
    Enum,
    /// An f64: a number that holds every 32-bit whole number exactly, as a number field of a tool does.
    F64,
};
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

/// A named value of an enumeration field.
struct EnumValue {
    /// The name of the value, as written in the enumeration.
    std::string_view name{};
    /// The value, as a number.
    i64 value = 0;
};

/// The values of the enumeration `E`, for fields of type `E`: specialize it with TESERRA_ENUM(E, A, B, C).
template <typename E>
struct EnumValues {};

/// One field of a component: its name, its byte offset in the component and its type.
struct FieldDescriptor {
    /// The name of the field.
    std::string_view name{};
    /// The byte offset of the field in the component.
    u32 offset = 0;
    /// The type of the field.
    FieldType type = FieldType::F32;
    /// FieldType::Enum: the named values of the enumeration, the size in bytes of the enum (1, 2, 4 or 8),
    /// which tells how much to read at `offset`, and whether its underlying type is signed.
    std::span<const EnumValue> enumValues{};
    /// For an enumeration: its size in bytes (1, 2, 4 or 8), which tells how much to read at `offset`.
    u8 enumSize = 0;
    /// For an enumeration: whether its underlying type is signed.
    bool enumSigned = false;
};

/// The fields of a component type. Specialize it with a `static constexpr std::array<FieldDescriptor, N>
/// kFields` to describe a type's fields; types without one have none.
template <typename T>
struct ComponentFields {};

/// What the world knows about a component type.
struct ComponentMeta {
    /// The key that names the type: the hash of its name.
    TypeKey key{};
    /// The name of the type.
    std::string_view name{};
    /// The size of the type in bytes.
    u32 size = 0;
    /// The alignment of the type in bytes.
    u32 alignment = 0;
    /// An empty type: entities have it or not, and it stores no data.
    bool tag = false;
    /// Move-constructs the object at `to` from the one at `from`.
    void (*moveConstruct)(void* to, void* from) = nullptr;
    /// Destroys the object at `object`.
    void (*destroy)(void* object) = nullptr;
    /// The fields the type describes, in the order they are declared; empty for a type without a description.
    std::span<const FieldDescriptor> fields{};
};

namespace detail {

template <typename T>
concept DescribedComponent = requires { ComponentFields<T>::kFields; };

template <typename E>
concept NamedEnum = std::is_enum_v<E> && requires { EnumValues<E>::kValues; };

template <typename T>
inline constexpr bool kNoFieldType = false;

// The descriptor of a member of type `T` named `name` at byte `offset`: what TESERRA_FIELDS() lists.
template <typename T>
[[nodiscard]] consteval FieldDescriptor describeField(std::string_view name, usize offset) {
    FieldDescriptor field{.name = name, .offset = static_cast<u32>(offset)};
    if constexpr (std::is_same_v<T, bool>) {
        field.type = FieldType::Bool;
    } else if constexpr (std::is_same_v<T, i32>) {
        field.type = FieldType::I32;
    } else if constexpr (std::is_same_v<T, u32>) {
        field.type = FieldType::U32;
    } else if constexpr (std::is_same_v<T, i16>) {
        field.type = FieldType::I16;
    } else if constexpr (std::is_same_v<T, u8>) {
        field.type = FieldType::U8;
    } else if constexpr (std::is_same_v<T, f32>) {
        field.type = FieldType::F32;
    } else if constexpr (std::is_same_v<T, f64>) {
        field.type = FieldType::F64;
    } else if constexpr (std::is_same_v<T, Vec2>) {
        field.type = FieldType::Vec2;
    } else if constexpr (std::is_same_v<T, Vec3>) {
        field.type = FieldType::Vec3;
    } else if constexpr (std::is_same_v<T, Vec4>) {
        field.type = FieldType::Vec4;
    } else if constexpr (std::is_same_v<T, Quat>) {
        field.type = FieldType::Quat;
    } else if constexpr (std::is_same_v<T, Color>) {
        field.type = FieldType::Color;
    } else if constexpr (std::is_same_v<T, Rect>) {
        field.type = FieldType::Rect;
    } else if constexpr (std::is_same_v<T, Entity>) {
        field.type = FieldType::Entity;
    } else if constexpr (std::is_same_v<T, std::string>) {
        field.type = FieldType::String;
    } else if constexpr (std::is_enum_v<T>) {
        static_assert(NamedEnum<T>, "an enum field needs TESERRA_ENUM(Type, Value, ...) for its enum");
        field.type = FieldType::Enum;
        field.enumValues = EnumValues<T>::kValues;
        field.enumSize = static_cast<u8>(sizeof(T));
        field.enumSigned = std::is_signed_v<std::underlying_type_t<T>>;
    } else {
        static_assert(
            kNoFieldType<T>,
            "TESERRA_FIELDS has no field type for this member: describe it by hand, or leave it out");
    }
    return field;
}

template <typename T>
[[nodiscard]] constexpr std::span<const FieldDescriptor> componentFields() noexcept {
    if constexpr (DescribedComponent<T>) {
        return ComponentFields<T>::kFields;
    } else {
        return {};
    }
}

template <typename T>
inline constexpr ComponentMeta kComponentMeta{
    .key = typeKey<T>(),
    .name = componentName<T>(),
    .size = std::is_empty_v<T> ? 0U : static_cast<u32>(sizeof(T)),
    .alignment = static_cast<u32>(alignof(T)),
    .tag = std::is_empty_v<T>,
    .moveConstruct = [](void* to, void* from) { ::new (to) T(std::move(*static_cast<T*>(from))); },
    .destroy = [](void* object) { std::destroy_at(static_cast<T*>(object)); },
    .fields = componentFields<T>(),
};

} // namespace detail

/// A type the world can store as a component: no references, no arrays, no cv qualifiers, and movable (pools
/// move components when they remove one).
template <typename T>
concept Component =
    std::is_object_v<T> && !std::is_array_v<T> && std::is_same_v<T, std::remove_cv_t<T>> &&
    std::is_move_constructible_v<T> && std::is_move_assignable_v<T> && std::is_destructible_v<T>;

/// The metadata of component type `T`, one instance per type.
template <Component T>
[[nodiscard]] constexpr const ComponentMeta& componentMeta() noexcept {
    return detail::kComponentMeta<T>;
}

/// Whether component type `T` has a name registered with TESERRA_COMPONENT(): the name a scene file or a
/// script uses. Types without one are named as the compiler spells them, which may differ between compilers.
template <typename T>
[[nodiscard]] constexpr bool hasRegisteredName() noexcept {
    return detail::NamedComponent<T>;
}

} // namespace teserra::ecs

// The same macro for any number of arguments up to 32, for the macros below. The extra EXPAND makes MSVC's
// preprocessor treat __VA_ARGS__ as several arguments.
/// Expands its arguments once more, so that MSVC's preprocessor reads __VA_ARGS__ as several arguments.
#define TESERRA_DETAIL_EXPAND(...) __VA_ARGS__
/// Calls `M(T, x)` for the one argument `x`, separated by commas: the case of 1 of TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_1(M, T, x) M(T, x)
/// Calls `M(T, x)` for each of the 2 arguments `x`, separated by commas: the case of 2 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_2(M, T, x, ...)                                                              \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_1(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 3 arguments `x`, separated by commas: the case of 3 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_3(M, T, x, ...)                                                              \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_2(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 4 arguments `x`, separated by commas: the case of 4 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_4(M, T, x, ...)                                                              \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_3(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 5 arguments `x`, separated by commas: the case of 5 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_5(M, T, x, ...)                                                              \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_4(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 6 arguments `x`, separated by commas: the case of 6 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_6(M, T, x, ...)                                                              \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_5(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 7 arguments `x`, separated by commas: the case of 7 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_7(M, T, x, ...)                                                              \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_6(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 8 arguments `x`, separated by commas: the case of 8 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_8(M, T, x, ...)                                                              \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_7(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 9 arguments `x`, separated by commas: the case of 9 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_9(M, T, x, ...)                                                              \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_8(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 10 arguments `x`, separated by commas: the case of 10 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_10(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_9(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 11 arguments `x`, separated by commas: the case of 11 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_11(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_10(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 12 arguments `x`, separated by commas: the case of 12 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_12(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_11(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 13 arguments `x`, separated by commas: the case of 13 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_13(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_12(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 14 arguments `x`, separated by commas: the case of 14 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_14(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_13(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 15 arguments `x`, separated by commas: the case of 15 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_15(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_14(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 16 arguments `x`, separated by commas: the case of 16 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_16(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_15(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 17 arguments `x`, separated by commas: the case of 17 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_17(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_16(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 18 arguments `x`, separated by commas: the case of 18 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_18(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_17(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 19 arguments `x`, separated by commas: the case of 19 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_19(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_18(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 20 arguments `x`, separated by commas: the case of 20 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_20(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_19(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 21 arguments `x`, separated by commas: the case of 21 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_21(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_20(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 22 arguments `x`, separated by commas: the case of 22 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_22(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_21(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 23 arguments `x`, separated by commas: the case of 23 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_23(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_22(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 24 arguments `x`, separated by commas: the case of 24 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_24(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_23(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 25 arguments `x`, separated by commas: the case of 25 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_25(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_24(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 26 arguments `x`, separated by commas: the case of 26 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_26(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_25(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 27 arguments `x`, separated by commas: the case of 27 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_27(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_26(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 28 arguments `x`, separated by commas: the case of 28 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_28(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_27(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 29 arguments `x`, separated by commas: the case of 29 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_29(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_28(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 30 arguments `x`, separated by commas: the case of 30 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_30(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_29(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 31 arguments `x`, separated by commas: the case of 31 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_31(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_30(M, T, __VA_ARGS__))
/// Calls `M(T, x)` for each of the 32 arguments `x`, separated by commas: the case of 32 of
/// TESERRA_DETAIL_FOR_EACH.
#define TESERRA_DETAIL_FOR_EACH_32(M, T, x, ...)                                                             \
    M(T, x), TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_FOR_EACH_31(M, T, __VA_ARGS__))
/// Gives the argument that follows the 32 it skips: with the names of the FOR_EACH macros listed after the
/// arguments, the one for their number.
#define TESERRA_DETAIL_PICK(_1, _2, _3, _4, _5, _6, _7, _8, _9, _10, _11, _12, _13, _14, _15, _16, _17, _18, \
                            _19, _20, _21, _22, _23, _24, _25, _26, _27, _28, _29, _30, _31, _32, NAME, ...) \
    NAME
/// Calls `M(T, x)` for each argument `x` of up to 32, separated by commas.
#define TESERRA_DETAIL_FOR_EACH(M, T, ...)                                                                   \
    TESERRA_DETAIL_EXPAND(TESERRA_DETAIL_PICK(                                                               \
        __VA_ARGS__, TESERRA_DETAIL_FOR_EACH_32, TESERRA_DETAIL_FOR_EACH_31, TESERRA_DETAIL_FOR_EACH_30,     \
        TESERRA_DETAIL_FOR_EACH_29, TESERRA_DETAIL_FOR_EACH_28, TESERRA_DETAIL_FOR_EACH_27,                  \
        TESERRA_DETAIL_FOR_EACH_26, TESERRA_DETAIL_FOR_EACH_25, TESERRA_DETAIL_FOR_EACH_24,                  \
        TESERRA_DETAIL_FOR_EACH_23, TESERRA_DETAIL_FOR_EACH_22, TESERRA_DETAIL_FOR_EACH_21,                  \
        TESERRA_DETAIL_FOR_EACH_20, TESERRA_DETAIL_FOR_EACH_19, TESERRA_DETAIL_FOR_EACH_18,                  \
        TESERRA_DETAIL_FOR_EACH_17, TESERRA_DETAIL_FOR_EACH_16, TESERRA_DETAIL_FOR_EACH_15,                  \
        TESERRA_DETAIL_FOR_EACH_14, TESERRA_DETAIL_FOR_EACH_13, TESERRA_DETAIL_FOR_EACH_12,                  \
        TESERRA_DETAIL_FOR_EACH_11, TESERRA_DETAIL_FOR_EACH_10, TESERRA_DETAIL_FOR_EACH_9,                   \
        TESERRA_DETAIL_FOR_EACH_8, TESERRA_DETAIL_FOR_EACH_7, TESERRA_DETAIL_FOR_EACH_6,                     \
        TESERRA_DETAIL_FOR_EACH_5, TESERRA_DETAIL_FOR_EACH_4, TESERRA_DETAIL_FOR_EACH_3,                     \
        TESERRA_DETAIL_FOR_EACH_2, TESERRA_DETAIL_FOR_EACH_1)(M, T, __VA_ARGS__))

/// The FieldDescriptor of `member` of `Type`: its name, its offset and its type.
#define TESERRA_DETAIL_FIELD(Type, member)                                                                   \
    ::teserra::ecs::detail::describeField<decltype(Type::member)>(#member, offsetof(Type, member))
/// The EnumValue of the enumerator `value` of `Type`: its name and its number.
#define TESERRA_DETAIL_ENUM_VALUE(Type, value)                                                               \
    ::teserra::ecs::EnumValue {                                                                              \
        #value, static_cast<::teserra::i64>(Type::value)                                                     \
    }

/// Describes the fields of component type `Type` from its member names, in the order given, one entry each
/// (at global scope, up to 32 fields; the type must be standard-layout, since it uses offsetof). The member
/// types decide the FieldType: bool, i32, u32, i16, u8, f32, Vec2, Vec3, Vec4, Quat, Color, Rect, Entity,
/// std::string, and enums with TESERRA_ENUM. A member of another type fails to compile: describe the fields
/// by hand with a ComponentFields<Type> specialization, or leave that member out of the macro.
///
///     TESERRA_FIELDS(Health, current, regeneration)
#define TESERRA_FIELDS(Type, ...)                                                                            \
    template <>                                                                                              \
    struct teserra::ecs::ComponentFields<Type> {                                                             \
        static constexpr std::array kFields{                                                                 \
            TESERRA_DETAIL_FOR_EACH(TESERRA_DETAIL_FIELD, Type, __VA_ARGS__)};                               \
    }

/// Names the values of enumeration `Type` for the fields that have it (at global scope, up to 32 values): a
/// scene file and the inspector write the names, not the numbers, so reordering the enum does not change a
/// saved file.
///
///     TESERRA_ENUM(Faction, Player, Enemy, Neutral)
#define TESERRA_ENUM(Type, ...)                                                                              \
    template <>                                                                                              \
    struct teserra::ecs::EnumValues<Type> {                                                                  \
        static constexpr std::array kValues{                                                                 \
            TESERRA_DETAIL_FOR_EACH(TESERRA_DETAIL_ENUM_VALUE, Type, __VA_ARGS__)};                          \
    }
