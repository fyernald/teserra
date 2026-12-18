#pragma once
// A ring of decoded frames between two threads (ADR-0040): the thread that streams a file from disk writes
// it, and the audio thread reads it. One writer and one reader, without locks: each side moves only its own
// counter, and reads the other's with acquire to see the samples behind it.

#include <teserra/core/assert.hpp>
#include <teserra/core/types.hpp>

#include <algorithm>
#include <atomic>
#include <memory>
#include <span>

namespace teserra::audio::detail {

/// Interleaved `f32` frames of a fixed number of channels, written by one thread and read by another. The
/// storage is allocated once, by the constructor.
class StreamRing {
public:
    /// A ring of `capacityFrames` frames of `channels` samples each; both greater than 0.
    StreamRing(u32 channels, u32 capacityFrames)
        // NOLINTNEXTLINE(modernize-avoid-c-arrays): a buffer of a size fixed at run time, never resized
        : m_samples(std::make_unique<f32[]>(static_cast<usize>(channels) * capacityFrames)),
          m_channels(channels),
          m_capacity(capacityFrames) {
        TESERRA_ASSERT(channels > 0 && capacityFrames > 0, "a ring holds at least one frame of one channel");
    }

    /// Frames the ring holds.
    [[nodiscard]] u32 capacity() const noexcept { return m_capacity; }
    /// Samples per frame.
    [[nodiscard]] u32 channels() const noexcept { return m_channels; }

    // The writer's side.

    /// Where the writer can put frames now: the free frames up to the end of the storage, so the span is
    /// contiguous; empty when the ring is full. Write whole frames, then commit() them.
    [[nodiscard]] std::span<f32> writable() noexcept {
        const u64 written = m_written.load(std::memory_order_relaxed);
        const u64 read = m_read.load(std::memory_order_acquire);
        const u32 free = m_capacity - static_cast<u32>(written - read);
        const u32 start = static_cast<u32>(written % m_capacity);
        const u32 frames = std::min(free, m_capacity - start);
        return {m_samples.get() + (static_cast<usize>(start) * m_channels),
                static_cast<usize>(frames) * m_channels};
    }

    /// Makes `frames` frames written into writable() readable.
    void commit(u32 frames) noexcept {
        const u64 written = m_written.load(std::memory_order_relaxed);
        TESERRA_ASSERT(frames <=
                           m_capacity - static_cast<u32>(written - m_read.load(std::memory_order_acquire)),
                       "{} frames do not fit in the ring", frames);
        m_written.store(written + frames, std::memory_order_release);
    }

    // The reader's side.

    /// Frames ready to read.
    [[nodiscard]] u32 available() const noexcept {
        return static_cast<u32>(m_written.load(std::memory_order_acquire) -
                                m_read.load(std::memory_order_relaxed));
    }

    /// Copies up to `out.size() / channels()` frames into `out`, which holds whole frames (asserted), and
    /// frees them; returns how many it copied.
    u32 read(std::span<f32> out) noexcept {
        TESERRA_ASSERT(out.size() % m_channels == 0, "{} samples are not whole frames of {} channels",
                       out.size(), m_channels);
        const u64 read = m_read.load(std::memory_order_relaxed);
        const u64 written = m_written.load(std::memory_order_acquire);
        const u32 wanted =
            std::min(static_cast<u32>(written - read), static_cast<u32>(out.size() / m_channels));
        if (wanted == 0) {
            return 0;
        }
        u32 copied = 0;
        while (copied < wanted) {
            const u32 start = static_cast<u32>((read + copied) % m_capacity);
            const u32 frames = std::min(wanted - copied, m_capacity - start);
            const f32* from = m_samples.get() + (static_cast<usize>(start) * m_channels);
            std::copy(from, from + (static_cast<usize>(frames) * m_channels),
                      out.begin() + static_cast<std::ptrdiff_t>(static_cast<usize>(copied) * m_channels));
            copied += frames;
        }
        m_read.store(read + copied, std::memory_order_release);
        return copied;
    }

private:
    std::unique_ptr<f32[]> m_samples; // NOLINT(modernize-avoid-c-arrays)
    u32 m_channels;
    u32 m_capacity;
    // Frames written and read since the start; their difference is what the ring holds. 64 bits never wrap.
    std::atomic<u64> m_written{0};
    std::atomic<u64> m_read{0};
};

} // namespace teserra::audio::detail
