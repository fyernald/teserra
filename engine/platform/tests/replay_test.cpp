// Replays (#605): the file format round-trips every input event, rejects what is not a replay (every cut of a
// good file, a wrong version, a damaged count) without crashing, still reads version 1, and the recorder and
// player hand frames over in order.

#include <teserra/platform/replay.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <string>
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
        b(4),   b(0),
        b(0),   b(0), // version 4
        b(1),   b(0),
        b(0),   b(0),
        b(0),   b(0),
        b(0),   b(0), // seed
        b(1),   b(0),
        b('g'), // game
        b(1),   b(0),
        b('e'),       // engine
        b(0),   b(0), // no state names
        b(1),   b(0),
        b(0),   b(0), // one frame
        b(1),   b(0),
        b(0),   b(0),
        b(0),   b(0),
        b(0),   b(0), // delta 1 ns
        b(1),   b(0), // one event
        b(2),   b(static_cast<unsigned>(Key::A)),
        b(1),   b(0), // key, A, down, no repeat
        b(0),   b(0), // no state hashes
        b(0),         // no overlay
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

TEST_CASE("Replay: the header and the frames written apart are the file serializeReplay() writes",
          "[platform][replay]") {
    const Replay replay = sampleReplay();
    std::vector<std::byte> bytes =
        serializeReplayHeader(replay.header, static_cast<u32>(replay.frames.size()));
    for (const ReplayFrame& frame : replay.frames) {
        serializeReplayFrame(frame.delta, frame.events, frame.stateHashes, frame.overlayActive, bytes);
    }
    CHECK(bytes == serializeReplay(replay));
}

TEST_CASE("Replay: an open-ended replay reads to the end, and drops a last frame cut short",
          "[platform][replay]") {
    const Replay replay = sampleReplay();
    std::vector<std::byte> bytes = serializeReplayHeader(replay.header, kOpenEndedReplay);
    std::vector<usize> frameEnds;
    for (const ReplayFrame& frame : replay.frames) {
        serializeReplayFrame(frame.delta, frame.events, frame.stateHashes, frame.overlayActive, bytes);
        frameEnds.push_back(bytes.size());
    }
    const Result<Replay> whole = parseReplay(bytes);
    REQUIRE(whole.has_value());
    CHECK(*whole == replay);

    // Every cut after the header keeps the whole frames before it.
    const usize headerSize = serializeReplayHeader(replay.header, kOpenEndedReplay).size();
    for (usize length = headerSize; length < bytes.size(); ++length) {
        CAPTURE(length);
        const Result<Replay> cut = parseReplay(std::span<const std::byte>(bytes).first(length));
        REQUIRE(cut.has_value());
        const auto complete =
            static_cast<usize>(std::ranges::count_if(frameEnds, [&](usize end) { return end <= length; }));
        CHECK(cut->frames.size() == complete);
    }
}

TEST_CASE("Replay: not a replay, another version, extra bytes and a damaged count are refused",
          "[platform][replay]") {
    std::vector<std::byte> bytes = serializeReplay(sampleReplay());

    SECTION("a wrong magic number") {
        bytes[0] = std::byte{'X'};
        CHECK_FALSE(parseReplay(bytes).has_value());
    }
    SECTION("a newer version") {
        bytes[4] = static_cast<std::byte>(kReplayVersion + 1);
        const Result<Replay> parsed = parseReplay(bytes);
        REQUIRE_FALSE(parsed.has_value());
        CHECK(parsed.error().code == ErrorCode::InvalidData);
    }
    SECTION("bytes after the last frame") {
        bytes.push_back(std::byte{0});
        CHECK_FALSE(parseReplay(bytes).has_value());
    }
    SECTION("a frame count that cannot fit") {
        // The count is after the magic (4), version (4), seed (8), the two strings (2 + 12, 2 + 5) and the
        // count of state names (2).
        const usize countAt = 4 + 4 + 8 + 2 + 12 + 2 + 5 + 2;
        bytes[countAt + 3] = std::byte{0x7F};
        CHECK_FALSE(parseReplay(bytes).has_value());
    }
    SECTION("an event of a kind this build does not know") {
        Replay replay;
        replay.frames.push_back(
            {.delta = 1ns, .events = {KeyChanged{.key = Key::A, .down = true, .repeat = false}}});
        std::vector<std::byte> good = serializeReplay(replay);
        // The key event (tag, key, down, repeat) comes before the count of hashes (2 bytes) and the overlay
        // (1).
        good[good.size() - 7] = std::byte{99};
        CHECK_FALSE(parseReplay(good).has_value());
    }
    SECTION("a key that does not exist") {
        Replay replay;
        replay.frames.push_back(
            {.delta = 1ns, .events = {KeyChanged{.key = Key::A, .down = true, .repeat = false}}});
        std::vector<std::byte> good = serializeReplay(replay);
        good[good.size() - 6] = std::byte{250};
        CHECK_FALSE(parseReplay(good).has_value());
    }
}

TEST_CASE("Replay: a frame keeps whether an overlay was open, and version 3 files read without it (#934)",
          "[platform][replay]") {
    ReplayRecorder recorder{{.seed = 1, .game = "g", .engine = "e"}};
    recorder.recordFrame(16ms, {});
    recorder.recordFrame(16ms, {}, true);
    std::vector<std::byte> bytes = serializeReplay(recorder.replay());

    const Result<Replay> parsed = parseReplay(bytes);
    REQUIRE(parsed.has_value());
    CHECK_FALSE(parsed->frames[0].overlayActive);
    CHECK(parsed->frames[1].overlayActive);

    // A version 3 file is the same without the last byte of each frame (length 8, two counts of 2).
    constexpr usize kFrameSize = 8 + 2 + 2 + 1;
    bytes[4] = std::byte{3};
    bytes.erase(bytes.end() - static_cast<std::ptrdiff_t>(kFrameSize) - 1);
    bytes.pop_back();
    const Result<Replay> older = parseReplay(bytes);
    REQUIRE(older.has_value());
    REQUIRE(older->frames.size() == 2);
    CHECK(older->frames[1].delta == 16ms);
    CHECK_FALSE(older->frames[1].overlayActive);
}

TEST_CASE("Replay: version 1 and 2 files still read, without kinds or hashes", "[platform][replay]") {
    const auto b = [](unsigned value) { return static_cast<std::byte>(value); };
    // A frame of 1 ns with a Nintendo controller connected as gamepad 2; version 1 wrote no kind, version 2
    // wrote it after the connection, and neither wrote state names or hashes.
    const auto file = [&](unsigned version) {
        std::vector<std::byte> bytes{
            b('T'), b('R'), b('P'), b('L'), b(version), b(0),   b(0), b(0), // version
            b(1),   b(0),   b(0),   b(0),   b(0),       b(0),   b(0), b(0), // seed
            b(1),   b(0),   b('g'), b(1),   b(0),       b('e'),             // names
            b(1),   b(0),   b(0),   b(0),                                   // one frame
            b(1),   b(0),   b(0),   b(0),   b(0),       b(0),   b(0), b(0), // delta
            b(1),   b(0),                                                   // one event
            b(7),   b(2),   b(0),   b(0),   b(0),       b(1)};              // connection
        if (version == 2) {
            bytes.push_back(b(static_cast<unsigned>(GamepadKind::Nintendo)));
        }
        return bytes;
    };

    const Result<Replay> first = parseReplay(file(1));
    REQUIRE(first.has_value());
    CHECK(first->frames[0].events ==
          std::vector<Event>{GamepadConnectionChanged{.gamepad = 2, .connected = true}});
    CHECK(first->header.stateNames.empty());
    CHECK(first->frames[0].stateHashes.empty());

    const Result<Replay> second = parseReplay(file(2));
    REQUIRE(second.has_value());
    CHECK(second->frames[0].events == std::vector<Event>{GamepadConnectionChanged{
                                          .gamepad = 2, .connected = true, .kind = GamepadKind::Nintendo}});
}

TEST_CASE("Replay: state names and each frame's hashes round trip", "[platform][replay]") {
    ReplayRecorder recorder{{.seed = 3, .game = "g", .engine = "e"}};
    recorder.setStateHashes(std::vector<u64>{9}); // before any frame: nothing to give them to
    recorder.recordFrame(16ms, std::vector<Event>{KeyChanged{.key = Key::Q, .down = true, .repeat = false}});
    recorder.setStateHashes(std::vector<u64>{0x0123456789ABCDEFULL, 42});
    recorder.recordFrame(16ms, {});
    recorder.setStateNames({"Transform", "Random"});

    const Result<Replay> parsed = parseReplay(serializeReplay(recorder.replay()));

    REQUIRE(parsed.has_value());
    CHECK(*parsed == recorder.replay());
    CHECK(parsed->header.stateNames == std::vector<std::string>{"Transform", "Random"});
    CHECK(parsed->frames[0].stateHashes == std::vector<u64>{0x0123456789ABCDEFULL, 42});
    CHECK(parsed->frames[1].stateHashes.empty());
}

TEST_CASE("Replay: a gamepad kind this build does not know is refused", "[platform][replay]") {
    Replay replay;
    replay.frames.push_back(
        {.delta = 1ns, .events = {GamepadConnectionChanged{.gamepad = 0, .connected = true}}});
    std::vector<std::byte> bytes = serializeReplay(replay);
    // The kind is the last byte before the count of hashes (2 bytes).
    bytes[bytes.size() - 3] = static_cast<std::byte>(kGamepadKindCount);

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
