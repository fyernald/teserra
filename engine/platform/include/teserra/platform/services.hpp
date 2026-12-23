#pragma once

// Platform services (ADR-0046, docs/architecture/platform-abstraction.md#platform-services): what a store or
// a chat client gives a game, achievements, stats, rich presence and the overlay, behind one interface, so
// that a game is written once and runs with any of them or none.
//
//     ServiceSet services;
//     services.add(std::make_unique<FakeServices>());
//
//     services.setStat("goblins", 12);
//     services.unlockAchievement("ACH_FIRST_GOBLIN");
//     services.setPresence({.state = "Level 3", .details = "12 goblins left"});
//     services.update(); // once a frame

#include <teserra/core/types.hpp>
#include <teserra/platform/input_actions.hpp>

#include <concepts>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace teserra::platform {

/// Whether a service reaches its store or client.
enum class ServiceStatus : u8 {
    Offline,   ///< Not running, not installed or not set up: every call does nothing.
    Connected, ///< Calls reach the store or client.
};

/// The kind of machine the game runs on, as a service sees it, for choosing controller-first UI.
enum class DeviceKind : u8 {
    Desktop,   ///< A desktop or laptop, or a machine the service cannot tell.
    SteamDeck, ///< A Steam Deck.
};

/// The player as a service knows them.
struct ServiceUser {
    std::string name{}; ///< The display name, UTF-8.
    std::string id{};   ///< A stable id within the service, as text (a Steam id is 64 bits).

    /// Equal when every member is.
    friend bool operator==(const ServiceUser&, const ServiceUser&) = default;
};

/// What the player is doing, for the cards that stores and chat clients show. Each service sends the fields
/// it supports and ignores the rest; empty strings and zero counts are left out.
struct Presence {
    std::string state{};               ///< The first line, such as "Level 3".
    std::string details{};             ///< The second line, such as "12 goblins left".
    std::optional<i64> startSeconds{}; ///< When the activity started, in seconds since the Unix epoch.
    std::optional<i64> endSeconds{};   ///< When it ends, for a countdown; in seconds since the Unix epoch.
    std::string largeImage{};          ///< The key of an image uploaded to the service.
    std::string largeImageText{};      ///< The tooltip of the large image.
    std::string smallImage{};          ///< The key of a second, smaller image.
    std::string smallImageText{};      ///< The tooltip of the small image.
    u32 partySize = 0;                 ///< Players in the party; 0 leaves the party out.
    u32 partyMax = 0;                  ///< The largest party; 0 leaves the party out.

    /// Equal when every member is.
    friend bool operator==(const Presence&, const Presence&) = default;
};

/// Where a text field is, for an on-screen keyboard that a service shows next to it (Steam's on a Steam Deck
/// or in Big Picture): a rect in window coordinates, origin at the top-left.
struct TextInputRequest {
    i32 x = 0;              ///< The field's left edge.
    i32 y = 0;              ///< The field's top edge.
    i32 width = 0;          ///< The field's width.
    i32 height = 0;         ///< The field's height.
    bool multiline = false; ///< A field of several lines.

    /// Equal when every member is.
    friend bool operator==(const TextInputRequest&, const TextInputRequest&) = default;
};

/// The value of a stat: a whole number or a float, as the store declares it.
using StatValue = std::variant<i32, f32>;

/// A service's overlay opened (`active`) or closed.
struct OverlayChanged {
    bool active = false; ///< Whether the overlay is now open.

    /// Equal when every member is.
    friend bool operator==(const OverlayChanged&, const OverlayChanged&) = default;
};

/// A service connected or went offline.
struct ServiceStatusChanged {
    std::string service{};                         ///< The service's name().
    ServiceStatus status = ServiceStatus::Offline; ///< The new status.

    /// Equal when every member is.
    friend bool operator==(const ServiceStatusChanged&, const ServiceStatusChanged&) = default;
};

/// Something a service reports on its own, read with Services::pollEvents().
using ServiceEvent = std::variant<OverlayChanged, ServiceStatusChanged>;

/// A store or client the game talks to (ADR-0046). An implementation answers a part its service lacks with
/// a no-op or an empty query, and no call fails: a game never needs to know which service it runs on.
///
/// Ids of achievements and stats are the store's own strings. Not thread-safe: call it on the main thread,
/// as the stores' libraries expect.
class Services {
public:
    virtual ~Services() = default;

    /// A short name for logs and the debug UI, such as "steam".
    [[nodiscard]] virtual std::string_view name() const = 0;
    /// Whether calls reach the service.
    [[nodiscard]] virtual ServiceStatus status() const = 0;
    /// Lets the service do its work: call it once a frame. Events it reports wait for pollEvents().
    virtual void update() = 0;
    /// Appends what the service reported since the last call to `events`.
    virtual void pollEvents(std::vector<ServiceEvent>& events) = 0;

    /// The signed-in player, if the service has one.
    [[nodiscard]] virtual std::optional<ServiceUser> user() const = 0;
    /// The machine the game runs on.
    [[nodiscard]] virtual DeviceKind deviceKind() const = 0;
    /// Whether the service's overlay is open over the game.
    [[nodiscard]] virtual bool isOverlayActive() const = 0;
    /// Shows the service's on-screen keyboard next to a text field that took the focus, if it has one and
    /// the player is on a controller: its keys arrive as ordinary key and text events. Returns whether it
    /// was shown.
    virtual bool showTextInput(const TextInputRequest& request) = 0;
    /// The path of an image file of `source` as it looks on the controller in the player's hands, drawn by
    /// the service (Steam Input's PNGs): for a button prompt such as "Press [glyph] to jump". Empty when the
    /// service has none, no controller is connected, or `source` is a key or a mouse button.
    [[nodiscard]] virtual std::string glyphPath(const ActionSource& source) const = 0;

    /// Unlocks an achievement; unlocking it again does nothing. Stores may show it only after storeStats().
    virtual void unlockAchievement(std::string_view id) = 0;
    /// Locks an achievement again, for testing a game; stores may ignore it in a release.
    virtual void clearAchievement(std::string_view id) = 0;
    /// Whether an achievement is unlocked; empty when the service has no such achievement or no achievements.
    [[nodiscard]] virtual std::optional<bool> isAchievementUnlocked(std::string_view id) const = 0;

    /// Sets a stat. A value of the wrong kind for the store's stat is ignored by the store.
    virtual void setStat(std::string_view id, StatValue value) = 0;
    /// A stat's value; empty when the service has no such stat or no stats.
    [[nodiscard]] virtual std::optional<StatValue> stat(std::string_view id) const = 0;
    /// Sends changed achievements and stats to the store. Stores limit how often this may be called; call it
    /// at checkpoints, not every frame.
    virtual void storeStats() = 0;

    /// Shows what the player is doing; replaces what was shown.
    virtual void setPresence(const Presence& presence) = 0;
    /// Shows nothing again.
    virtual void clearPresence() = 0;

protected:
    /// Only an implementation makes a Services.
    Services() = default;
    /// Copied only as part of an implementation.
    Services(const Services&) = default;
    /// Copied only as part of an implementation.
    Services& operator=(const Services&) = default;
    /// Moved only as part of an implementation.
    Services(Services&&) = default;
    /// Moved only as part of an implementation.
    Services& operator=(Services&&) = default;
};

/// No service: the default. Offline, every call does nothing and every query is empty.
class NullServices final : public Services {
public:
    [[nodiscard]] std::string_view name() const override { return "none"; }
    [[nodiscard]] ServiceStatus status() const override { return ServiceStatus::Offline; }
    void update() override {}
    void pollEvents(std::vector<ServiceEvent>& /*events*/) override {}
    [[nodiscard]] std::optional<ServiceUser> user() const override { return std::nullopt; }
    [[nodiscard]] DeviceKind deviceKind() const override { return DeviceKind::Desktop; }
    [[nodiscard]] bool isOverlayActive() const override { return false; }
    bool showTextInput(const TextInputRequest& /*request*/) override { return false; }
    [[nodiscard]] std::string glyphPath(const ActionSource& /*source*/) const override { return {}; }
    void unlockAchievement(std::string_view /*id*/) override {}
    void clearAchievement(std::string_view /*id*/) override {}
    [[nodiscard]] std::optional<bool> isAchievementUnlocked(std::string_view /*id*/) const override {
        return std::nullopt;
    }
    void setStat(std::string_view /*id*/, StatValue /*value*/) override {}
    [[nodiscard]] std::optional<StatValue> stat(std::string_view /*id*/) const override {
        return std::nullopt;
    }
    void storeStats() override {}
    void setPresence(const Presence& /*presence*/) override {}
    void clearPresence() override {}
};

/// A service that keeps everything in memory and records every call, for tests and for running a game's
/// achievement logic without a store. It is Connected unless told otherwise, knows any achievement or stat it
/// is given, and reports what a test raises with setOverlayActive() and setStatus().
class FakeServices final : public Services {
public:
    /// A connected fake called `name`.
    explicit FakeServices(std::string name = "fake");

    [[nodiscard]] std::string_view name() const override { return m_name; }
    [[nodiscard]] ServiceStatus status() const override { return m_status; }
    void update() override;
    void pollEvents(std::vector<ServiceEvent>& events) override;
    [[nodiscard]] std::optional<ServiceUser> user() const override { return m_user; }
    [[nodiscard]] DeviceKind deviceKind() const override { return m_deviceKind; }
    [[nodiscard]] bool isOverlayActive() const override { return m_overlayActive; }
    /// Records the call; shows a keyboard only after setShowsTextInput(true).
    bool showTextInput(const TextInputRequest& request) override;
    /// The path that setGlyphPath() gave `source`, or empty.
    [[nodiscard]] std::string glyphPath(const ActionSource& source) const override;
    void unlockAchievement(std::string_view id) override;
    void clearAchievement(std::string_view id) override;
    [[nodiscard]] std::optional<bool> isAchievementUnlocked(std::string_view id) const override;
    void setStat(std::string_view id, StatValue value) override;
    [[nodiscard]] std::optional<StatValue> stat(std::string_view id) const override;
    void storeStats() override;
    void setPresence(const Presence& presence) override;
    void clearPresence() override;

    /// Every call so far, in order, as text: `"unlockAchievement ACH_X"`, `"setStat goblins 12"`,
    /// `"setPresence Level 3"`, `"storeStats"`, `"update"`. Queries are not recorded.
    [[nodiscard]] std::span<const std::string> calls() const noexcept { return m_calls; }
    /// Forgets the recorded calls, not the state they made.
    void clearCalls() noexcept { m_calls.clear(); }

    /// The presence last set, or empty after clearPresence() and at the start.
    [[nodiscard]] const std::optional<Presence>& presence() const noexcept { return m_presence; }
    /// The ids of the unlocked achievements, sorted.
    [[nodiscard]] const std::set<std::string, std::less<>>& unlockedAchievements() const noexcept {
        return m_unlocked;
    }
    /// How many times storeStats() was called.
    [[nodiscard]] u32 storeCount() const noexcept { return m_storeCount; }

    /// Changes the status and reports a ServiceStatusChanged when it differs. Offline makes every call do
    /// nothing, as a real service that lost its connection; queries still answer from what was kept.
    void setStatus(ServiceStatus status);
    /// Opens or closes the overlay and reports an OverlayChanged when it differs.
    void setOverlayActive(bool active);
    /// The player that user() returns.
    void setUser(std::optional<ServiceUser> user) { m_user = std::move(user); }
    /// The machine that deviceKind() returns.
    void setDeviceKind(DeviceKind kind) noexcept { m_deviceKind = kind; }
    /// Whether showTextInput() shows a keyboard, as Steam's does on a Steam Deck.
    void setShowsTextInput(bool shows) noexcept { m_showsTextInput = shows; }
    /// The path glyphPath() returns for `source`; an empty one takes it away.
    void setGlyphPath(const ActionSource& source, std::string path);

private:
    void record(std::string call);

    std::string m_name;
    ServiceStatus m_status = ServiceStatus::Connected;
    DeviceKind m_deviceKind = DeviceKind::Desktop;
    bool m_overlayActive = false;
    bool m_showsTextInput = false;
    std::optional<ServiceUser> m_user{};
    std::set<std::string, std::less<>> m_unlocked;
    std::map<std::string, StatValue, std::less<>> m_stats;
    std::optional<Presence> m_presence{};
    std::vector<std::pair<ActionSource, std::string>> m_glyphs;
    u32 m_storeCount = 0;
    std::vector<std::string> m_calls;
    std::vector<ServiceEvent> m_pending;
};

/// Several services as one: every call goes to each, so one setPresence() reaches every client that shows
/// presence. A query returns the first answer that is not empty, in the order the services were added. With
/// no services it behaves as NullServices.
class ServiceSet final : public Services {
public:
    /// Adds a service after the ones added before; a null pointer is ignored.
    void add(std::unique_ptr<Services> service);
    /// The service called `name`, or null.
    [[nodiscard]] Services* find(std::string_view name) const noexcept;
    /// The services, in the order they were added.
    [[nodiscard]] std::span<const std::unique_ptr<Services>> services() const noexcept { return m_services; }

    /// "set".
    [[nodiscard]] std::string_view name() const override { return "set"; }
    /// Connected when any service is.
    [[nodiscard]] ServiceStatus status() const override;
    void update() override;
    void pollEvents(std::vector<ServiceEvent>& events) override;
    [[nodiscard]] std::optional<ServiceUser> user() const override;
    /// The first kind other than Desktop that a service reports.
    [[nodiscard]] DeviceKind deviceKind() const override;
    /// Whether any service's overlay is open.
    [[nodiscard]] bool isOverlayActive() const override;
    /// Asks each service in order until one shows a keyboard.
    bool showTextInput(const TextInputRequest& request) override;
    /// The first path a service has.
    [[nodiscard]] std::string glyphPath(const ActionSource& source) const override;
    void unlockAchievement(std::string_view id) override;
    void clearAchievement(std::string_view id) override;
    [[nodiscard]] std::optional<bool> isAchievementUnlocked(std::string_view id) const override;
    void setStat(std::string_view id, StatValue value) override;
    [[nodiscard]] std::optional<StatValue> stat(std::string_view id) const override;
    void storeStats() override;
    void setPresence(const Presence& presence) override;
    void clearPresence() override;

private:
    std::vector<std::unique_ptr<Services>> m_services;
};

/// The glyph of button action `id` for a prompt (Services::glyphPath()): the image of its first gamepad
/// source on the player's controller, while they play on a gamepad (InputActions::lastDevice()). Empty on the
/// keyboard and mouse, for an action without a gamepad source, and without a service that draws glyphs; a
/// prompt then shows InputActions::prompt()'s text.
[[nodiscard]] std::string promptGlyph(const InputActions& actions, ActionId id, const Services& services);

/// The values a presence template's fields name (assets::PresenceFile): "{level}" in a field shows the value
/// set as "level". A game sets them where the values change and the App sends the filled presence when one
/// does, so the game never builds a Presence itself.
///
///     values.set("level", 3);
///     values.set("zone", "the Mines");
class PresenceValues {
public:
    /// Sets `name` to `value`. A value that changes counts as a change (revision()); setting the same one
    /// does not.
    void set(std::string_view name, std::string_view value);
    /// Sets `name` to a whole number, written in decimal.
    void set(std::string_view name, i64 value);
    /// Sets `name` to a whole number of another type; without this overload a literal 0 could be a null
    /// string as well and would not compile.
    template <std::integral T>
    void set(std::string_view name, T value) {
        set(name, static_cast<i64>(value));
    }
    /// Sets `name` to a string; without this overload a string literal would pick the integer one.
    void set(std::string_view name, const char* value) { set(name, std::string_view(value)); }
    /// Removes `name`, so the fields that name it show it empty.
    void erase(std::string_view name);
    /// The value of `name`, or null when it was never set.
    [[nodiscard]] const std::string* find(std::string_view name) const noexcept;
    /// Grows by one with each change of a value, so a reader that kept the last one knows when to fill the
    /// template again.
    [[nodiscard]] u64 revision() const noexcept { return m_revision; }

private:
    std::map<std::string, std::string, std::less<>> m_values;
    u64 m_revision = 0;
};

/// `text` with each "{name}" replaced by the value of `name` in `values`, or by nothing when it has none;
/// "{{" and "}}" are a brace. A "{" without its "}" stays as it is.
[[nodiscard]] std::string fillPresenceText(std::string_view text, const PresenceValues& values);

/// The App's services for scene systems: the App puts it in every scene's world as a resource.
///
///     schedule.add(Phase::Update, "first goblin", [](ecs::SystemContext& ctx) {
///         ctx.resource<platform::GameServices>().services->unlockAchievement("ACH_FIRST_GOBLIN");
///         ctx.resource<platform::GameServices>().presence->set("goblins", 1);
///     }).writesResource<platform::GameServices>();
struct GameServices {
    /// The App's ServiceSet; null in a world without an App, such as a test's.
    Services* services = nullptr;
    /// The values the App's presence template names (ServicesSettings::presenceFile); null without an App.
    PresenceValues* presence = nullptr;
};

} // namespace teserra::platform
