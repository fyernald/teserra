#include <teserra/scene/property_clip_def.hpp>

#include <teserra/assets/json_writer.hpp>
#include <teserra/scene/ease_names.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <span>
#include <utility>

namespace teserra::scene {

namespace {

u32 widthOf(ecs::FieldType type) noexcept {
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

} // namespace

std::optional<ClipField> findClipField(const SceneSchema& schema, std::string_view target) {
    const usize dot = target.find('.');
    if (dot == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view component = target.substr(0, dot);
    const std::string_view name = target.substr(dot + 1);
    const std::span<const SceneSchema::Entry> entries = schema.entries();
    const auto entry = std::ranges::find(entries, component, &SceneSchema::Entry::name);
    if (entry == entries.end() || entry->meta == nullptr) {
        return std::nullopt;
    }
    const auto field = std::ranges::find(entry->meta->fields, name, &ecs::FieldDescriptor::name);
    if (field == entry->meta->fields.end() || widthOf(field->type) == 0) {
        return std::nullopt;
    }
    return ClipField{.entry = static_cast<usize>(entry - entries.begin()),
                     .offset = field->offset,
                     .width = widthOf(field->type)};
}

std::vector<std::string> clipTargets(ecs::World& world, const SceneSchema& schema, ecs::Entity entity) {
    std::vector<std::string> targets;
    if (!world.isAlive(entity)) {
        return targets;
    }
    for (const SceneSchema::Entry& entry : schema.entries()) {
        if (entry.meta == nullptr || entry.has == nullptr || !entry.has(world, entity)) {
            continue;
        }
        for (const ecs::FieldDescriptor& field : entry.meta->fields) {
            if (widthOf(field.type) != 0) {
                targets.push_back(std::string(entry.name) + "." + std::string(field.name));
            }
        }
    }
    return targets;
}

std::optional<std::array<f32, 4>> readClipField(ecs::World& world, const SceneSchema& schema,
                                                ecs::Entity entity, const ClipField& field) {
    const std::span<const SceneSchema::Entry> entries = schema.entries();
    void* component = field.entry < entries.size() && world.isAlive(entity)
                          ? entries[field.entry].get(world, entity)
                          : nullptr;
    if (component == nullptr) {
        return std::nullopt;
    }
    std::array<f32, 4> value{};
    std::memcpy(value.data(), static_cast<const std::byte*>(component) + field.offset,
                field.width * sizeof(f32));
    return value;
}

void writeClipField(ecs::World& world, const SceneSchema& schema, ecs::Entity entity, const ClipField& field,
                    const std::array<f32, 4>& value) {
    const std::span<const SceneSchema::Entry> entries = schema.entries();
    void* component = field.entry < entries.size() && world.isAlive(entity)
                          ? entries[field.entry].get(world, entity)
                          : nullptr;
    if (component != nullptr) {
        std::memcpy(static_cast<std::byte*>(component) + field.offset, value.data(),
                    field.width * sizeof(f32));
    }
}

PropertyClipDef PropertyClipDef::of(const PropertyClip& clip) {
    PropertyClipDef def{.duration = clip.duration(), .loop = clip.loops(), .events = clip.events()};
    for (const PropertyTrack& track : clip.tracks()) {
        def.tracks.push_back({.target = track.target, .width = track.width(), .keys = track.keys});
    }
    return def;
}

ClipTrackDef* PropertyClipDef::find(std::string_view target) noexcept {
    const auto found = std::ranges::find(tracks, target, &ClipTrackDef::target);
    return found != tracks.end() ? &*found : nullptr;
}

f32 PropertyClipDef::lastTime() const noexcept {
    f32 last = 0.0F;
    for (const ClipTrackDef& track : tracks) {
        if (!track.keys.empty()) {
            last = std::max(last, track.keys.back().time);
        }
    }
    for (const ClipEvent& event : events) {
        last = std::max(last, event.time);
    }
    return last;
}

usize setKey(ClipTrackDef& track, PropertyKey key) {
    key.time = std::max(key.time, 0.0F);
    const auto at = std::ranges::find_if(
        track.keys, [&](const PropertyKey& each) { return std::abs(each.time - key.time) <= kSameKeyTime; });
    if (at != track.keys.end()) {
        *at = key;
        return static_cast<usize>(at - track.keys.begin());
    }
    const auto after = std::ranges::upper_bound(track.keys, key.time, {}, &PropertyKey::time);
    return static_cast<usize>(track.keys.insert(after, key) - track.keys.begin());
}

std::optional<usize> moveKey(ClipTrackDef& track, usize index, f32 time) {
    if (index >= track.keys.size()) {
        return std::nullopt;
    }
    time = std::max(time, 0.0F);
    for (usize other = 0; other < track.keys.size(); ++other) {
        if (other != index && std::abs(track.keys[other].time - time) <= kSameKeyTime) {
            return std::nullopt;
        }
    }
    PropertyKey key = track.keys[index];
    key.time = time;
    track.keys.erase(track.keys.begin() + static_cast<std::ptrdiff_t>(index));
    return setKey(track, key);
}

std::string writePropertyClip(const PropertyClipDef& def) {
    using Layout = assets::JsonWriter::Layout;
    assets::JsonWriter json(2);
    json.beginObject();
    json.key("version").integer(kPropertyClipVersion);
    json.key("duration").number(std::max(def.duration, def.lastTime()));
    if (def.loop) {
        json.key("loop").boolean(true);
    }
    json.key("tracks").beginArray(Layout::Expanded);
    for (const ClipTrackDef& track : def.tracks) {
        if (track.keys.empty()) {
            continue;
        }
        json.beginObject(Layout::Expanded).key("target").string(track.target);
        json.key("keys").beginArray(Layout::Expanded);
        for (const PropertyKey& key : track.keys) {
            json.beginObject(Layout::Inline).key("t").number(key.time).key("v");
            if (track.width == 1) {
                json.number(key.value[0]);
            } else {
                json.beginArray();
                for (u32 index = 0; index < track.width; ++index) {
                    json.number(key.value[index]);
                }
                json.endArray();
            }
            if (key.ease != Ease::Linear) {
                json.key("ease").string(easeName(key.ease));
            }
            json.endObject();
        }
        json.endArray().endObject();
    }
    json.endArray();
    if (!def.events.empty()) {
        json.key("events").beginArray(Layout::Expanded);
        for (const ClipEvent& event : def.events) {
            json.beginObject(Layout::Inline)
                .key("t")
                .number(event.time)
                .key("name")
                .string(event.name)
                .endObject();
        }
        json.endArray();
    }
    json.endObject();
    return json.text() + "\n";
}

} // namespace teserra::scene
