#include "pack_commands.hpp"

#include <teserra/assets/pack_file.hpp>
#include <teserra/platform/file_system.hpp>

#include <cstddef>
#include <fstream>
#include <ostream>
#include <string>
#include <system_error>

namespace teserra::pack {

namespace {

namespace fs = std::filesystem;

[[nodiscard]] std::string utf8String(const fs::path& path) {
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

[[nodiscard]] fs::path pathFromUtf8(const std::string& text) {
    return {std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size())};
}

[[nodiscard]] std::string_view codecName(assets::PackCodec codec) noexcept {
    switch (codec) {
        case assets::PackCodec::Stored:
            return "stored";
        case assets::PackCodec::Lz4:
            return "lz4";
    }
    return "?";
}

[[nodiscard]] Result<assets::PackFile> openPack(const fs::path& pack) {
    platform::NativeFileSystem fileSystem;
    return assets::PackFile::open(fileSystem, utf8String(pack));
}

} // namespace

Result<void> listPack(const fs::path& pack, std::ostream& out) {
    TESERRA_TRY_ASSIGN(const assets::PackFile opened, openPack(pack));
    u64 size = 0;
    u64 storedSize = 0;
    for (const assets::PackEntry& entry : opened.entries()) {
        out << entry.size << ' ' << entry.storedSize << ' ' << codecName(entry.codec) << ' ' << std::hex
            << entry.hash << std::dec << ' ' << entry.path << '\n';
        size += entry.size;
        storedSize += entry.storedSize;
    }
    out << opened.entries().size() << " entries, " << size << " bytes, " << storedSize << " stored\n";
    return {};
}

Result<void> extractPack(const fs::path& pack, const fs::path& directory, std::ostream& out) {
    TESERRA_TRY_ASSIGN(assets::PackFile opened, openPack(pack));
    for (const assets::PackEntry& entry : opened.entries()) {
        TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes, opened.read(entry));
        const fs::path target = directory / pathFromUtf8(entry.path);
        std::error_code error;
        fs::create_directories(target.parent_path(), error);
        if (error) {
            return fail(ErrorCode::IoFailure, Module::Assets, "Cannot create '{}': {}",
                        utf8String(target.parent_path()), error.message());
        }
        std::ofstream file(target, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!file) {
            return fail(ErrorCode::IoFailure, Module::Assets, "Cannot write '{}'", utf8String(target));
        }
    }
    out << "extracted " << opened.entries().size() << " files\n";
    return {};
}

Result<void> verifyPack(const fs::path& pack, std::ostream& out) {
    TESERRA_TRY_ASSIGN(assets::PackFile opened, openPack(pack));
    TESERRA_TRY(opened.verify());
    out << opened.entries().size() << " entries verified\n";
    return {};
}

} // namespace teserra::pack
