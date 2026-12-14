#include <teserra/scene/property_animation.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/ease_names.hpp>
#include <teserra/scene/time.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <optional>
#include <span>

namespace teserra::scene {

using assets::JsonValue;

u32 PropertyTrack::width() const noexcept {
    switch (type) {
        case ecs::FieldType::F32:
            return 1;
        case ecs::FieldType::Vec2:
            return 2;
        case ecs::FieldType::Vec3:
            return 3;
        case ecs::FieldType::Vec4:
        case ecs::FieldType::Color:
            return 4;
        default:
            return 0;
    }
}

std::array<f32, 4> PropertyClip::sample(const PropertyTrack& track, f32 time) noexcept {
    const std::vector<PropertyKey>& keys = track.keys;
    if (keys.empty()) {
        return {};
    }
    if (time <= keys.front().time) {
        return keys.front().value;
    }
    if (time >= keys.back().time) {
        return keys.back().value;
    }
    // The first key after `time`; the one before it starts the segment.
    const auto after = std::upper_bound(keys.begin(), keys.end(), time,
                                        [](f32 at, const PropertyKey& key) { return at < key.time; });
    const PropertyKey& to = *after;
    const PropertyKey& from = *(after - 1);
    const f32 span = to.time - from.time;
    const f32 t = span > 0.0F ? ease(from.ease, (time - from.time) / span) : 1.0F;
    std::array<f32, 4> value{};
    for (usize index = 0; index < value.size(); ++index) {
        value[index] = from.value[index] + ((to.value[index] - from.value[index]) * t);
    }
    return value;
}

u32 PropertyClip::apply(ecs::World& world, const SceneSchema& schema, ecs::Entity entity, f32 time,
                        f32 weight) const {
    const f32 at =
        m_loop && m_duration > 0.0F ? std::fmod(time, m_duration) : std::clamp(time, 0.0F, m_duration);
    u32 written = 0;
    const std::span<const SceneSchema::Entry> entries = schema.entries();
    for (const PropertyTrack& track : m_tracks) {
        if (track.entry >= entries.size()) {
            continue; // a clip made against another schema
        }
        void* component = entries[track.entry].get(world, entity);
        if (component == nullptr) {
            continue;
        }
        std::array<f32, 4> value = sample(track, at);
        auto* field = static_cast<std::byte*>(component) + track.offset;
        if (weight < 1.0F) {
            std::array<f32, 4> held{};
            std::memcpy(held.data(), field, track.width() * sizeof(f32));
            for (usize index = 0; index < track.width(); ++index) {
                value[index] = held[index] + ((value[index] - held[index]) * weight);
            }
        }
        std::memcpy(field, value.data(), track.width() * sizeof(f32));
        ++written;
    }
    return written;
}

namespace {

std::optional<Ease> easeFromName(std::string_view name) {
    for (const ecs::EnumValue& value : ecs::EnumValues<Ease>::kValues) {
        if (value.name == name) {
            return static_cast<Ease>(value.value);
        }
    }
    return std::nullopt;
}

Result<void> readKeys(const JsonValue& list, PropertyTrack& track, const std::string& where) {
    if (!list.isArray() || list.size() == 0) {
        return fail(ErrorCode::InvalidData, Module::Scene, "{}: \"keys\" is a list with at least one key",
                    where);
    }
    const u32 width = track.width();
    std::optional<Error> failure;
    usize position = 0;
    list.forEach([&](const JsonValue& key) {
        const std::string path = std::format("{}.keys[{}]", where, position++);
        if (failure) {
            return;
        }
        PropertyKey made;
        const std::optional<f64> time = key["t"].asNumber();
        if (!time || !std::isfinite(*time) || *time < 0.0 ||
            (!track.keys.empty() && static_cast<f32>(*time) <= track.keys.back().time)) {
            failure = fail(ErrorCode::InvalidData, Module::Scene,
                           "{}: \"t\" is a time that is after the key before", path)
                          .value();
            return;
        }
        made.time = static_cast<f32>(*time);
        const JsonValue v = key["v"];
        if (width == 1 ? !v.isNumber() : (!v.isArray() || v.size() != width)) {
            failure = fail(ErrorCode::InvalidData, Module::Scene, "{}: \"v\" has {} number{}", path, width,
                           width == 1 ? "" : "s")
                          .value();
            return;
        }
        if (width == 1) {
            const f64 number = v.asNumber().value_or(0.0);
            made.value[0] = std::isfinite(number) ? static_cast<f32>(number) : 0.0F;
        } else {
            usize index = 0;
            bool ok = true;
            v.forEach([&](const JsonValue& element) {
                const std::optional<f64> number = element.asNumber();
                ok = ok && number && std::isfinite(*number);
                made.value[index++] = number ? static_cast<f32>(*number) : 0.0F;
            });
            if (!ok) {
                failure = fail(ErrorCode::InvalidData, Module::Scene, "{}: \"v\" is numbers", path).value();
                return;
            }
        }
        if (key["ease"].exists()) {
            const std::optional<std::string_view> name = key["ease"].asString();
            const std::optional<Ease> curve = name ? easeFromName(*name) : std::nullopt;
            if (!curve) {
                failure = fail(ErrorCode::InvalidData, Module::Scene,
                               "{}: \"ease\" is the name of an easing curve", path)
                              .value();
                return;
            }
            made.ease = *curve;
        }
        track.keys.push_back(made);
    });
    if (failure) {
        return Unexpected(*failure);
    }
    return {};
}

} // namespace

Result<PropertyClip> parsePropertyClip(std::string_view json, const SceneSchema& schema) {
    Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(std::as_bytes(std::span(json)));
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A clip file is JSON: {}", parsed.error().message);
    }
    const JsonValue root = parsed->root();
    if (!root.isObject() || root["version"].asInt() != kPropertyClipVersion || !root["tracks"].isArray() ||
        root["tracks"].size() == 0) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "A clip file is an object with \"version\" {} and a list of \"tracks\"",
                    kPropertyClipVersion);
    }
    PropertyClip clip;
    clip.m_loop = root["loop"].asBool().value_or(false);
    std::optional<Error> failure;
    usize position = 0;
    root["tracks"].forEach([&](const JsonValue& entry) {
        const std::string where = std::format("tracks[{}]", position++);
        if (failure) {
            return;
        }
        const std::optional<std::string_view> target = entry["target"].asString();
        const usize dot = target ? target->find('.') : std::string_view::npos;
        if (!target || dot == std::string_view::npos || dot == 0 || dot + 1 == target->size()) {
            failure = fail(ErrorCode::InvalidData, Module::Scene, "{}: \"target\" is Component.field", where)
                          .value();
            return;
        }
        const std::string_view componentName = target->substr(0, dot);
        const std::string_view fieldName = target->substr(dot + 1);
        const std::span<const SceneSchema::Entry> entries = schema.entries();
        const auto found = std::ranges::find_if(
            entries, [&](const SceneSchema::Entry& candidate) { return candidate.name == componentName; });
        if (found == entries.end()) {
            failure = fail(ErrorCode::NotFound, Module::Scene, "{}: the schema has no component '{}'", where,
                           componentName)
                          .value();
            return;
        }
        const auto field =
            std::ranges::find_if(found->meta->fields, [&](const ecs::FieldDescriptor& candidate) {
                return candidate.name == fieldName;
            });
        PropertyTrack track;
        track.entry = static_cast<usize>(found - entries.begin());
        track.target = std::string(*target);
        if (field == found->meta->fields.end()) {
            failure = fail(ErrorCode::NotFound, Module::Scene, "{}: '{}' has no field '{}'", where,
                           componentName, fieldName)
                          .value();
            return;
        }
        track.offset = field->offset;
        track.type = field->type;
        if (track.width() == 0) {
            failure = fail(ErrorCode::InvalidData, Module::Scene,
                           "{}: '{}' is not an f32, Vec2, Vec3, Vec4 or Color field", where, *target)
                          .value();
            return;
        }
        if (const Result<void> keys = readKeys(entry["keys"], track, where); !keys) {
            failure = keys.error();
            return;
        }
        clip.m_duration = std::max(clip.m_duration, track.keys.back().time);
        clip.m_tracks.push_back(std::move(track));
    });
    if (failure) {
        return Unexpected(*failure);
    }
    if (root["events"].exists()) {
        if (!root["events"].isArray()) {
            return fail(ErrorCode::InvalidData, Module::Scene, "\"events\" is a list of {{\"t\", \"name\"}}");
        }
        std::optional<Error> eventFailure;
        usize eventPosition = 0;
        root["events"].forEach([&](const JsonValue& event) {
            const std::string where = std::format("events[{}]", eventPosition++);
            const std::optional<f64> time = event["t"].asNumber();
            const std::optional<std::string_view> name = event["name"].asString();
            if (eventFailure) {
                return;
            }
            if (!time || !std::isfinite(*time) || *time < 0.0 || !name || name->empty()) {
                eventFailure = fail(ErrorCode::InvalidData, Module::Scene,
                                    "{}: an event has a \"t\" of 0 or more and a \"name\"", where)
                                   .value();
                return;
            }
            ClipEvent made;
            made.time = static_cast<f32>(*time);
            made.name = std::string(*name);
            clip.m_events.push_back(std::move(made));
        });
        if (eventFailure) {
            return Unexpected(*eventFailure);
        }
        std::ranges::stable_sort(clip.m_events, [](const ClipEvent& left, const ClipEvent& right) {
            return left.time < right.time;
        });
        if (!clip.m_events.empty()) {
            clip.m_duration = std::max(clip.m_duration, clip.m_events.back().time);
        }
    }
    if (root["duration"].exists()) {
        const std::optional<f64> duration = root["duration"].asNumber();
        if (!duration || !std::isfinite(*duration) || *duration < static_cast<f64>(clip.m_duration)) {
            return fail(ErrorCode::InvalidData, Module::Scene,
                        "\"duration\" is a number of seconds that is not before the last key");
        }
        clip.m_duration = static_cast<f32>(*duration);
    }
    return clip;
}

Result<ClipFile> ClipFileLoader::load(assets::AssetLoadContext& /*context*/,
                                      std::span<const std::byte> bytes) {
    const Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(bytes);
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A clip file is JSON: {}", parsed.error().message);
    }
    if (!parsed->root().isObject() || !parsed->root()["tracks"].isArray()) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "A clip file is an object with a list of \"tracks\"");
    }
    return ClipFile{.json = std::string(reinterpret_cast<const char*>(bytes.data()),
                                        bytes.size())}; // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

Result<void> ClipFileLoader::reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                    ClipFile& asset) {
    Result<ClipFile> reloaded = load(context, bytes);
    if (!reloaded) {
        return Unexpected(reloaded.error()); // the asset keeps what it had
    }
    asset = std::move(*reloaded);
    return {};
}

namespace {

// How many times `time` is passed by a clock that goes from `from` to `to` in a clip of `duration` that
// repeats (or does not): the number of k >= 0 with from < time + k * duration <= to (forward), or to <= time
// + k * duration < from (backward).
u32 passes(f32 time, f32 from, f32 to, f32 duration, bool loops) {
    constexpr f64 kMaxPasses = 64.0;             // a clip stopped for a minute does not send thousands
    const auto atOrBefore = [&](f32 at) -> f64 { // occurrences at or before `at`
        if (at < time) {
            return 0.0;
        }
        return loops && duration > 0.0F
                   ? std::floor(static_cast<f64>(at - time) / static_cast<f64>(duration)) + 1.0
                   : 1.0;
    };
    const auto before = [&](f32 at) -> f64 { // occurrences strictly before `at`
        if (at <= time) {
            return 0.0;
        }
        return loops && duration > 0.0F ? std::ceil(static_cast<f64>(at - time) / static_cast<f64>(duration))
                                        : 1.0;
    };
    const f64 count = from <= to ? atOrBefore(to) - atOrBefore(from) : before(from) - before(to);
    return static_cast<u32>(std::clamp(count, 0.0, kMaxPasses));
}

} // namespace

void propertyAnimationSystem(ecs::SystemContext& context, ecs::World& world) {
    TESERRA_PROFILE_FUNCTION();
    const SceneSchema* schema = context.resource<const AnimationContext>().schema;
    if (schema == nullptr) {
        return;
    }
    const f32 dt = context.resource<const Time>().deltaSeconds();
    auto& finished = context.resource<ecs::Events<ClipFinished>>();
    auto& events = context.resource<ecs::Events<AnimationEvent>>();
    for (auto [entity, player] : context.view<AnimationPlayer>()) {
        if (player.source.isReady() &&
            (!player.sourceRead || player.source.version() != player.sourceVersion)) {
            // The file loaded or changed: read it again, and keep the old clip if it does not read.
            player.sourceRead = true;
            player.sourceVersion = player.source.version();
            Result<PropertyClip> read = parsePropertyClip(player.source.get().json, *schema);
            if (read) {
                player.clip = std::make_shared<const PropertyClip>(std::move(*read));
                player.dirty = true;
            } else {
                TESERRA_LOG_WARN(LogCategory::Scene, "A clip file was not used: {}", read.error().message);
            }
        }
        const PropertyClip* clip = player.clip.get();
        if (clip == nullptr) {
            continue;
        }
        if (player.playing && clip->duration() > 0.0F) {
            const f32 before =
                player.started ? player.time : (player.speed >= 0.0F ? -1.0e-6F : clip->duration() + 1.0e-6F);
            player.started = true;
            const f32 after = player.time + dt * player.speed; // not wrapped: the events count the loops
            for (const ClipEvent& event : clip->events()) {
                const u32 count = passes(event.time, before, after, clip->duration(), clip->loops());
                for (u32 pass = 0; pass < count; ++pass) {
                    events.send({.entity = entity, .name = event.name});
                }
            }
            player.time = after;
            if (clip->loops()) {
                player.time = std::fmod(player.time, clip->duration());
                if (player.time < 0.0F) {
                    player.time += clip->duration();
                }
            } else if (player.speed >= 0.0F ? player.time >= clip->duration() : player.time <= 0.0F) {
                player.time = player.speed >= 0.0F ? clip->duration() : 0.0F; // the end it ran into
                player.playing = false;
                finished.send({.entity = entity});
            }
            player.dirty = true;
        }
        if (player.blendFrom != nullptr) {
            // The clip that fades out goes on at its own pace, and the new one is mixed in over it.
            player.blendElapsed += dt;
            player.blendFromTime += dt * player.blendFromSpeed;
            if (player.blendElapsed >= player.blendSeconds) {
                player.blendFrom = nullptr;
                player.dirty = true; // the last frames are the new clip alone
            } else {
                player.blendFrom->apply(world, *schema, entity, player.blendFromTime);
                clip->apply(world, *schema, entity, player.time, player.blendElapsed / player.blendSeconds);
                player.dirty = false;
            }
        }
        if (player.dirty) {
            clip->apply(world, *schema, entity, player.time);
            player.dirty = false;
        }
    }
}

} // namespace teserra::scene
