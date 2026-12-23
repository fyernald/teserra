#include <teserra/platform/replay.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <optional>
#include <string_view>
#include <type_traits>
#include <variant>

namespace teserra::platform {

namespace {

constexpr std::array<char, 4> kMagic{'T', 'R', 'P', 'L'};

// The tags of the events a replay keeps, in the file.
enum class Tag : u8 {
    Focus = 1,
    Key,
    MouseButton,
    MouseMoved,
    MouseScrolled,
    Text,
    GamepadConnection,
    GamepadButton,
    GamepadAxis,
};

// Every field is written in little-endian order, one byte at a time, so the file is the same everywhere.
class Writer {
public:
    explicit Writer(std::vector<std::byte>& bytes)
        : m_bytes(bytes) {}

    void u8v(u8 value) { m_bytes.push_back(static_cast<std::byte>(value)); }
    void u16v(u16 value) { integer(value, 2); }
    void u32v(u32 value) { integer(value, 4); }
    void u64v(u64 value) { integer(value, 8); }
    void i64v(i64 value) { integer(static_cast<u64>(value), 8); }
    void f32v(f32 value) { u32v(std::bit_cast<u32>(value)); }
    void boolean(bool value) { u8v(value ? 1 : 0); }
    void bytes(std::string_view text) {
        for (const char c : text) {
            u8v(static_cast<u8>(c));
        }
    }

private:
    void integer(u64 value, usize size) {
        for (usize index = 0; index < size; ++index) {
            u8v(static_cast<u8>(value >> (8 * index)));
        }
    }

    std::vector<std::byte>& m_bytes;
};

// Reads the same fields; every read fails once the bytes run out, and the failure stays.
class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes)
        : m_bytes(bytes) {}

    [[nodiscard]] bool ok() const noexcept { return m_ok; }
    [[nodiscard]] bool atEnd() const noexcept { return m_at == m_bytes.size(); }

    u8 u8v() { return static_cast<u8>(integer(1)); }
    u16 u16v() { return static_cast<u16>(integer(2)); }
    u32 u32v() { return static_cast<u32>(integer(4)); }
    u64 u64v() { return integer(8); }
    i64 i64v() { return static_cast<i64>(integer(8)); }
    f32 f32v() { return std::bit_cast<f32>(u32v()); }
    bool boolean() { return u8v() != 0; }
    std::string text(usize length) {
        std::string result;
        if (!m_ok || m_bytes.size() - m_at < length) {
            m_ok = false;
            return result;
        }
        for (usize index = 0; index < length; ++index) {
            result += static_cast<char>(m_bytes[m_at + index]);
        }
        m_at += length;
        return result;
    }

private:
    u64 integer(usize size) {
        if (!m_ok || m_bytes.size() - m_at < size) {
            m_ok = false;
            return 0;
        }
        u64 value = 0;
        for (usize index = 0; index < size; ++index) {
            value |= static_cast<u64>(std::to_integer<u8>(m_bytes[m_at + index])) << (8 * index);
        }
        m_at += size;
        return value;
    }

    std::span<const std::byte> m_bytes;
    usize m_at = 0;
    bool m_ok = true;
};

void writeEvent(Writer& out, const Event& event) {
    std::visit(
        [&out](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, FocusChanged>) {
                out.u8v(static_cast<u8>(Tag::Focus));
                out.boolean(value.focused);
            } else if constexpr (std::is_same_v<T, KeyChanged>) {
                out.u8v(static_cast<u8>(Tag::Key));
                out.u8v(static_cast<u8>(value.key));
                out.boolean(value.down);
                out.boolean(value.repeat);
            } else if constexpr (std::is_same_v<T, MouseButtonChanged>) {
                out.u8v(static_cast<u8>(Tag::MouseButton));
                out.u8v(static_cast<u8>(value.button));
                out.boolean(value.down);
            } else if constexpr (std::is_same_v<T, MouseMoved>) {
                out.u8v(static_cast<u8>(Tag::MouseMoved));
                out.f32v(value.position.x);
                out.f32v(value.position.y);
            } else if constexpr (std::is_same_v<T, MouseScrolled>) {
                out.u8v(static_cast<u8>(Tag::MouseScrolled));
                out.f32v(value.offset.x);
                out.f32v(value.offset.y);
            } else if constexpr (std::is_same_v<T, TextEntered>) {
                out.u8v(static_cast<u8>(Tag::Text));
                out.u32v(static_cast<u32>(value.codepoint));
            } else if constexpr (std::is_same_v<T, GamepadConnectionChanged>) {
                out.u8v(static_cast<u8>(Tag::GamepadConnection));
                out.u32v(value.gamepad);
                out.boolean(value.connected);
                out.u8v(static_cast<u8>(value.kind));
            } else if constexpr (std::is_same_v<T, GamepadButtonChanged>) {
                out.u8v(static_cast<u8>(Tag::GamepadButton));
                out.u32v(value.gamepad);
                out.u8v(static_cast<u8>(value.button));
                out.boolean(value.down);
            } else if constexpr (std::is_same_v<T, GamepadAxisMoved>) {
                out.u8v(static_cast<u8>(Tag::GamepadAxis));
                out.u32v(value.gamepad);
                out.u8v(static_cast<u8>(value.axis));
                out.f32v(value.value);
            }
            // Other events are never written: serializeReplay() filters them.
        },
        event);
}

// The first version whose gamepad connections carry the gamepad's kind.
constexpr u32 kGamepadKindVersion = 2;
// The first version with state hashes: their names in the header, and a list of hashes after each frame's
// events.
constexpr u32 kStateHashVersion = 3;
// The first version whose frame count may be kOpenEndedReplay.
constexpr u32 kOpenEndedVersion = 3;
// The first version whose frames end with their flags: whether an overlay was open.
constexpr u32 kFrameFlagsVersion = 4;
constexpr u8 kOverlayFlag = 1;

// A count of at most 65535 things, as the file keeps it.
u16 clampedCount(usize count) {
    return static_cast<u16>(std::min<usize>(count, std::numeric_limits<u16>::max()));
}

// Reads one event of a file of `version`; nothing if the tag or a field is not one this build knows.
std::optional<Event> readEvent(Reader& in, u32 version) {
    const auto tag = static_cast<Tag>(in.u8v());
    switch (tag) {
        case Tag::Focus:
            return FocusChanged{.focused = in.boolean()};
        case Tag::Key: {
            const u8 key = in.u8v();
            const bool down = in.boolean();
            const bool repeat = in.boolean();
            if (key >= kKeyCount) {
                return std::nullopt;
            }
            return KeyChanged{.key = static_cast<Key>(key), .down = down, .repeat = repeat};
        }
        case Tag::MouseButton: {
            const u8 button = in.u8v();
            const bool down = in.boolean();
            if (button >= kMouseButtonCount) {
                return std::nullopt;
            }
            return MouseButtonChanged{.button = static_cast<MouseButton>(button), .down = down};
        }
        case Tag::MouseMoved: {
            const f32 x = in.f32v();
            const f32 y = in.f32v();
            return MouseMoved{.position = {x, y}};
        }
        case Tag::MouseScrolled: {
            const f32 x = in.f32v();
            const f32 y = in.f32v();
            return MouseScrolled{.offset = {x, y}};
        }
        case Tag::Text:
            return TextEntered{.codepoint = static_cast<char32_t>(in.u32v())};
        case Tag::GamepadConnection: {
            const u32 gamepad = in.u32v();
            const bool connected = in.boolean();
            const u8 kind = version >= kGamepadKindVersion ? in.u8v() : 0;
            if (gamepad >= kMaxGamepads || kind >= kGamepadKindCount) {
                return std::nullopt;
            }
            return GamepadConnectionChanged{
                .gamepad = gamepad, .connected = connected, .kind = static_cast<GamepadKind>(kind)};
        }
        case Tag::GamepadButton: {
            const u32 gamepad = in.u32v();
            const u8 button = in.u8v();
            const bool down = in.boolean();
            if (gamepad >= kMaxGamepads || button >= kGamepadButtonCount) {
                return std::nullopt;
            }
            return GamepadButtonChanged{
                .gamepad = gamepad, .button = static_cast<GamepadButton>(button), .down = down};
        }
        case Tag::GamepadAxis: {
            const u32 gamepad = in.u32v();
            const u8 axis = in.u8v();
            const f32 value = in.f32v();
            if (gamepad >= kMaxGamepads || axis >= kGamepadAxisCount) {
                return std::nullopt;
            }
            return GamepadAxisMoved{
                .gamepad = gamepad, .axis = static_cast<GamepadAxis>(axis), .value = value};
        }
    }
    return std::nullopt;
}

} // namespace

bool isReplayEvent(const Event& event) noexcept {
    return !std::holds_alternative<WindowResized>(event) &&
           !std::holds_alternative<WindowCloseRequested>(event);
}

std::vector<std::byte> serializeReplayHeader(const ReplayHeader& header, u32 frameCount) {
    std::vector<std::byte> bytes;
    Writer out{bytes};
    out.bytes(std::string_view(kMagic.data(), kMagic.size()));
    out.u32v(kReplayVersion);
    out.u64v(header.seed);
    out.u16v(clampedCount(header.game.size()));
    out.bytes(std::string_view(header.game).substr(0, std::numeric_limits<u16>::max()));
    out.u16v(clampedCount(header.engine.size()));
    out.bytes(std::string_view(header.engine).substr(0, std::numeric_limits<u16>::max()));
    const u16 names = clampedCount(header.stateNames.size());
    out.u16v(names);
    for (u16 index = 0; index < names; ++index) {
        const std::string_view name = header.stateNames[index];
        out.u16v(clampedCount(name.size()));
        out.bytes(name.substr(0, std::numeric_limits<u16>::max()));
    }
    out.u32v(frameCount);
    return bytes;
}

void serializeReplayFrame(std::chrono::nanoseconds delta, std::span<const Event> events,
                          std::span<const u64> stateHashes, bool overlayActive,
                          std::vector<std::byte>& bytes) {
    Writer out{bytes};
    out.i64v(delta.count());
    const u16 kept = clampedCount(static_cast<usize>(std::ranges::count_if(events, isReplayEvent)));
    out.u16v(kept);
    u16 written = 0;
    for (const Event& event : events) {
        if (isReplayEvent(event) && written < kept) {
            writeEvent(out, event);
            ++written;
        }
    }
    const u16 hashes = clampedCount(stateHashes.size());
    out.u16v(hashes);
    for (u16 index = 0; index < hashes; ++index) {
        out.u64v(stateHashes[index]);
    }
    out.u8v(overlayActive ? kOverlayFlag : u8{0});
}

std::vector<std::byte> serializeReplay(const Replay& replay) {
    std::vector<std::byte> bytes =
        serializeReplayHeader(replay.header, static_cast<u32>(replay.frames.size()));
    for (const ReplayFrame& frame : replay.frames) {
        serializeReplayFrame(frame.delta, frame.events, frame.stateHashes, frame.overlayActive, bytes);
    }
    return bytes;
}

Result<Replay> parseReplay(std::span<const std::byte> bytes) {
    Reader in{bytes};
    const std::string magic = in.text(kMagic.size());
    if (!in.ok() || magic != std::string_view(kMagic.data(), kMagic.size())) {
        return fail(ErrorCode::InvalidData, Module::Platform,
                    "Not a replay: the file does not start with TRPL");
    }
    const u32 version = in.u32v();
    if (in.ok() && (version == 0 || version > kReplayVersion)) {
        return fail(ErrorCode::InvalidData, Module::Platform,
                    "Replay version {} is not one this build reads ({})", version, kReplayVersion);
    }
    Replay replay;
    replay.header.seed = in.u64v();
    replay.header.game = in.text(in.u16v());
    replay.header.engine = in.text(in.u16v());
    if (version >= kStateHashVersion) {
        const u16 names = in.u16v();
        for (u16 index = 0; index < names && in.ok(); ++index) {
            replay.header.stateNames.push_back(in.text(in.u16v()));
        }
    }
    const u32 frameCount = in.u32v();
    if (!in.ok()) {
        return fail(ErrorCode::InvalidData, Module::Platform, "The replay's header is cut short");
    }
    const bool openEnded = frameCount == kOpenEndedReplay && version >= kOpenEndedVersion;
    // Each frame takes at least 10 bytes: a count that cannot fit is a damaged file, not a reason to
    // allocate.
    constexpr usize kMinimumFrameBytes = 10;
    if (!openEnded && static_cast<usize>(frameCount) > bytes.size() / kMinimumFrameBytes) {
        return fail(ErrorCode::InvalidData, Module::Platform,
                    "The replay says it has {} frames, more than it can hold", frameCount);
    }
    replay.frames.reserve(openEnded ? 0 : frameCount);
    for (u32 index = 0; openEnded ? !in.atEnd() : index < frameCount; ++index) {
        ReplayFrame frame;
        frame.delta = std::chrono::nanoseconds{in.i64v()};
        const u16 eventCount = in.u16v();
        for (u16 event = 0; event < eventCount && in.ok(); ++event) {
            std::optional<Event> read = readEvent(in, version);
            if (!read && in.ok()) {
                return fail(ErrorCode::InvalidData, Module::Platform,
                            "Frame {} of the replay has an event this build does not know", index);
            }
            if (read) {
                frame.events.push_back(*read);
            }
        }
        if (version >= kStateHashVersion) {
            const u16 hashes = in.u16v();
            for (u16 hash = 0; hash < hashes && in.ok(); ++hash) {
                frame.stateHashes.push_back(in.u64v());
            }
        }
        if (version >= kFrameFlagsVersion) {
            frame.overlayActive = (in.u8v() & kOverlayFlag) != 0;
        }
        if (!in.ok()) {
            if (openEnded) {
                break; // the frame a crash cut short
            }
            return fail(ErrorCode::InvalidData, Module::Platform, "The replay is cut short in frame {}",
                        index);
        }
        replay.frames.push_back(std::move(frame));
    }
    if (!openEnded && !in.atEnd()) {
        return fail(ErrorCode::InvalidData, Module::Platform, "The replay has bytes after its last frame");
    }
    return replay;
}

void ReplayRecorder::recordFrame(std::chrono::nanoseconds delta, std::span<const Event> events,
                                 bool overlayActive) {
    ReplayFrame frame{.delta = delta, .events = {}, .overlayActive = overlayActive};
    for (const Event& event : events) {
        if (isReplayEvent(event)) {
            frame.events.push_back(event);
        }
    }
    m_replay.frames.push_back(std::move(frame));
}

void ReplayRecorder::setStateHashes(std::span<const u64> hashes) {
    if (!m_replay.frames.empty()) {
        m_replay.frames.back().stateHashes.assign(hashes.begin(), hashes.end());
    }
}

} // namespace teserra::platform
