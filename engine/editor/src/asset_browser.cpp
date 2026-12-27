#include <teserra/editor/asset_browser.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace teserra::editor {

namespace {

char lower(char c) noexcept {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

bool equalsLower(std::string_view a, std::string_view b) noexcept {
    return a.size() == b.size() &&
           std::ranges::equal(a, b, [](char x, char y) { return lower(x) == lower(y); });
}

// Whether `text` holds `part`, case-insensitively.
bool containsLower(std::string_view text, std::string_view part) noexcept {
    if (part.empty()) {
        return true;
    }
    for (usize at = 0; at + part.size() <= text.size(); ++at) {
        if (equalsLower(text.substr(at, part.size()), part)) {
            return true;
        }
    }
    return false;
}

struct KindOf {
    std::string_view extension;
    AssetKind kind;
};

constexpr std::array kExtensions{
    KindOf{"png", AssetKind::Picture},
    KindOf{"tsheet", AssetKind::Picture},
    KindOf{"tatlas", AssetKind::Picture},
    KindOf{"aseprite", AssetKind::Picture},
    KindOf{"ase", AssetKind::Picture},
    KindOf{"tprefab", AssetKind::Prefab},
    KindOf{"tscene", AssetKind::Scene},
    KindOf{"wav", AssetKind::Sound},
    KindOf{"ogg", AssetKind::Sound},
    KindOf{"mp3", AssetKind::Sound},
    KindOf{"flac", AssetKind::Sound},
    KindOf{"tfont", AssetKind::Font},
    KindOf{"fnt", AssetKind::Font},
    KindOf{"ttf", AssetKind::Font},
    KindOf{"otf", AssetKind::Font},
    KindOf{"tanim", AssetKind::Animation},
    KindOf{"tclip", AssetKind::Animation},
    KindOf{"tfsm", AssetKind::Animation},
    KindOf{"tanimator", AssetKind::Animation},
    KindOf{"ttileset", AssetKind::Tilemap},
    KindOf{"tsj", AssetKind::Tilemap},
    KindOf{"tmj", AssetKind::Tilemap},
    KindOf{"tmx", AssetKind::Tilemap},
    KindOf{"tsx", AssetKind::Tilemap},
};

} // namespace

AssetKind assetKind(std::string_view name) noexcept {
    const usize dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0) {
        return AssetKind::Other;
    }
    const std::string_view extension = name.substr(dot + 1);
    for (const KindOf& each : kExtensions) {
        if (equalsLower(each.extension, extension)) {
            return each.kind;
        }
    }
    return AssetKind::Other;
}

std::string_view assetKindName(AssetKind kind) noexcept {
    switch (kind) {
        case AssetKind::Folder:
            return "Folders";
        case AssetKind::Picture:
            return "Pictures";
        case AssetKind::Prefab:
            return "Prefabs";
        case AssetKind::Scene:
            return "Scenes";
        case AssetKind::Sound:
            return "Sounds";
        case AssetKind::Font:
            return "Fonts";
        case AssetKind::Animation:
            return "Animations";
        case AssetKind::Tilemap:
            return "Tilemaps";
        case AssetKind::Other:
            return "Other";
    }
    return "Other";
}

bool assetShows(const AssetEntry& entry, std::string_view search, const AssetKind* kind) noexcept {
    if (!containsLower(entry.name, search)) {
        return false;
    }
    return kind == nullptr || entry.kind == AssetKind::Folder || entry.kind == *kind;
}

AssetBrowser::AssetBrowser(platform::FileSystem& fileSystem, std::string directory, std::string scheme)
    : m_fileSystem(&fileSystem), m_directory(std::move(directory)), m_scheme(std::move(scheme)) {
    while (m_directory.size() > 1 && (m_directory.back() == '/' || m_directory.back() == '\\')) {
        m_directory.pop_back();
    }
}

Result<std::vector<AssetEntry>> AssetBrowser::read(std::string_view folder) const {
    const std::string path = folder.empty() ? m_directory : m_directory + "/" + std::string(folder);
    TESERRA_TRY_ASSIGN(const std::vector<platform::DirectoryEntry> listed, m_fileSystem->listDirectory(path));
    std::vector<AssetEntry> entries;
    entries.reserve(listed.size());
    const std::string prefix =
        m_scheme + "://" + (folder.empty() ? std::string() : std::string(folder) + "/");
    for (const platform::DirectoryEntry& each : listed) {
        if (each.name.starts_with('.') || each.name.ends_with(".tmp") || each.name.ends_with(".tmeta")) {
            continue; // hidden files, writes underway and the settings of an import
        }
        entries.push_back({.name = each.name,
                           .path = prefix + each.name,
                           .kind = each.directory ? AssetKind::Folder : assetKind(each.name),
                           .stamp = each.stamp});
    }
    return entries;
}

Result<void> AssetBrowser::open(std::string_view folder) {
    TESERRA_TRY_ASSIGN(std::vector<AssetEntry> entries, read(folder));
    m_folder = std::string(folder);
    m_entries = std::move(entries);
    return {};
}

Result<void> AssetBrowser::enter(std::string_view name) {
    return open(m_folder.empty() ? std::string(name) : m_folder + "/" + std::string(name));
}

Result<void> AssetBrowser::up() {
    if (m_folder.empty()) {
        return {};
    }
    const usize slash = m_folder.rfind('/');
    return open(slash == std::string::npos ? std::string_view()
                                           : std::string_view(m_folder).substr(0, slash));
}

Result<bool> AssetBrowser::refresh() {
    Result<std::vector<AssetEntry>> entries = read(m_folder);
    if (!entries && !m_folder.empty()) {
        m_folder.clear(); // the folder is gone: back to the top
        entries = read(m_folder);
    }
    if (!entries) {
        return Unexpected(entries.error());
    }
    const auto same = [](const AssetEntry& a, const AssetEntry& b) {
        return a.name == b.name && a.kind == b.kind && a.stamp == b.stamp;
    };
    const bool changed = !std::ranges::equal(*entries, m_entries, same);
    if (changed) {
        m_entries = std::move(*entries);
    }
    return changed;
}

std::string AssetBrowser::folderPath() const {
    return m_scheme + "://" + m_folder;
}

} // namespace teserra::editor
