#pragma once

// A platform without a window system for App tests: time comes from a ManualClock that advances by a
// scripted frame time on every pollEvents(), and events are scripted per poll. waitEvents() counts as a
// poll too; when that poll has no scripted events, it advances the clock by the whole timeout, as if
// nothing arrived. A poll can also script live resizes: the window resized from inside the poll, as when
// a border is dragged on Windows, running the live-resize handler (Platform::setLiveResizeHandler()).

#include <teserra/platform/clock.hpp>
#include <teserra/platform/file_system.hpp>
#include <teserra/platform/platform.hpp>
#include <teserra/platform/window.hpp>

#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace teserra::test {

/// Records lifetime events of headless platforms and windows, in order.
using Journal = std::vector<std::string>;

class HeadlessWindow final : public platform::Window {
public:
    HeadlessWindow(platform::WindowDesc desc, Journal* journal, std::string* clipboard = nullptr)
        : m_desc(std::move(desc)), m_journal(journal), m_clipboard(clipboard) {}
    // The journal may allocate; running out of memory in a test ends the run anyway.
    ~HeadlessWindow() override { record(m_journal, "window destroyed"); } // NOLINT(bugprone-exception-escape)

    HeadlessWindow(const HeadlessWindow&) = delete;
    HeadlessWindow& operator=(const HeadlessWindow&) = delete;
    HeadlessWindow(HeadlessWindow&&) = delete;
    HeadlessWindow& operator=(HeadlessWindow&&) = delete;

    [[nodiscard]] UVec2 windowSize() const override { return m_desc.size; }
    [[nodiscard]] UVec2 framebufferSize() const override { return m_desc.size; }
    [[nodiscard]] Vec2 contentScale() const override { return Vec2{1.0F}; }
    void setSize(UVec2 size) override { m_desc.size = size; }
    void setTitle(std::string_view title) override { m_desc.title = title; }
    [[nodiscard]] bool shouldClose() const override { return false; }
    [[nodiscard]] bool isFocused() const override { return true; }
    [[nodiscard]] platform::NativeWindowHandle nativeHandle() const override { return {}; }
    [[nodiscard]] platform::OpenGlContext* openGlContext() override { return nullptr; }
    [[nodiscard]] std::string clipboardText() const override {
        return m_clipboard != nullptr ? *m_clipboard : std::string{};
    }
    void setClipboardText(std::string_view text) override {
        if (m_clipboard != nullptr) {
            *m_clipboard = std::string(text);
        }
    }

    static void record(Journal* journal, std::string entry) {
        if (journal != nullptr) {
            journal->push_back(std::move(entry));
        }
    }

private:
    platform::WindowDesc m_desc;
    Journal* m_journal;
    std::string* m_clipboard;
};

class HeadlessPlatform final : public platform::Platform {
public:
    explicit HeadlessPlatform(Journal* journal = nullptr)
        : m_journal(journal) {}
    // NOLINTNEXTLINE(bugprone-exception-escape): see ~HeadlessWindow
    ~HeadlessPlatform() override { HeadlessWindow::record(m_journal, "platform destroyed"); }

    /// Every poll advances the clock by the next frame time; the last one repeats.
    void setFrameTimes(std::vector<std::chrono::nanoseconds> frameTimes) {
        m_frameTimes = std::move(frameTimes);
    }

    /// Replaces the native file system, e.g. with a test::MemoryFileSystem, and returns it.
    template <typename T>
    T& useFileSystem(std::unique_ptr<T> fileSystem) {
        T& used = *fileSystem;
        m_fileSystem = std::move(fileSystem);
        return used;
    }

    /// The text on this platform's pretend clipboard, for tests that copy and paste.
    [[nodiscard]] std::string& clipboard() noexcept { return m_clipboard; }

    /// Delivers `event` from the `poll`-th pollEvents() call, counting from 1 (the first frame).
    void queueEvent(u64 poll, const platform::Event& event) { m_scriptedEvents[poll].push_back(event); }

    /// During the `poll`-th poll, after its queued events and live resizes before this one: queues a
    /// WindowResized to `size`, runs the live-resize handler, then queues `after`.
    void queueLiveResize(u64 poll, UVec2 size, std::vector<platform::Event> after = {}) {
        m_liveResizes[poll].push_back({.size = size, .after = std::move(after)});
    }

    /// Whether a live-resize handler is set.
    [[nodiscard]] bool hasLiveResizeHandler() const { return static_cast<bool>(liveResizeHandler()); }

    [[nodiscard]] Result<std::unique_ptr<platform::Window>>
    createWindow(const platform::WindowDesc& desc) override {
        m_lastWindowDesc = desc;
        return std::make_unique<HeadlessWindow>(desc, m_journal, &m_clipboard);
    }

    void pollEvents(platform::EventQueue& queue) override {
        const usize index = m_polls < m_frameTimes.size() ? m_polls : m_frameTimes.size() - 1;
        m_clock.advance(m_frameTimes[index]);
        ++m_polls;
        if (const auto events = m_scriptedEvents.find(m_polls); events != m_scriptedEvents.end()) {
            for (const platform::Event& event : events->second) {
                queue.push(event);
            }
        }
        if (const auto resizes = m_liveResizes.find(m_polls); resizes != m_liveResizes.end()) {
            for (const LiveResize& resize : resizes->second) {
                queue.push(
                    platform::WindowResized{.windowSize = resize.size, .framebufferSize = resize.size});
                if (liveResizeHandler()) {
                    liveResizeHandler()();
                }
                for (const platform::Event& event : resize.after) {
                    queue.push(event);
                }
            }
        }
    }

    void waitEvents(platform::EventQueue& queue, std::chrono::nanoseconds timeout) override {
        ++m_waits;
        if (!m_scriptedEvents.contains(m_polls + 1)) {
            m_clock.advance(timeout);
        }
        pollEvents(queue);
    }

    [[nodiscard]] const platform::Clock& clock() const noexcept override { return m_clock; }
    [[nodiscard]] platform::FileSystem& fileSystem() noexcept override { return *m_fileSystem; }

    [[nodiscard]] u64 polls() const noexcept { return m_polls; }
    /// How many of the polls were waitEvents() calls.
    [[nodiscard]] u64 waits() const noexcept { return m_waits; }
    [[nodiscard]] const platform::WindowDesc& lastWindowDesc() const noexcept { return m_lastWindowDesc; }

private:
    struct LiveResize {
        UVec2 size;
        std::vector<platform::Event> after;
    };

    Journal* m_journal;
    platform::ManualClock m_clock;
    std::unique_ptr<platform::FileSystem> m_fileSystem = std::make_unique<platform::NativeFileSystem>();
    std::vector<std::chrono::nanoseconds> m_frameTimes{std::chrono::milliseconds{16}};
    std::map<u64, std::vector<platform::Event>> m_scriptedEvents;
    std::string m_clipboard;
    std::map<u64, std::vector<LiveResize>> m_liveResizes;
    platform::WindowDesc m_lastWindowDesc;
    u64 m_polls = 0;
    u64 m_waits = 0;
};

} // namespace teserra::test
