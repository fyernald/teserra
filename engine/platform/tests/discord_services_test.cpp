// Discord as a platform service (#609, ADR-0046): the frames of its IPC, the JSON the engine writes, and the
// service against a fake connection: looking for Discord now and then, the handshake, READY, pings, the
// presence sent at most every few seconds, and Discord going away.

#include <teserra/platform/discord_services.hpp>

#include "common/discord_ipc.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::platform;
using namespace teserra::platform::discord;
using namespace std::chrono_literals;
using Catch::Matchers::ContainsSubstring;

namespace {

// What the fake Discord saw and what it sends.
struct FakeDiscord {
    bool running = true;
    u32 connections = 0;
    bool closed = false;
    std::vector<Frame> received;   // decoded from what the game wrote
    std::vector<std::byte> toGame; // what the game reads next

    void reply(Opcode opcode, std::string_view json) {
        const std::vector<std::byte> bytes = encodeFrame(opcode, json);
        toGame.insert(toGame.end(), bytes.begin(), bytes.end());
    }
};

class FakeConnection final : public Connection {
public:
    explicit FakeConnection(std::shared_ptr<FakeDiscord> discord)
        : m_discord(std::move(discord)) {}

    Result<void> write(std::span<const std::byte> bytes) override {
        if (m_discord->closed) {
            return fail(ErrorCode::IoFailure, Module::Platform, "gone");
        }
        m_written.insert(m_written.end(), bytes.begin(), bytes.end());
        while (true) {
            Result<std::optional<Frame>> taken = takeFrame(m_written);
            std::optional<Frame> frame = taken ? std::move(*taken) : std::nullopt;
            if (!frame.has_value()) {
                break;
            }
            m_discord->received.push_back(std::move(*frame));
        }
        return {};
    }

    Result<usize> read(std::span<std::byte> bytes) override {
        if (m_discord->closed) {
            return fail(ErrorCode::IoFailure, Module::Platform, "gone");
        }
        const usize count = std::min(bytes.size(), m_discord->toGame.size());
        std::copy_n(m_discord->toGame.begin(), count, bytes.begin());
        m_discord->toGame.erase(m_discord->toGame.begin(),
                                m_discord->toGame.begin() + static_cast<std::ptrdiff_t>(count));
        return count;
    }

private:
    std::shared_ptr<FakeDiscord> m_discord;
    std::vector<std::byte> m_written;
};

// The next frame of `stream`, which must not be broken.
std::optional<Frame> take(std::vector<std::byte>& stream) {
    Result<std::optional<Frame>> frame = takeFrame(stream);
    REQUIRE(frame.has_value());
    return std::move(*frame);
}

struct Fixture {
    Fixture() {
        services =
            makeServices({.applicationId = "1234", .retryInterval = 5s}, clock,
                         [this]() -> Result<std::unique_ptr<Connection>> {
                             if (!discord->running) {
                                 return fail(ErrorCode::NotFound, Module::Platform, "not running");
                             }
                             ++discord->connections;
                             discord->closed = false;
                             return std::unique_ptr<Connection>(std::make_unique<FakeConnection>(discord));
                         });
    }

    // Connects and answers the handshake with READY.
    void connectReady() {
        services->update();
        REQUIRE_FALSE(discord->received.empty());
        REQUIRE(discord->received.back().opcode == Opcode::Handshake);
        discord->reply(Opcode::Frame, R"({"cmd":"DISPATCH","data":{"v":1},"evt":"READY","nonce":null})");
        services->update();
    }

    std::vector<ServiceEvent> events() {
        std::vector<ServiceEvent> polled;
        services->pollEvents(polled);
        return polled;
    }

    ManualClock clock;
    std::shared_ptr<FakeDiscord> discord = std::make_shared<FakeDiscord>();
    std::unique_ptr<Services> services;
};

} // namespace

TEST_CASE("Discord IPC: frames are an opcode, a length and the body, little-endian",
          "[platform][services][discord]") {
    const std::vector<std::byte> bytes = encodeFrame(Opcode::Frame, "{}");
    REQUIRE(bytes.size() == 10);
    CHECK(bytes[0] == std::byte{1});
    CHECK(bytes[4] == std::byte{2});
    CHECK(bytes[8] == std::byte{'{'});

    std::vector<std::byte> stream = bytes;
    const std::vector<std::byte> second = encodeFrame(Opcode::Ping, "[1]");
    stream.insert(stream.end(), second.begin(), second.begin() + 5); // half of the next frame
    CHECK(take(stream) == std::optional<Frame>{Frame{.opcode = Opcode::Frame, .json = "{}"}});
    CHECK(take(stream) == std::optional<Frame>{});
    stream.insert(stream.end(), second.begin() + 5, second.end());
    CHECK(take(stream) == std::optional<Frame>{Frame{.opcode = Opcode::Ping, .json = "[1]"}});
    CHECK(stream.empty());

    std::vector<std::byte> broken = encodeFrame(Opcode::Frame, "{}");
    broken[0] = std::byte{9};
    CHECK_FALSE(takeFrame(broken).has_value());
}

TEST_CASE("Discord IPC: the handshake and the activity as JSON", "[platform][services][discord]") {
    CHECK(escapeJson("a \"b\" \\ c\n\x01 \xC3\xA9") == "a \\\"b\\\" \\\\ c\\n\\u0001 \xC3\xA9");
    CHECK(handshakeJson("1234") == R"({"v":1,"client_id":"1234"})");
    CHECK(activityJson(nullptr, 42, 7) == R"({"cmd":"SET_ACTIVITY","nonce":"7","args":{"pid":42}})");

    const Presence full{.state = "Level 3",
                        .details = "12 goblins left",
                        .startSeconds = 1'700'000'000,
                        .largeImage = "logo",
                        .largeImageText = "Lantern Rush",
                        .partySize = 1,
                        .partyMax = 4};
    CHECK(activityJson(&full, 42, 8) ==
          R"({"cmd":"SET_ACTIVITY","nonce":"8","args":{"pid":42,"activity":{"state":"Level 3",)"
          R"("details":"12 goblins left","timestamps":{"start":1700000000000},)"
          R"("assets":{"large_image":"logo","large_text":"Lantern Rush"},"party":{"size":[1,4]}}}})");
    const Presence empty{};
    CHECK(activityJson(&empty, 1, 1) ==
          R"({"cmd":"SET_ACTIVITY","nonce":"1","args":{"pid":1,"activity":{}}})");
    CHECK(isReady(R"({"cmd":"DISPATCH","evt":"READY"})"));
    CHECK_FALSE(isReady(R"({"cmd":"DISPATCH","evt":"ERROR"})"));
}

TEST_CASE("Discord: offline while Discord is not running, looking again after the retry interval",
          "[platform][services][discord]") {
    Fixture fixture;
    fixture.discord->running = false;
    CHECK(fixture.services->name() == "discord");

    fixture.services->update();
    fixture.discord->running = true;
    fixture.clock.advance(4s);
    fixture.services->update();
    CHECK(fixture.discord->connections == 0);
    CHECK(fixture.services->status() == ServiceStatus::Offline);

    fixture.clock.advance(1s);
    fixture.services->update();
    CHECK(fixture.discord->connections == 1);
    REQUIRE(fixture.discord->received.size() == 1);
    CHECK(fixture.discord->received[0] ==
          Frame{.opcode = Opcode::Handshake, .json = R"({"v":1,"client_id":"1234"})"});
    CHECK(fixture.services->status() == ServiceStatus::Offline); // until READY
}

TEST_CASE("Discord: READY connects it and sends the presence set before", "[platform][services][discord]") {
    Fixture fixture;
    fixture.services->setPresence({.state = "Menu"});
    fixture.connectReady();

    CHECK(fixture.services->status() == ServiceStatus::Connected);
    CHECK(fixture.events() == std::vector<ServiceEvent>{ServiceStatusChanged{
                                  .service = "discord", .status = ServiceStatus::Connected}});
    REQUIRE(fixture.discord->received.size() == 2);
    CHECK_THAT(fixture.discord->received[1].json, ContainsSubstring(R"("activity":{"state":"Menu"})"));
}

TEST_CASE("Discord: sends the newest presence at most every few seconds, and only when it changed",
          "[platform][services][discord]") {
    Fixture fixture;
    fixture.connectReady();
    REQUIRE(fixture.discord->received.size() == 2); // the handshake and the empty activity

    fixture.services->setPresence({.state = "Level 1"});
    fixture.services->update();
    fixture.services->setPresence({.state = "Level 2"});
    fixture.services->update();
    CHECK(fixture.discord->received.size() == 2);

    fixture.clock.advance(kDiscordPresenceInterval);
    fixture.services->update();
    REQUIRE(fixture.discord->received.size() == 3);
    CHECK_THAT(fixture.discord->received[2].json, ContainsSubstring("Level 2"));

    fixture.clock.advance(kDiscordPresenceInterval);
    fixture.services->setPresence({.state = "Level 2"});
    fixture.services->update();
    CHECK(fixture.discord->received.size() == 3); // the same presence again

    fixture.services->clearPresence();
    fixture.services->update();
    REQUIRE(fixture.discord->received.size() == 4);
    CHECK_THAT(fixture.discord->received[3].json, !ContainsSubstring("activity"));
}

TEST_CASE("Discord: answers a ping, and goes offline when Discord closes or goes away",
          "[platform][services][discord]") {
    Fixture fixture;
    fixture.connectReady();
    static_cast<void>(fixture.events());

    fixture.discord->reply(Opcode::Ping, R"({"x":1})");
    fixture.services->update();
    CHECK(fixture.discord->received.back() == Frame{.opcode = Opcode::Pong, .json = R"({"x":1})"});

    fixture.discord->reply(Opcode::Close, R"({"code":1000})");
    fixture.services->update();
    CHECK(fixture.services->status() == ServiceStatus::Offline);
    CHECK(fixture.events() == std::vector<ServiceEvent>{ServiceStatusChanged{
                                  .service = "discord", .status = ServiceStatus::Offline}});

    fixture.clock.advance(5s);
    fixture.connectReady();
    CHECK(fixture.discord->connections == 2);
    fixture.discord->closed = true;
    fixture.services->update();
    CHECK(fixture.services->status() == ServiceStatus::Offline);
}

TEST_CASE("Discord: only presence does anything", "[platform][services][discord]") {
    Fixture fixture;
    fixture.connectReady();
    fixture.services->unlockAchievement("ACH_WIN");
    fixture.services->setStat("goblins", 3);
    fixture.services->storeStats();

    CHECK_FALSE(fixture.services->isAchievementUnlocked("ACH_WIN").has_value());
    CHECK_FALSE(fixture.services->stat("goblins").has_value());
    CHECK_FALSE(fixture.services->user().has_value());
    CHECK_FALSE(fixture.services->isOverlayActive());
    CHECK(fixture.discord->received.size() == 2);
}
