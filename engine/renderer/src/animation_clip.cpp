#include <teserra/renderer/animation_clip.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/assets/mount_table.hpp>

#include <format>
#include <optional>
#include <string>
#include <utility>

namespace teserra::renderer {

namespace {

Unexpected invalidClip(std::string_view message) {
    return Unexpected(
        Error{.code = ErrorCode::InvalidData, .module = Module::Renderer, .message = std::string(message)});
}

// The frames named by "frames", "prefix" or "tag", or every region; a tag brings its durations and mode.
Result<void> readFrames(assets::JsonValue root, const SpriteSheet& sheet, AnimationClip& clip) {
    const assets::JsonValue frames = root["frames"];
    const assets::JsonValue prefix = root["prefix"];
    const assets::JsonValue tag = root["tag"];
    if (static_cast<int>(frames.exists()) + static_cast<int>(prefix.exists()) +
            static_cast<int>(tag.exists()) >
        1) {
        return invalidClip("A clip has at most one of 'frames', 'prefix' and 'tag'");
    }
    if (tag.exists()) {
        const std::optional<std::string_view> name = tag.asString();
        if (!name) {
            return invalidClip("'tag' must be a string");
        }
        const SheetClip* found = sheet.findClip(*name);
        if (found == nullptr) {
            return invalidClip(std::format("The sheet has no tag '{}'", *name));
        }
        clip.frames = found->frames;
        clip.durations = found->durations;
        clip.mode = found->mode;
    } else if (prefix.exists()) {
        const std::optional<std::string_view> name = prefix.asString();
        if (!name) {
            return invalidClip("'prefix' must be a string");
        }
        clip.frames = regionsNamed(sheet, *name);
        if (clip.frames.empty()) {
            return invalidClip(std::format("No region of the sheet starts with '{}'", *name));
        }
    } else if (frames.exists()) {
        bool valid = frames.isArray() && frames.size() > 0;
        frames.forEach([&](assets::JsonValue value) {
            const std::optional<i64> index = value.asInt();
            valid = index && *index >= 0 && *index < static_cast<i64>(sheet.regions().size());
            if (valid) {
                clip.frames.push_back(static_cast<u32>(*index));
            }
            return valid;
        });
        if (!valid) {
            return invalidClip(std::format("'frames' must be region indices of the sheet, which has {}",
                                           sheet.regions().size()));
        }
    } else {
        for (u32 index = 0; index < sheet.regions().size(); ++index) {
            clip.frames.push_back(index);
        }
    }
    if (clip.frames.empty()) {
        return invalidClip("The clip has no frames");
    }
    return {};
}

// "fps", "mode" and "durations", which replace what a tag brought.
Result<void> readTiming(assets::JsonValue root, AnimationClip& clip) {
    if (root["fps"].exists()) {
        const std::optional<f64> fps = root["fps"].asNumber();
        if (!fps || !(*fps > 0.0)) {
            return invalidClip("'fps' must be a positive number");
        }
        clip.fps = static_cast<f32>(*fps);
        clip.durations.clear();
    }
    if (root["mode"].exists()) {
        const std::string_view mode = root["mode"].asString().value_or("");
        if (mode == "loop") {
            clip.mode = AnimationMode::Loop;
        } else if (mode == "once") {
            clip.mode = AnimationMode::Once;
        } else if (mode == "pingpong") {
            clip.mode = AnimationMode::PingPong;
        } else {
            return invalidClip("'mode' must be \"loop\", \"once\" or \"pingpong\"");
        }
    }
    const assets::JsonValue durations = root["durations"];
    if (!durations.exists()) {
        return {};
    }
    clip.durations.clear();
    bool valid = durations.isArray() && durations.size() == clip.frames.size();
    durations.forEach([&](assets::JsonValue value) {
        const std::optional<f64> milliseconds = value.asNumber();
        valid = valid && milliseconds && *milliseconds > 0.0;
        if (valid) {
            clip.durations.push_back(static_cast<f32>(*milliseconds / 1000.0));
        }
        return valid;
    });
    if (!valid) {
        return invalidClip(std::format(
            "'durations' must be {} positive numbers of milliseconds, one per frame", clip.frames.size()));
    }
    return {};
}

} // namespace

Result<assets::PreparedAsset> AnimationClipLoader::prepare(const assets::AssetPrepareContext& context,
                                                           std::span<const std::byte> bytes) const {
    // Only the path of the sheet: load() reports what is wrong with a file.
    if (const Result<assets::JsonDocument> document = assets::JsonDocument::parse(bytes)) {
        if (const std::optional<std::string_view> path = document->root()["sheet"].asString()) {
            if (const Result<std::string> resolved = assets::resolveRelativePath(context.path(), *path)) {
                context.dependsOn<SpriteSheet>(*resolved);
            }
        }
    }
    return assets::PreparedAsset{};
}

Result<AnimationClip> AnimationClipLoader::load(assets::AssetLoadContext& context,
                                                std::span<const std::byte> bytes) {
    Result<assets::JsonDocument> document = assets::JsonDocument::parse(bytes);
    if (!document) {
        return Unexpected(Error{
            .code = document.error().code, .module = Module::Renderer, .message = document.error().message});
    }
    const assets::JsonValue root = document->root();
    if (!root.isObject()) {
        return invalidClip(std::format("An animation clip file holds an object, not {}", root.typeName()));
    }
    const std::optional<std::string_view> sheetPath = root["sheet"].asString();
    if (!sheetPath) {
        return invalidClip(std::format("'sheet' must be a string, not {}", root["sheet"].typeName()));
    }
    TESERRA_TRY_ASSIGN(const std::string resolved, assets::resolveRelativePath(context.path(), *sheetPath));

    AnimationClip clip;
    clip.sheet = context.load<SpriteSheet>(resolved);
    if (!clip.sheet.isReady()) {
        return invalidClip(std::format("The sheet '{}' could not be loaded", resolved));
    }
    TESERRA_TRY(readFrames(root, clip.sheet.get(), clip));
    TESERRA_TRY(readTiming(root, clip));
    return clip;
}

Result<void> AnimationClipLoader::reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                         AnimationClip& asset) {
    TESERRA_TRY_ASSIGN(AnimationClip next, load(context, bytes));
    asset = std::move(next);
    return {};
}

} // namespace teserra::renderer
