#pragma once

// Storage that backends use to implement GPU timings (<teserra/rhi/gpu_timing.hpp>): GpuTimingFrame records
// the debug groups of one frame slot with the backend's begin and end tokens (query IDs, or timestamps), and
// GpuTimingResults keeps finished timings until Device::readGpuTimings(). Both allocate in their constructors
// only.

#include <teserra/core/types.hpp>
#include <teserra/rhi/device.hpp>
#include <teserra/rhi/gpu_timing.hpp>

#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

namespace teserra::rhi::backend {

/// The debug groups timed in one frame, in the order they were opened, with their names copied.
class GpuTimingFrame {
public:
    /// The bytes of text that the names of a frame's groups can take together.
    static constexpr usize kNameBytes = 8192;
    /// How deep groups nest; a group opened deeper is not timed.
    static constexpr usize kMaxDepth = 16;

    /// One timed debug group.
    struct Group {
        /// Where the group's name starts in the frame's copied names.
        u32 nameOffset = 0;
        /// The length of the name in characters.
        u16 nameLength = 0;
        /// How many groups were open when it opened: 0 for an outermost group.
        u16 depth = 0;
        /// The backend's token (a query ID or a timestamp) of the start.
        u64 begin = 0; // the backend's tokens
        /// The backend's token of the end; meaningful once `closed`.
        u64 end = 0;
        /// Whether the group was ended.
        bool closed = false;
    };

    GpuTimingFrame() {
        m_groups.reserve(Device::kMaxGpuTimingsPerFrame);
        m_names.resize(kNameBytes);
    }

    /// Forgets the groups; `frame` is the frame number recorded next, `offsetNs` what converts the backend's
    /// clock to the CPU's steady clock for this frame.
    void reset(u64 frame, i64 offsetNs) noexcept {
        m_groups.clear();
        m_nameUsed = 0;
        m_openCount = 0;
        m_skipped = 0;
        m_frame = frame;
        m_offsetNs = offsetNs;
    }

    /// Whether a group opened now would be timed (room left, not too deep); a group that is not is skipped by
    /// the matching end() too.
    [[nodiscard]] bool canBegin(std::string_view name) const noexcept {
        return m_skipped == 0 && m_groups.size() < m_groups.capacity() && m_openCount < kMaxDepth &&
               m_nameUsed + name.size() <= m_names.size();
    }

    /// Opens a group with the backend's token; returns false (and skips the group) if canBegin() is false.
    // push_back stays within the capacity reserved by the constructor (checked first), so it never throws.
    // NOLINTNEXTLINE(bugprone-exception-escape)
    bool begin(std::string_view name, u64 token) noexcept {
        if (!canBegin(name)) {
            ++m_skipped;
            return false;
        }
        std::copy(name.begin(), name.end(), m_names.begin() + static_cast<std::ptrdiff_t>(m_nameUsed));
        m_open[m_openCount] = static_cast<u32>(m_groups.size());
        m_groups.push_back(Group{.nameOffset = static_cast<u32>(m_nameUsed),
                                 .nameLength = static_cast<u16>(name.size()),
                                 .depth = static_cast<u16>(m_openCount),
                                 .begin = token});
        m_nameUsed += name.size();
        ++m_openCount;
        return true;
    }

    /// Whether the group the next end() closes is timed (otherwise it was skipped).
    [[nodiscard]] bool endIsTimed() const noexcept { return m_skipped == 0 && m_openCount > 0; }
    /// The index in groups() of the group the next end() closes; only when endIsTimed().
    [[nodiscard]] usize closingGroup() const noexcept { return m_open[m_openCount - 1]; }

    /// Closes the innermost group with the backend's token.
    void end(u64 token) noexcept {
        if (m_skipped > 0) {
            --m_skipped;
            return;
        }
        if (m_openCount == 0) {
            return;
        }
        Group& group = m_groups[m_open[--m_openCount]];
        group.end = token;
        group.closed = true;
    }

    /// The groups of the frame, in the order they were opened.
    [[nodiscard]] const std::vector<Group>& groups() const noexcept { return m_groups; }
    /// The name of `group`, which stays valid until the next reset().
    [[nodiscard]] std::string_view name(const Group& group) const noexcept {
        return {m_names.data() + group.nameOffset, group.nameLength};
    }
    /// The frame number the groups belong to.
    [[nodiscard]] u64 frame() const noexcept { return m_frame; }
    /// What converts the backend's clock to the CPU's steady clock for this frame, in nanoseconds.
    [[nodiscard]] i64 offsetNs() const noexcept { return m_offsetNs; }

private:
    std::vector<Group> m_groups;
    std::vector<char> m_names;
    usize m_nameUsed = 0;
    std::array<u32, kMaxDepth> m_open{};
    usize m_openCount = 0;
    usize m_skipped = 0;
    u64 m_frame = 0;
    i64 m_offsetNs = 0;
};

/// Finished timings waiting for Device::readGpuTimings(); a few frames' worth, the oldest dropped when full.
class GpuTimingResults {
public:
    /// How many timings the results hold.
    static constexpr usize kCapacity = Device::kMaxGpuTimingsPerFrame * 4;
    /// The bytes of text that the names of the timings can take together.
    static constexpr usize kNameBytes = 32768;

    GpuTimingResults() {
        m_entries.reserve(kCapacity);
        m_names.resize(kNameBytes);
    }

    /// Adds a timing; dropped if the storage is full (nobody reads the results).
    // push_back stays within the capacity reserved by the constructor (checked first), so it never throws.
    // NOLINTNEXTLINE(bugprone-exception-escape)
    void add(std::string_view name, u64 startNs, u64 endNs, u16 depth, u64 frame) noexcept {
        if (m_entries.size() == m_entries.capacity() || m_nameUsed + name.size() > m_names.size()) {
            return;
        }
        std::copy(name.begin(), name.end(), m_names.begin() + static_cast<std::ptrdiff_t>(m_nameUsed));
        m_entries.push_back(Entry{.nameOffset = static_cast<u32>(m_nameUsed),
                                  .nameLength = static_cast<u16>(name.size()),
                                  .depth = depth,
                                  .startNs = startNs,
                                  .endNs = endNs,
                                  .frame = frame});
        m_nameUsed += name.size();
    }

    /// Hands every stored timing to `visit` and forgets them.
    void read(GpuTimingVisitor visit, void* context) {
        for (const Entry& entry : m_entries) {
            visit(context,
                  GpuTiming{.name = std::string_view(m_names.data() + entry.nameOffset, entry.nameLength),
                            .startNs = entry.startNs,
                            .endNs = entry.endNs,
                            .depth = entry.depth,
                            .frame = entry.frame});
        }
        clear();
    }

    /// Forgets every timing.
    void clear() noexcept {
        m_entries.clear();
        m_nameUsed = 0;
    }

    /// How many timings wait to be read.
    [[nodiscard]] usize size() const noexcept { return m_entries.size(); }

private:
    struct Entry {
        u32 nameOffset = 0;
        u16 nameLength = 0;
        u16 depth = 0;
        u64 startNs = 0;
        u64 endNs = 0;
        u64 frame = 0;
    };

    std::vector<Entry> m_entries;
    std::vector<char> m_names;
    usize m_nameUsed = 0;
};

} // namespace teserra::rhi::backend
