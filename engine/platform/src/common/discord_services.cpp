// Discord as a platform service (#609, ADR-0046): a small state machine over discord_ipc.hpp. update() looks
// for Discord now and then, handshakes, reads what Discord sent without waiting and sends the newest
// presence at most every kDiscordPresenceInterval.

#include <teserra/platform/discord_services.hpp>

#include <teserra/core/log.hpp>

#include "common/discord_ipc.hpp"

#include <array>
#include <utility>

namespace teserra::platform {

namespace discord {

namespace {

class DiscordServices final : public Services {
public:
    DiscordServices(DiscordServicesDesc desc, const Clock& clock, Connector connect)
        : m_desc(std::move(desc)), m_clock(&clock), m_connect(std::move(connect)) {}

    [[nodiscard]] std::string_view name() const override { return "discord"; }
    [[nodiscard]] ServiceStatus status() const override {
        return m_ready ? ServiceStatus::Connected : ServiceStatus::Offline;
    }

    void update() override {
        const std::chrono::nanoseconds now = m_clock->now();
        if (m_connection == nullptr) {
            if (m_lastAttempt && now - *m_lastAttempt < m_desc.retryInterval) {
                return;
            }
            m_lastAttempt = now;
            connect();
            return;
        }
        if (!receive()) {
            disconnect();
            return;
        }
        if (m_ready && m_dirty && (!m_lastSent || now - *m_lastSent >= kDiscordPresenceInterval)) {
            const std::string json =
                activityJson(m_presence ? &*m_presence : nullptr, currentProcessId(), ++m_nonce);
            if (!send(Opcode::Frame, json)) {
                disconnect();
                return;
            }
            m_dirty = false;
            m_lastSent = now;
        }
    }

    void pollEvents(std::vector<ServiceEvent>& events) override {
        events.insert(events.end(), m_pending.begin(), m_pending.end());
        m_pending.clear();
    }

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

    void setPresence(const Presence& presence) override {
        if (m_presence != presence) {
            m_presence = presence;
            m_dirty = true;
        }
    }

    void clearPresence() override {
        if (m_presence) {
            m_presence.reset();
            m_dirty = true;
        }
    }

private:
    void connect() {
        Result<std::unique_ptr<Connection>> connection = m_connect();
        if (!connection) {
            return; // not running: look again after the retry interval
        }
        m_connection = std::move(*connection);
        if (!send(Opcode::Handshake, handshakeJson(m_desc.applicationId))) {
            disconnect();
        }
    }

    // Reads and handles what Discord sent; false when the connection is over.
    [[nodiscard]] bool receive() {
        std::array<std::byte, 4096> chunk{};
        while (true) {
            const Result<usize> read = m_connection->read(chunk);
            if (!read) {
                return false;
            }
            if (*read == 0) {
                break;
            }
            m_received.insert(m_received.end(), chunk.begin(),
                              chunk.begin() + static_cast<std::ptrdiff_t>(*read));
        }
        while (true) {
            Result<std::optional<Frame>> taken = takeFrame(m_received);
            if (!taken) {
                TESERRA_LOG_WARN(LogCategory::Platform, "{}", taken.error());
                return false;
            }
            const std::optional<Frame>& next = *taken;
            if (!next.has_value()) {
                return true;
            }
            const Frame& frame = *next;
            switch (frame.opcode) {
                case Opcode::Frame:
                    if (!m_ready && isReady(frame.json)) {
                        m_ready = true;
                        m_dirty = true; // the presence set while offline
                        m_pending.emplace_back(
                            ServiceStatusChanged{.service = "discord", .status = ServiceStatus::Connected});
                    }
                    break;
                case Opcode::Ping:
                    if (!send(Opcode::Pong, frame.json)) {
                        return false;
                    }
                    break;
                case Opcode::Close:
                    TESERRA_LOG_INFO(LogCategory::Platform, "Discord closed the presence connection: {}",
                                     frame.json);
                    return false;
                case Opcode::Handshake:
                case Opcode::Pong:
                    break;
            }
        }
    }

    [[nodiscard]] bool send(Opcode opcode, std::string_view json) {
        return m_connection->write(encodeFrame(opcode, json)).has_value();
    }

    void disconnect() {
        m_connection.reset();
        m_received.clear();
        m_lastSent.reset();
        if (m_ready) {
            m_ready = false;
            m_pending.emplace_back(
                ServiceStatusChanged{.service = "discord", .status = ServiceStatus::Offline});
        }
        m_dirty = true; // sent again on the next connection
    }

    DiscordServicesDesc m_desc;
    const Clock* m_clock;
    Connector m_connect;
    std::unique_ptr<Connection> m_connection;
    std::vector<std::byte> m_received;
    std::optional<std::chrono::nanoseconds> m_lastAttempt{};
    std::optional<std::chrono::nanoseconds> m_lastSent{};
    bool m_ready = false;
    bool m_dirty = false;
    std::optional<Presence> m_presence{};
    u64 m_nonce = 0;
    std::vector<ServiceEvent> m_pending;
};

} // namespace

std::unique_ptr<Services> makeServices(DiscordServicesDesc desc, const Clock& clock, Connector connect) {
    return std::make_unique<DiscordServices>(std::move(desc), clock, std::move(connect));
}

} // namespace discord

std::unique_ptr<Services> makeDiscordServices(DiscordServicesDesc desc, const Clock& clock) {
    return discord::makeServices(std::move(desc), clock, [] { return discord::connectToDiscord(); });
}

} // namespace teserra::platform
