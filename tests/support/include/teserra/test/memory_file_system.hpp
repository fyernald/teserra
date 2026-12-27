#pragma once

// Test helper: a platform::FileSystem in memory, with a chosen executable directory. Header-only, because
// only tests that link teserra_platform can use it: #include <teserra/test/memory_file_system.hpp>.
//
//   test::MemoryFileSystem files{"/game"};
//   files.addFile("/game/assets/hero.png", bytes);   // its parent directories exist from now on
//   files.addDirectory("/game/mods");

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/platform/file_system.hpp>

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace teserra::test {

class MemoryFileSystem final : public platform::FileSystem {
public:
    explicit MemoryFileSystem(std::string executableDirectory = "/game")
        : m_executableDirectory(std::move(executableDirectory)) {
        addDirectory(m_executableDirectory);
    }

    /// Adds or replaces the file at `path` (exactly as given), and makes its parent directories exist. Each
    /// write gives the file a later stamp().
    void addFile(std::string path, std::vector<std::byte> bytes) {
        addParents(path);
        m_stamps.insert_or_assign(path, ++m_writes);
        m_files.insert_or_assign(std::move(path), std::move(bytes));
    }

    /// Adds the file at `path` with `text` as its bytes.
    void addTextFile(std::string path, std::string_view text) {
        std::vector<std::byte> bytes(text.size());
        for (std::size_t index = 0; index < text.size(); ++index) {
            bytes[index] = static_cast<std::byte>(text[index]);
        }
        addFile(std::move(path), std::move(bytes));
    }

    /// Makes `path` and its parents exist as directories.
    void addDirectory(const std::string& path) {
        addParents(path);
        m_directories.insert(path);
    }

    /// Paths readFile() was called with, in order.
    [[nodiscard]] const std::vector<std::string>& reads() const noexcept { return m_reads; }

    /// A copy of reads(), for a test that looks while a loading thread still reads.
    [[nodiscard]] std::vector<std::string> readsSoFar() const {
        const std::lock_guard lock(m_readsMutex);
        return m_reads;
    }

    [[nodiscard]] Result<std::vector<std::byte>> readFile(std::string_view path) override {
        {
            const std::lock_guard lock(m_readsMutex); // a loading thread reads too
            m_reads.emplace_back(path);
        }
        const auto found = m_files.find(path);
        if (found == m_files.end()) {
            return fail(ErrorCode::NotFound, Module::Platform, "File '{}' not found", path);
        }
        return found->second;
    }

    /// A reader over a copy of the file's bytes: later writes to the file do not change what it reads.
    [[nodiscard]] Result<std::unique_ptr<platform::FileReader>> openRead(std::string_view path) override {
        const auto found = m_files.find(path);
        if (found == m_files.end()) {
            return fail(ErrorCode::NotFound, Module::Platform, "File '{}' not found", path);
        }
        return std::make_unique<Reader>(found->second, std::string(path));
    }

    [[nodiscard]] Result<void> writeFile(std::string_view path, std::span<const std::byte> bytes) override {
        addFile(std::string(path), {bytes.begin(), bytes.end()});
        return {};
    }

    [[nodiscard]] Result<void> removeFile(std::string_view path) override {
        const auto found = m_files.find(path);
        if (found == m_files.end()) {
            return fail(ErrorCode::NotFound, Module::Platform, "File '{}' not found", path);
        }
        m_stamps.erase(m_stamps.find(path));
        m_files.erase(found);
        return {};
    }

    [[nodiscard]] bool exists(std::string_view path) override {
        return m_files.contains(path) || m_directories.contains(path);
    }

    /// The file's size, and the number of the write that made it as the time.
    [[nodiscard]] Result<platform::FileStamp> stamp(std::string_view path) override {
        const auto found = m_files.find(path);
        if (found == m_files.end()) {
            return fail(ErrorCode::NotFound, Module::Platform, "File '{}' not found", path);
        }
        return platform::FileStamp{.modified = m_stamps.find(path)->second, .size = found->second.size()};
    }

    /// The files and directories directly under `path`, directories first, each sorted by name.
    [[nodiscard]] Result<std::vector<platform::DirectoryEntry>>
    listDirectory(std::string_view path) override {
        if (!m_directories.contains(path)) {
            return fail(ErrorCode::NotFound, Module::Platform, "Directory '{}' not found", path);
        }
        const std::string prefix = std::string(path) + "/";
        // The direct children of `path` among `paths`: past the prefix, with no other '/'.
        const auto children = [&](const auto& paths, auto&& add) {
            for (auto found = paths.lower_bound(prefix); found != paths.end(); ++found) {
                const std::string_view name = keyOf(*found);
                if (!name.starts_with(prefix)) {
                    break;
                }
                const std::string_view rest = name.substr(prefix.size());
                if (!rest.empty() && rest.find('/') == std::string_view::npos) {
                    add(rest, *found);
                }
            }
        };
        std::vector<platform::DirectoryEntry> entries;
        children(m_directories, [&](std::string_view name, const std::string&) {
            entries.push_back({.name = std::string(name), .directory = true});
        });
        children(m_files, [&](std::string_view name, const auto& file) {
            entries.push_back(
                {.name = std::string(name),
                 .stamp = {.modified = m_stamps.find(file.first)->second, .size = file.second.size()}});
        });
        return entries;
    }

    [[nodiscard]] Result<std::string> executableDirectory() override { return m_executableDirectory; }

    [[nodiscard]] Result<std::string> userDataDirectory(std::string_view appName) override {
        std::string directory = "/user/" + std::string(appName);
        addDirectory(directory);
        return directory;
    }

private:
    class Reader final : public platform::FileReader {
    public:
        Reader(std::vector<std::byte> bytes, std::string path)
            : m_bytes(std::move(bytes)), m_path(std::move(path)) {}

        [[nodiscard]] u64 size() const noexcept override { return m_bytes.size(); }

        [[nodiscard]] Result<void> read(u64 offset, std::span<std::byte> bytes) override {
            if (offset > m_bytes.size() || bytes.size() > m_bytes.size() - offset) {
                return fail(ErrorCode::InvalidArgument, Module::Platform,
                            "Cannot read {} bytes at offset {} of '{}': it has {} bytes", bytes.size(),
                            offset, m_path, m_bytes.size());
            }
            const auto first = m_bytes.begin() + static_cast<std::ptrdiff_t>(offset);
            std::copy(first, first + static_cast<std::ptrdiff_t>(bytes.size()), bytes.begin());
            return {};
        }

    private:
        std::vector<std::byte> m_bytes;
        std::string m_path;
    };

    static std::string_view keyOf(const std::string& path) noexcept { return path; }
    template <typename Value>
    static std::string_view keyOf(const std::pair<const std::string, Value>& file) noexcept {
        return file.first;
    }

    void addParents(const std::string& path) {
        for (std::size_t slash = path.find('/', 1); slash != std::string::npos;
             slash = path.find('/', slash + 1)) {
            m_directories.insert(path.substr(0, slash));
        }
    }

    std::string m_executableDirectory;
    mutable std::mutex m_readsMutex;
    std::map<std::string, std::vector<std::byte>, std::less<>> m_files;
    std::set<std::string, std::less<>> m_directories;
    std::map<std::string, i64, std::less<>> m_stamps;
    i64 m_writes = 0;
    std::vector<std::string> m_reads;
};

} // namespace teserra::test
