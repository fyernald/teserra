#include <teserra/engine/display_settings.hpp>

#include <teserra/core/log.hpp>

namespace teserra::engine {

namespace {

// The largest size of a window or a video mode that is believed; beyond it a member is skipped.
constexpr i64 kMaxSize = 16384;
constexpr i64 kMaxMonitor = 255;
constexpr i64 kMaxRefreshRate = 1000;

// A size {"width": w, "height": h} with both sides from 1 to kMaxSize, or nothing.
std::optional<UVec2> readSize(const assets::JsonValue& object) {
    const std::optional<i64> width = object["width"].asInt();
    const std::optional<i64> height = object["height"].asInt();
    if (!width || !height || *width < 1 || *height < 1 || *width > kMaxSize || *height > kMaxSize) {
        return std::nullopt;
    }
    return UVec2{static_cast<u32>(*width), static_cast<u32>(*height)};
}

void writeSize(assets::JsonWriter& json, std::string_view name, UVec2 size) {
    json.key(name).beginObject().key("width").integer(size.x).key("height").integer(size.y).endObject();
}

} // namespace

std::string_view displayModeToText(platform::WindowMode mode) noexcept {
    switch (mode) {
        case platform::WindowMode::Windowed:
            return "windowed";
        case platform::WindowMode::Fullscreen:
            return "fullscreen";
        case platform::WindowMode::ExclusiveFullscreen:
            return "exclusive";
    }
    return "windowed";
}

std::optional<platform::WindowMode> displayModeFromText(std::string_view text) noexcept {
    for (const platform::WindowMode mode : {platform::WindowMode::Windowed, platform::WindowMode::Fullscreen,
                                            platform::WindowMode::ExclusiveFullscreen}) {
        if (displayModeToText(mode) == text) {
            return mode;
        }
    }
    return std::nullopt;
}

void writeDisplaySettings(const DisplaySettings& settings, assets::JsonWriter& json) {
    json.key("mode").string(displayModeToText(settings.mode));
    if (settings.monitor) {
        json.key("monitor").integer(*settings.monitor);
    }
    if (settings.mode == platform::WindowMode::ExclusiveFullscreen && settings.videoMode.size.x > 0) {
        json.key("videoMode")
            .beginObject()
            .key("width")
            .integer(settings.videoMode.size.x)
            .key("height")
            .integer(settings.videoMode.size.y)
            .key("refreshRate")
            .integer(settings.videoMode.refreshRate)
            .endObject();
    }
    json.key("vsync").boolean(settings.vsync);
    if (settings.windowSize.x > 0 && settings.windowSize.y > 0) {
        writeSize(json, "windowSize", settings.windowSize);
    }
}

DisplaySettingsRead readDisplaySettings(const assets::JsonValue& object, const DisplaySettings& base) {
    DisplaySettingsRead read{.settings = base, .skipped = 0};
    if (!object.isObject()) {
        return read;
    }
    DisplaySettings& settings = read.settings;

    if (const assets::JsonValue mode = object["mode"]; mode.exists()) {
        const std::optional<std::string_view> text = mode.asString();
        if (const std::optional<platform::WindowMode> parsed =
                text ? displayModeFromText(*text) : std::nullopt) {
            settings.mode = *parsed;
        } else {
            ++read.skipped;
        }
    }
    if (const assets::JsonValue monitor = object["monitor"]; monitor.exists()) {
        const std::optional<i64> index = monitor.asInt();
        if (index && *index >= 0 && *index <= kMaxMonitor) {
            settings.monitor = static_cast<u32>(*index);
        } else {
            ++read.skipped;
        }
    }
    if (const assets::JsonValue videoMode = object["videoMode"]; videoMode.exists()) {
        const std::optional<UVec2> size = videoMode.isObject() ? readSize(videoMode) : std::nullopt;
        const std::optional<i64> rate =
            videoMode.isObject() ? videoMode["refreshRate"].asInt() : std::nullopt;
        if (size && rate && *rate >= 0 && *rate <= kMaxRefreshRate) {
            settings.videoMode = {.size = *size, .refreshRate = static_cast<u32>(*rate)};
        } else {
            ++read.skipped;
        }
    }
    if (const assets::JsonValue vsync = object["vsync"]; vsync.exists()) {
        if (const std::optional<bool> on = vsync.asBool()) {
            settings.vsync = *on;
        } else {
            ++read.skipped;
        }
    }
    if (const assets::JsonValue windowSize = object["windowSize"]; windowSize.exists()) {
        if (const std::optional<UVec2> size = windowSize.isObject() ? readSize(windowSize) : std::nullopt) {
            settings.windowSize = *size;
        } else {
            ++read.skipped;
        }
    }
    return read;
}

Result<void> saveDisplaySettings(const DisplaySettings& settings, const assets::SaveData& file) {
    return file.save(kDisplaySettingsVersion,
                     [&](assets::JsonWriter& json) { writeDisplaySettings(settings, json); });
}

std::optional<DisplaySettingsRead> loadDisplaySettings(const assets::SaveData& file,
                                                       const DisplaySettings& base) {
    const assets::SaveLoad loaded = file.load();
    if (loaded.status != assets::SaveStatus::Loaded || !loaded.document) {
        return std::nullopt;
    }
    if (loaded.version != kDisplaySettingsVersion) {
        TESERRA_LOG_WARN(LogCategory::App,
                         "Display settings in '{}' are version {}, this game reads {}: ignored", file.path(),
                         loaded.version, kDisplaySettingsVersion);
        return std::nullopt;
    }
    DisplaySettingsRead read = readDisplaySettings(loaded.document->root(), base);
    if (read.skipped > 0) {
        TESERRA_LOG_WARN(LogCategory::App,
                         "Display settings in '{}': {} members could not be used and were left out",
                         file.path(), read.skipped);
    }
    return read;
}

} // namespace teserra::engine
