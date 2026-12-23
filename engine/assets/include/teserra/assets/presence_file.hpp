#pragma once

// A game's rich presence as data (#609, docs/architecture/platform-abstraction.md#rich-presence): a
// `.tpresence` file, JSON inside, whose fields name values that the game sets, so a game that counts goblins
// sets "goblins" and never builds a platform::Presence.
//
//     {
//       "version": 1,
//       "state": "Level {level}",
//       "details": "{goblins} goblins left",
//       "largeImage": "forest", "largeImageText": "{zone}",
//       "party": "{players}", "partyMax": "4",
//       "elapsed": true
//     }

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/services.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace teserra::assets {

/// The version of the presence file; its "version" member.
inline constexpr i64 kPresenceFileVersion = 1;

/// A presence template: each text field of platform::Presence with "{name}" where a value goes
/// (platform::fillPresenceText()).
class PresenceFile {
public:
    /// Reads the text of a `.tpresence` file. Errors: InvalidData, naming what is wrong: not JSON, another
    /// version, or a field that is not a string ("elapsed" is a boolean). Members the engine does not know
    /// are ignored, and every field is optional.
    [[nodiscard]] static Result<PresenceFile> parse(std::string_view json);

    /// The presence with every field filled from `values`. "party" and "partyMax" give the party when both
    /// fill to whole numbers above 0; otherwise there is none. With "elapsed", the presence counts from
    /// `startSeconds` (seconds since the Unix epoch, such as when the game started).
    [[nodiscard]] platform::Presence fill(const platform::PresenceValues& values,
                                          std::optional<i64> startSeconds = std::nullopt) const;

    /// The template of the presence's first line ("state").
    [[nodiscard]] const std::string& state() const noexcept { return m_state; }
    /// The template of its second line ("details").
    [[nodiscard]] const std::string& details() const noexcept { return m_details; }
    /// Whether the presence shows the time since `startSeconds` ("elapsed").
    [[nodiscard]] bool elapsed() const noexcept { return m_elapsed; }

private:
    std::string m_state;
    std::string m_details;
    std::string m_largeImage;
    std::string m_largeImageText;
    std::string m_smallImage;
    std::string m_smallImageText;
    std::string m_party;
    std::string m_partyMax;
    bool m_elapsed = false;
};

} // namespace teserra::assets
