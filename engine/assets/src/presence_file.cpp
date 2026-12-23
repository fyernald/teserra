#include <teserra/assets/presence_file.hpp>

#include <teserra/assets/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <utility>

namespace teserra::assets {

namespace {

// A whole number of 1 or more that `text` is all of, as a party size; 0 for anything else.
u32 partyCount(std::string_view text) noexcept {
    u32 count = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), count);
    return error == std::errc{} && end == text.data() + text.size() ? count : 0;
}

} // namespace

Result<PresenceFile> PresenceFile::parse(std::string_view json) {
    Result<JsonDocument> parsed = JsonDocument::parse(json);
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Assets, "A presence file is JSON: {}",
                    parsed.error().message);
    }
    const JsonValue root = parsed->root();
    if (!root.isObject() || root["version"].asInt() != kPresenceFileVersion) {
        return fail(ErrorCode::InvalidData, Module::Assets,
                    "A presence file is an object with \"version\" {}", kPresenceFileVersion);
    }
    PresenceFile file;
    const std::array<std::pair<std::string_view, std::string*>, 8> fields{{
        {"state", &file.m_state},
        {"details", &file.m_details},
        {"largeImage", &file.m_largeImage},
        {"largeImageText", &file.m_largeImageText},
        {"smallImage", &file.m_smallImage},
        {"smallImageText", &file.m_smallImageText},
        {"party", &file.m_party},
        {"partyMax", &file.m_partyMax},
    }};
    for (const auto& [key, field] : fields) {
        const JsonValue value = root[key];
        if (!value.exists()) {
            continue;
        }
        const std::optional<std::string_view> text = value.asString();
        if (!text) {
            return fail(ErrorCode::InvalidData, Module::Assets, "The presence's \"{}\" is a string, not {}",
                        key, value.typeName());
        }
        *field = std::string(*text);
    }
    if (root["elapsed"].exists()) {
        const std::optional<bool> elapsed = root["elapsed"].asBool();
        if (!elapsed) {
            return fail(ErrorCode::InvalidData, Module::Assets,
                        "The presence's \"elapsed\" is true or false");
        }
        file.m_elapsed = *elapsed;
    }
    return file;
}

platform::Presence PresenceFile::fill(const platform::PresenceValues& values,
                                      std::optional<i64> startSeconds) const {
    platform::Presence presence{
        .state = platform::fillPresenceText(m_state, values),
        .details = platform::fillPresenceText(m_details, values),
        .startSeconds = m_elapsed ? startSeconds : std::nullopt,
        .largeImage = platform::fillPresenceText(m_largeImage, values),
        .largeImageText = platform::fillPresenceText(m_largeImageText, values),
        .smallImage = platform::fillPresenceText(m_smallImage, values),
        .smallImageText = platform::fillPresenceText(m_smallImageText, values),
    };
    const u32 size = partyCount(platform::fillPresenceText(m_party, values));
    const u32 max = partyCount(platform::fillPresenceText(m_partyMax, values));
    if (size > 0 && max > 0) {
        presence.partySize = size;
        presence.partyMax = std::max(size, max);
    }
    return presence;
}

} // namespace teserra::assets
