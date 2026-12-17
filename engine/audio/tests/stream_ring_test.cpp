// The ring between the thread that streams a file and the audio thread (ADR-0040): frames come out in the
// order they went in, across the end of the storage, never more than it holds, and two threads can pass a
// long sequence through it without losing or repeating a frame.

#include "stream_ring.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <thread>
#include <vector>

using namespace teserra;
using teserra::audio::detail::StreamRing;

namespace {

// Writes `frames` stereo frames numbered from `first` (left n, right -n) into the ring; returns how many fit.
u32 writeFrames(StreamRing& ring, u32 first, u32 frames) {
    u32 done = 0;
    while (done < frames) {
        const std::span<f32> free = ring.writable();
        if (free.empty()) {
            break;
        }
        const u32 count = std::min(frames - done, static_cast<u32>(free.size() / 2));
        for (u32 index = 0; index < count; ++index) {
            free[usize{index} * 2] = static_cast<f32>(first + done + index);
            free[(usize{index} * 2) + 1] = -static_cast<f32>(first + done + index);
        }
        ring.commit(count);
        done += count;
    }
    return done;
}

} // namespace

TEST_CASE("StreamRing: frames come out in order, across the end of the storage", "[audio][stream]") {
    StreamRing ring(2, 8);
    CHECK(ring.capacity() == 8);
    CHECK(ring.available() == 0);
    CHECK(ring.writable().size() == 16);

    CHECK(writeFrames(ring, 0, 6) == 6);
    std::array<f32, 8> out{};
    CHECK(ring.read(out) == 4);
    CHECK(out == std::array<f32, 8>{0, -0.0F, 1, -1, 2, -2, 3, -3});
    CHECK(ring.available() == 2);

    // Six more: two up to the end of the storage, then four from its start.
    CHECK(ring.writable().size() == 4);
    CHECK(writeFrames(ring, 6, 6) == 6);
    CHECK(ring.available() == 8);
    CHECK(ring.writable().empty());
    std::array<f32, 16> all{};
    CHECK(ring.read(all) == 8);
    for (u32 frame = 0; frame < 8; ++frame) {
        CHECK(all[usize{frame} * 2] == static_cast<f32>(4 + frame));
        CHECK(all[(usize{frame} * 2) + 1] == -static_cast<f32>(4 + frame));
    }
}

TEST_CASE("StreamRing: a full ring takes no more, an empty one gives nothing", "[audio][stream]") {
    StreamRing ring(2, 4);
    std::array<f32, 4> out{};
    CHECK(ring.read(out) == 0);
    CHECK(writeFrames(ring, 0, 5) == 4);
    CHECK(ring.writable().empty());
    CHECK(ring.available() == 4);
    CHECK(ring.read(out) == 2);
    CHECK(ring.writable().size() == 4);
}

TEST_CASE("StreamRing: two threads pass a long sequence without losing a frame", "[audio][stream]") {
    constexpr u32 kFrames = 200'000;
    StreamRing ring(2, 512);
    std::thread writer([&] {
        u32 next = 0;
        while (next < kFrames) {
            next += writeFrames(ring, next, std::min<u32>(97, kFrames - next));
        }
    });
    std::vector<f32> out(usize{2} * 61);
    u32 expected = 0;
    bool inOrder = true;
    while (expected < kFrames) {
        const u32 read = ring.read(out);
        for (u32 frame = 0; frame < read; ++frame) {
            inOrder = inOrder && out[usize{frame} * 2] == static_cast<f32>(expected) &&
                      out[(usize{frame} * 2) + 1] == -static_cast<f32>(expected);
            ++expected;
        }
    }
    writer.join();
    CHECK(inOrder);
    CHECK(ring.available() == 0);
}
