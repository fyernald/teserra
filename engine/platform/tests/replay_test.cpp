// Replays (#605): the file format round-trips every input event, rejects what is not a replay (every cut of a
// good file, a wrong version, a damaged count) without crashing, still reads version 1, and the recorder and
// player hand frames over in order.

#include <teserra/platform/replay.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <vector>

using namespace teserra;
using namespace teserra::platform;
using namespace std::chrono_literals;

namespace {

// One frame with each kind of event a replay keeps.
Replay sampleReplay() {
    Replay replay;
    replay.header = {.seed = 0x1122334455667788ULL, .game = "Lantern Rush", .engine = "0.3.5"};
    replay.frames.push_back(
        {.delta = 16'666'667ns,
         .events = {
             FocusChanged{.focused = true}, KeyChanged{.key = Key::Space, .down = true, .repeat = false},
             KeyChanged{.key = Key::W, .down = true, .repeat = true},
             MouseButtonChanged{.button = MouseButton::Right, .down = true},
             MouseMoved{.position = {640.5F, -3.25F}}, MouseScrolled{.offset = {0.0F, -2.0F}},
             TextEntered{.codepoint = U'ç'},
             GamepadConnectionChanged{.gamepad = 1, .connected = true, .kind = GamepadKind::PlayStation},
             GamepadButtonChanged{.gamepad = 1, .button = GamepadButton::DpadLeft, .down = true},
             GamepadAxisMoved{.gamepad = 1, .axis = GamepadAxis::LeftY, .value = -0.75F}}});
    replay.frames.push_back({.delta = 8'000'000ns, .events = {}});
    replay.frames.push_back(
        {.delta = 33'000'000ns, .events = {KeyChanged{.key = Key::Space, .down = false, .repeat = false}}});
    return replay;
}

} // namespace

TEST_CASE("Replay: every kind of input event survives a round trip", "[platform][replay]") {
    const Replay replay = sampleReplay();

    const Result<Replay> parsed = parseReplay(serializeReplay(replay));

    REQUIRE(parsed.has_value());
    CHECK(*parsed == replay);
    CHECK(parsed->header.seed == 0x1122334455667788ULL);
    CHECK(parsed->frames[0].events.size() == 10);
    CHECK(parsed->frames[1].events.empty());
}

TEST_CASE("Replay: the bytes are the same everywhere, little-endian after TRPL and the version",
          "[platform][replay]") {
    Replay replay;
    replay.header = {.seed = 1, .game = "g", .engine = "e"};
    replay.frames.push_back(
        {.delta = 1ns, .events = {KeyChanged{.key = Key::A, .down = true, .repeat = false}}});

    const std::vector<std::byte> bytes = serializeReplay(replay);

    const auto b = [](unsigned value) { return static_cast<std::byte>(value); };
    const std::vector<std::byte> expected{
        b('T'), b('R'),
        b('P'), b('L'), // magic
        b(2),   b(0),
        b(0),   b(0), // version 2
        b(1),   b(0),
        b(0),   b(0),
        b(0),   b(0),
        b(0),   b(0), // seed
        b(1),   b(0),
        b('g'), // game
        b(1),   b(0),
        b('e'), // engine
        b(1),   b(0),
        b(0),   b(0), // one frame
        b(1),   b(0),
        b(0),   b(0),
        b(0),   b(0),
        b(0),   b(0), // delta 1 ns
        b(1),   b(0), // one event
        b(2),   b(static_cast<unsigned>(Key::A)),
        b(1),   b(0), // key, A, down, no repeat
    };
    CHECK(bytes == expected);
}

TEST_CASE("Replay: events of the window are not part of a replay", "[platform][replay]") {
    ReplayRecorder recorder{{.seed = 3, .game = "g", .engine = "e"}};
    const std::vector<Event> events{
        WindowResized{.windowSize = {1280U, 720U}, .framebufferSize = {1280U, 720U}},
        KeyChanged{.key = Key::Q, .down = true, .repeat = false}, WindowCloseRequested{}};

    recorder.recordFrame(16ms, events);

    REQUIRE(recorder.frameCount() == 1);
    CHECK(recorder.replay().frames[0].delta == 16ms);
    CHECK(recorder.replay().frames[0].events ==
          std::vector<Event>{KeyChanged{.key = Key::Q, .down = true, .repeat = false}});
    CHECK_FALSE(isReplayEvent(events[0]));
    CHECK(isReplayEvent(events[1]));
    CHECK_FALSE(isReplayEvent(events[2]));

    // Serializing a replay that holds one anyway leaves it out.
    Replay replay = recorder.replay();
    replay.frames[0].events.emplace_back(WindowCloseRequested{});
    const Result<Replay> parsed = parseReplay(serializeReplay(replay));
    REQUIRE(parsed.has_value());
    CHECK(parsed->frames[0].events.size() == 1);
}

TEST_CASE("Replay: every cut of a replay file is refused and none crashes", "[platform][replay]") {
    const std::vector<std::byte> bytes = serializeReplay(sampleReplay());

    for (usize length = 0; length < bytes.size(); ++length) {
        CAPTURE(length);
        const Result<Replay> parsed = parseReplay(std::span<const std::byte>(bytes).first(length));
        REQUIRE_FALSE(parsed.has_value());
        CHECK(parsed.error().code == ErrorCode::InvalidData);
    }
    CHECK(parseReplay(bytes).has_value());
}

TEST_CASE("Replay: not a replay, another version, extra bytes and a damaged count are refused",
          "[platform][replay]") {
    std::vector<std::byte> bytes = serializeReplay(sampleReplay());

    SECTION("a wrong magic number") {
        bytes[0] = std::byte{'X'};
        CHECK_FALSE(parseReplay(bytes).has_value());
    }
    SECTION("a newer version") {
        bytes[4] = std::byte{3};
        const Result<Replay> parsed = parseReplay(bytes);
        REQUIRE_FALSE(parsed.has_value());
        CHECK(parsed.error().code == ErrorCode::InvalidData);
    }
    SECTION("bytes after the last frame") {
        bytes.push_back(std::byte{0});
        CHECK_FALSE(parseReplay(bytes).has_value());
    }
    SECTION("a frame count that cannot fit") {
        // The count is after the magic (4), version (4), seed (8) and the two strings (2 + 12, 2 + 5).
        const usize countAt = 4 + 4 + 8 + 2 + 12 + 2 + 5;
        bytes[countAt + 3] = std::byte{0x7F};
        CHECK_FALSE(parseReplay(bytes).has_value());
    }
    SECTION("an event of a kind this build does not know") {
        Replay replay;
        replay.frames.push_back(
            {.delta = 1ns, .events = {KeyChanged{.key = Key::A, .down = true, .repeat = false}}});
        std::vector<std::byte> good = serializeReplay(replay);
        // The event's tag is the third byte from the end of the key event (tag, key, down, repeat).
        good[good.size() - 4] = std::byte{99};
        CHECK_FALSE(parseReplay(good).has_value());
    }
    SECTION("a key that does not exist") {
        Replay replay;
        replay.frames.push_back(
            {.delta = 1ns, .events = {KeyChanged{.key = Key::A, .down = true, .repeat = false}}});
        std::vector<std::byte> good = serializeReplay(replay);
        good[good.size() - 3] = std::byte{250};
        CHECK_FALSE(parseReplay(good).has_value());
    }
}

TEST_CASE("Replay: a version 1 file still reads, its gamepads with no kind", "[platform][replay]") {
    Replay replay;
    replay.header = {.seed = 1, .game = "g", .engine = "e"};
    replay.frames.push_back({.delta = 1ns,
                             .events = {GamepadConnectionChanged{
                                 .gamepad = 2, .connected = true, .kind = GamepadKind::Nintendo}}});
    std::vector<std::byte> bytes = serializeReplay(replay);
    // Version 1 wrote the connection without the kind, its last byte.
    bytes[4] = std::byte{1};
    bytes.pop_back();

    const Result<Replay> parsed = parseReplay(bytes);

    REQUIRE(parsed.has_value());
    CHECK(parsed->frames[0].events ==
          std::vector<Event>{GamepadConnectionChanged{.gamepad = 2, .connected = true}});
}

TEST_CASE("Replay: a gamepad kind this build does not know is refused", "[platform][replay]") {
    Replay replay;
    replay.frames.push_back(
        {.delta = 1ns, .events = {GamepadConnectionChanged{.gamepad = 0, .connected = true}}});
    std::vector<std::byte> bytes = serializeReplay(replay);
    bytes.back() = static_cast<std::byte>(kGamepadKindCount);

    CHECK_FALSE(parseReplay(bytes).has_value());
}

TEST_CASE("Replay: the player hands the frames over in order and then stops", "[platform][replay]") {
    ReplayPlayer player{sampleReplay()};

    CHECK(player.frameCount() == 3);
    CHECK(player.header().game == "Lantern Rush");
    CHECK_FALSE(player.finished());
    const ReplayFrame* first = player.next();
    REQUIRE(first != nullptr);
    CHECK(first->delta == 16'666'667ns);
    CHECK(player.position() == 1);
    CHECK(player.next()->events.empty());
    CHECK(player.next()->delta == 33'000'000ns);
    CHECK(player.finished());
    CHECK(player.next() == nullptr);
    CHECK(player.position() == 3);
}
