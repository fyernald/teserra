#include <teserra/assets/asset_registry.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/core/log.hpp>

#include "asset_load_queue.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

namespace teserra::assets {

namespace {

// The extension of the last component of `path`, without the dot: "png" for "assets://a.b/hero.png"; empty
// when the name has no dot.
[[nodiscard]] std::string_view fileExtension(std::string_view path) noexcept {
    const usize nameStart = path.find_last_of("/\\");
    const std::string_view name = nameStart == std::string_view::npos ? path : path.substr(nameStart + 1);
    const usize dot = name.rfind('.');
    return dot == std::string_view::npos ? std::string_view{} : name.substr(dot + 1);
}

// The name sidecars had before docs/adr/0039, read when a file has no "<file>.tmeta".
[[nodiscard]] std::string legacyImportSettingsPath(std::string_view virtualPath) {
    return std::string(virtualPath) + ".asset.json";
}

[[nodiscard]] constexpr char toLower(char character) noexcept {
    return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
}

[[nodiscard]] bool equalsIgnoringCase(std::string_view lowercase, std::string_view text) noexcept {
    return std::ranges::equal(lowercase, text, [](char left, char right) { return left == toLower(right); });
}

// Reads the sidecar's "filter" or "wrap" (`key`) into `sampling`.
[[nodiscard]] Result<void> readSampling(std::string_view key, const JsonValue& value,
                                        std::string_view sidecarPath, TextureSampling& sampling) {
    const std::optional<std::string_view> name = value.asString();
    if (key == "filter") {
        if (const std::optional<TextureFilter> filter = name ? textureFilterFromName(*name) : std::nullopt) {
            sampling.filter = *filter;
            return {};
        }
    } else if (const std::optional<TextureWrap> wrap = name ? textureWrapFromName(*name) : std::nullopt) {
        sampling.wrap = *wrap;
        return {};
    }
    return fail(ErrorCode::InvalidData, Module::Assets, "Import settings '{}': '{}' must be {}, not {}",
                sidecarPath, key,
                key == "filter" ? R"("default", "nearest" or "linear")" : R"("clamp", "repeat" or "mirror")",
                name ? std::format("\"{}\"", *name) : std::string(value.typeName()));
}

} // namespace

AssetRegistry::AssetRegistry(AssetRegistryConfig config)
    : m_config(config) {
}

AssetRegistry::~AssetRegistry() {
    m_queue.reset(); // the loading thread ends with the file it reads
    m_blocked.clear();
    endFrame();
    // Asset<T>s left now would point to a destroyed registry. Name one of them to help find the owner.
    if (!m_slots.empty()) {
        std::string_view referenced;
        m_slots.forEach([&](AssetHandle, const Slot& slot) { referenced = slot.path; });
        TESERRA_ASSERT(false, "AssetRegistry destroyed while {} asset(s) are still referenced, e.g. '{}'",
                       m_slots.size(), referenced);
    }
}

void AssetRegistry::endFrame() {
    assertOwner("endFrame()");
    // Unloading an asset may release the assets it holds (a material's textures). Those land in
    // m_unreferenced and are unloaded by the next round, in this same call.
    while (true) {
        {
            const std::lock_guard lock(m_referencesMutex);
            if (m_unreferenced.empty()) {
                break;
            }
            std::swap(m_unreferenced, m_unloading);
        }
        for (const AssetHandle handle : m_unloading) {
            detail::ErasedObject unloaded;
            std::unique_ptr<BackgroundLoad> cancelled;
            {
                const std::lock_guard lock(m_referencesMutex);
                Slot& slot = m_slots.get(handle);
                slot.queued = false;
                if (slot.references != 0) { // loaded again since it was released
                    continue;
                }
                // Only when the ID maps to this slot: with assertions off, a dependency cycle leaves a second
                // slot for one ID.
                if (const auto mapped = m_byId.find(slot.id);
                    mapped != m_byId.end() && mapped->second == handle) {
                    m_byId.erase(mapped);
                }
                if (slot.loading != LoadStep::None) {
                    ++m_progress.finished;
                    if (cancelled = takeBlocked(handle); cancelled == nullptr && m_queue != nullptr) {
                        m_queue->cancel(handle);
                    }
                }
                unloaded = std::move(slot.object);
                m_slots.destroy(handle);
            }
            // `unloaded` and `cancelled` are destroyed here, outside the lock: they may release other assets.
        }
        m_unloading.clear();
    }
}

void AssetRegistry::assertOwner([[maybe_unused]] std::string_view operation) const {
    TESERRA_ASSERT(std::this_thread::get_id() == m_owner,
                   "AssetRegistry::{} only on the thread that created the registry, not from a job",
                   operation);
}

std::string_view AssetRegistry::path(AssetId id) const noexcept {
    const auto found = m_byId.find(id);
    return found == m_byId.end() ? std::string_view{} : std::string_view(m_slots.get(found->second).path);
}

AssetId AssetRegistry::idOf(std::string_view normalizedPath) const noexcept {
    return m_config.hashPath != nullptr ? AssetId{m_config.hashPath(normalizedPath)}
                                        : AssetId::fromPath(normalizedPath);
}

AssetHandle AssetRegistry::acquire(AssetId id, std::string_view normalizedPath, detail::AssetTypeId type) {
    assertOwner("load()");
    const auto found = m_byId.find(id);
    if (found == m_byId.end()) {
        return AssetHandle{};
    }
    const std::lock_guard lock(m_referencesMutex);
    Slot& slot = m_slots.get(found->second);
    TESERRA_ASSERT(slot.path == normalizedPath, "Asset paths '{}' and '{}' have the same AssetId {}",
                   slot.path, normalizedPath, id);
    TESERRA_ASSERT(slot.type == type, "Asset '{}' is loaded already as another type", slot.path);
    ++slot.references;
    return found->second;
}

AssetHandle AssetRegistry::insert(AssetId id, std::string normalizedPath, detail::AssetTypeId type,
                                  detail::ErasedObject object) {
    // `create` may have loaded other assets, but loading this one from inside its own `create` is a cycle.
    TESERRA_ASSERT(!m_byId.contains(id),
                   "Asset '{}' was loaded while it was being loaded (a dependency cycle)", normalizedPath);
    const void* fallback = object.get() == nullptr ? findFallback(type, normalizedPath) : nullptr;
    const std::lock_guard lock(m_referencesMutex); // the slot table may grow
    const AssetHandle handle = m_slots.create(Slot{.id = id,
                                                   .path = std::move(normalizedPath),
                                                   .type = type,
                                                   .object = std::move(object),
                                                   .fallback = fallback,
                                                   .references = 1});
    m_byId.emplace(id, handle);
    m_unreferenced.reserve(m_slots.size());
    m_unloading.reserve(m_slots.size());
    return handle;
}

void AssetRegistry::startLoad(std::unique_ptr<BackgroundLoad> load, AssetPriority priority) {
    Slot& slot = m_slots.get(load->handle);
    slot.loading = LoadStep::Reading;
    slot.fallback = nullptr; // bound when the load fails
    if (m_progress.isDone()) {
        m_progress = {};
    }
    ++m_progress.total;
    if (m_queue == nullptr) {
        m_queue = std::make_unique<LoadQueue>([this](BackgroundLoad& waiting) { readLoad(waiting); },
                                              m_config.loadingThread);
    }
    load->priority = priority;
    m_queue->push(std::move(load), priority);
}

void AssetRegistry::readLoad(BackgroundLoad& load) const {
    const Result<void> read = [&]() -> Result<void> {
        load.stamps = readStamps(load.path);
        TESERRA_TRY_ASSIGN(load.settings, readImportSettings(load.path));
        TESERRA_TRY_ASSIGN(load.bytes, readForLoader(*load.loader, load.path, load.settings));
        const AssetPrepareContext context(*this, load.path, load.settings, load.dependencies);
        TESERRA_TRY_ASSIGN(load.prepared, load.loader->prepare(context, load.bytes));
        return {};
    }();
    if (!read) {
        load.error = read.error();
    }
}

void AssetRegistry::finishLoad(BackgroundLoad& load) {
    m_slots.get(load.handle).loading = LoadStep::Finishing;
    Result<detail::ErasedObject> made = load.error.has_value()
                                            ? Result<detail::ErasedObject>(Unexpected(std::move(*load.error)))
                                            : load.finish(*this, load);
    Slot& slot =
        m_slots.get(load.handle); // after the loader, which may have loaded others and moved the slots
    if (made) {
        slot.object = std::move(*made);
    } else {
        logFailure(slot.path, made.error());
        slot.fallback = findFallback(slot.type, slot.path);
    }
    slot.loading = LoadStep::None;
    ++m_progress.finished;
    watch(load.handle, load.reload, load.stamps);
}

void AssetRegistry::finishLoadOf(AssetHandle handle) {
    const LoadStep step = m_slots.get(handle).loading;
    TESERRA_ASSERT(step != LoadStep::Finishing,
                   "Asset '{}' was loaded while it was being loaded (a dependency cycle)",
                   m_slots.get(handle).path);
    if (step != LoadStep::Reading) {
        return;
    }
    // The loader loads what it needs itself then, which finishes those that are loading.
    std::unique_ptr<BackgroundLoad> load = takeBlocked(handle);
    if (load == nullptr) {
        load = m_queue->take(handle);
    }
    if (load != nullptr) {
        finishLoad(*load);
    }
}

bool AssetRegistry::isBlocked(const BackgroundLoad& load) const noexcept {
    return std::ranges::any_of(load.dependencies, [&](const detail::AssetDependency& dependency) {
        return isLoading(dependency.handle);
    });
}

std::unique_ptr<AssetRegistry::BackgroundLoad> AssetRegistry::takeBlocked(AssetHandle handle) {
    const auto found = std::ranges::find_if(
        m_blocked, [&](const std::unique_ptr<BackgroundLoad>& load) { return load->handle == handle; });
    if (found == m_blocked.end()) {
        return nullptr;
    }
    std::unique_ptr<BackgroundLoad> load = std::move(*found);
    m_blocked.erase(found);
    return load;
}

std::unique_ptr<AssetRegistry::BackgroundLoad> AssetRegistry::nextToFinish(bool wait) {
    while (true) {
        const auto ready = std::ranges::find_if(
            m_blocked, [&](const std::unique_ptr<BackgroundLoad>& load) { return !isBlocked(*load); });
        if (ready != m_blocked.end()) {
            return takeBlocked((*ready)->handle);
        }
        std::unique_ptr<BackgroundLoad> load = m_queue->takeRead(wait);
        if (load == nullptr) {
            // With nothing left to read, those that are blocked wait for each other: finishing one reports
            // the cycle, as load() does.
            return m_blocked.empty() || !m_queue->isIdle() ? nullptr : takeBlocked(m_blocked.front()->handle);
        }
        if (!load->error.has_value()) {
            for (detail::AssetDependency& dependency : load->dependencies) {
                dependency.asset =
                    dependency.start(*this, dependency.path, load->priority, dependency.handle);
            }
        }
        if (!isBlocked(*load)) {
            return load;
        }
        m_blocked.push_back(std::move(load));
    }
}

usize AssetRegistry::finishLoads(std::chrono::nanoseconds budget) {
    assertOwner("finishLoads()");
    if (m_progress.isDone()) {
        return 0;
    }
    const auto start = std::chrono::steady_clock::now();
    usize finished = 0;
    while (const std::unique_ptr<BackgroundLoad> load = nextToFinish(false)) {
        finishLoad(*load);
        ++finished;
        if (std::chrono::steady_clock::now() - start >= budget) {
            break;
        }
    }
    return finished;
}

void AssetRegistry::waitForLoads() {
    assertOwner("waitForLoads()");
    while (!m_progress.isDone()) {
        const std::unique_ptr<BackgroundLoad> load = nextToFinish(true);
        if (load == nullptr) {
            break;
        }
        finishLoad(*load);
    }
}

void AssetRegistry::logFailure(std::string_view normalizedPath, const Error& error) const {
    TESERRA_LOG_ERROR(LogCategory::Assets, "Cannot load '{}': {}", normalizedPath, error);
}

std::string_view AssetRegistry::typeNameOf(detail::AssetTypeId type) const {
    const auto found = std::ranges::find(m_loaders, type, &LoaderEntry::type);
    return found != m_loaders.end() ? found->loader->typeName() : std::string_view{};
}

void AssetRegistry::addLoader(detail::AssetTypeId type, std::span<const std::string_view> extensions,
                              std::unique_ptr<detail::AssetLoaderBase> loader) {
    assertOwner("registerLoader()");
    for (const std::string_view extension : extensions) {
        TESERRA_ASSERT(!extension.empty() && std::ranges::none_of(extension,
                                                                  [](char character) {
                                                                      return character == '.' ||
                                                                             (character >= 'A' &&
                                                                              character <= 'Z');
                                                                  }),
                       "Loader extension '{}' must be lowercase, without the dot", extension);
        TESERRA_ASSERT(std::ranges::none_of(m_loaders,
                                            [&](const LoaderEntry& entry) {
                                                return entry.type == type &&
                                                       std::ranges::find(entry.extensions, extension) !=
                                                           entry.extensions.end();
                                            }),
                       "Two loaders of one asset type read '.{}' files", extension);
    }
    m_loaders.push_back({.type = type, .extensions = extensions, .loader = std::move(loader)});
}

Result<detail::AssetLoaderBase*> AssetRegistry::findLoader(detail::AssetTypeId type,
                                                           std::string_view virtualPath) const {
    const std::string_view extension = fileExtension(virtualPath);
    for (const LoaderEntry& entry : m_loaders) {
        if (entry.type == type && std::ranges::any_of(entry.extensions, [&](std::string_view candidate) {
                return equalsIgnoringCase(candidate, extension);
            })) {
            return entry.loader.get();
        }
    }
    if (extension.empty()) {
        return fail(ErrorCode::Unsupported, Module::Assets,
                    "The file has no extension, so no loader can be chosen for it");
    }
    return fail(ErrorCode::Unsupported, Module::Assets, "No loader of this asset type reads '.{}' files",
                extension);
}

Result<std::vector<std::byte>> AssetRegistry::readFile(std::string_view virtualPath) const {
    if (m_config.mounts == nullptr) {
        return fail(ErrorCode::Unsupported, Module::Assets,
                    "The asset registry has no mount table to read '{}' with", virtualPath);
    }
    return m_config.mounts->readFile(virtualPath);
}

Result<std::unique_ptr<platform::FileReader>> AssetRegistry::openRead(std::string_view virtualPath) const {
    if (m_config.mounts == nullptr) {
        return fail(ErrorCode::Unsupported, Module::Assets,
                    "The asset registry has no mount table to open '{}' with", virtualPath);
    }
    return m_config.mounts->openRead(virtualPath);
}

Result<std::vector<std::byte>> AssetRegistry::readForLoader(const detail::AssetLoaderBase& loader,
                                                            std::string_view virtualPath,
                                                            const AssetImportSettings& settings) const {
    if (!loader.readsWholeFile(settings)) {
        return std::vector<std::byte>{};
    }
    return readFile(virtualPath);
}

void AssetRegistry::addFallback(detail::AssetTypeId type, std::string_view pathSuffix,
                                detail::ErasedObject fallback) {
    assertOwner("setFallback()");
    std::string suffix;
    suffix.reserve(pathSuffix.size());
    std::ranges::transform(pathSuffix, std::back_inserter(suffix), toLower);
    TESERRA_ASSERT(std::ranges::none_of(m_fallbacks,
                                        [&](const FallbackEntry& entry) {
                                            return entry.type == type && entry.suffix == suffix;
                                        }),
                   "The asset type has a fallback for paths ending with '{}' already", pathSuffix);
    m_fallbacks.push_back({.type = type, .suffix = std::move(suffix), .object = std::move(fallback)});
    // Bind the failed slots that exist already, which may now have a better (longer) match.
    m_slots.forEach([&](AssetHandle, Slot& slot) {
        if (slot.type == type && slot.object.get() == nullptr && slot.loading == LoadStep::None) {
            slot.fallback = findFallback(type, slot.path);
        }
    });
}

const void* AssetRegistry::findFallback(detail::AssetTypeId type,
                                        std::string_view normalizedPath) const noexcept {
    const FallbackEntry* best = nullptr;
    for (const FallbackEntry& entry : m_fallbacks) {
        const bool matches = entry.type == type && entry.suffix.size() <= normalizedPath.size() &&
                             equalsIgnoringCase(entry.suffix, normalizedPath.substr(normalizedPath.size() -
                                                                                    entry.suffix.size()));
        if (matches && (best == nullptr || entry.suffix.size() > best->suffix.size())) {
            best = &entry;
        }
    }
    return best != nullptr ? best->object.get() : nullptr;
}

std::string importSettingsPath(std::string_view virtualPath) {
    return std::string(virtualPath) + ".tmeta";
}

Result<AssetImportSettings> parseImportSettings(std::span<const std::byte> bytes,
                                                std::string_view sidecarPath) {
    Result<JsonDocument> document = JsonDocument::parse(bytes);
    if (!document) {
        return fail(ErrorCode::InvalidData, Module::Assets, "Import settings '{}': {}", sidecarPath,
                    document.error().message);
    }
    const JsonValue root = document->root();
    if (!root.isObject()) {
        return fail(ErrorCode::InvalidData, Module::Assets, "Import settings '{}' hold {}, not an object",
                    sidecarPath, root.typeName());
    }
    AssetImportSettings settings;
    std::string unknown;
    Result<void> result;
    root.forEachMember([&](std::string_view key, JsonValue value) {
        if (key == "loopStart") {
            const std::optional<i64> frame = value.asInt();
            if (!frame) {
                result = fail(ErrorCode::InvalidData, Module::Assets,
                              "Import settings '{}': 'loopStart' must be an integer, not {}", sidecarPath,
                              value.typeName());
                return false;
            }
            if (*frame < 0) {
                result = fail(ErrorCode::InvalidData, Module::Assets,
                              "Import settings '{}': 'loopStart' is a frame from the start, not {}",
                              sidecarPath, *frame);
                return false;
            }
            settings.loopStart = static_cast<u64>(*frame);
            return true;
        }
        if (key == "filter" || key == "wrap") {
            result = readSampling(key, value, sidecarPath, settings.sampling);
            return result.has_value();
        }
        bool* flag = nullptr;
        if (key == "srgb") {
            flag = &settings.srgb;
        } else if (key == "mipmaps") {
            flag = &settings.mipmaps;
        } else if (key == "stream") {
            flag = &settings.stream;
        } else {
            unknown += unknown.empty() ? "" : ", ";
            unknown += key;
            return true;
        }
        const std::optional<bool> parsed = value.asBool();
        if (!parsed) {
            result = fail(ErrorCode::InvalidData, Module::Assets,
                          "Import settings '{}': '{}' must be a boolean, not {}", sidecarPath, key,
                          value.typeName());
            return false;
        }
        *flag = *parsed;
        return true;
    });
    TESERRA_TRY(result);
    if (!unknown.empty()) {
        TESERRA_LOG_WARN(LogCategory::Assets, "Import settings '{}': unknown settings ignored: {}",
                         sidecarPath, unknown);
    }
    return settings;
}

Result<AssetImportSettings> AssetRegistry::readImportSettings(std::string_view normalizedPath) const {
    std::string sidecar = importSettingsPath(normalizedPath);
    Result<std::vector<std::byte>> bytes = readFile(sidecar);
    if (!bytes && bytes.error().code == ErrorCode::NotFound) {
        sidecar = legacyImportSettingsPath(normalizedPath);
        bytes = readFile(sidecar);
    }
    if (!bytes) {
        if (bytes.error().code == ErrorCode::NotFound) {
            return AssetImportSettings{}; // no sidecar: the defaults
        }
        return fail(bytes.error().code, Module::Assets, "Import settings '{}': {}", sidecar,
                    bytes.error().message);
    }
    return parseImportSettings(*bytes, sidecar);
}

Result<PreparedAsset> detail::AssetLoaderBase::prepare(const AssetPrepareContext& /*context*/,
                                                       std::span<const std::byte> /*bytes*/) const {
    return PreparedAsset{};
}

Result<std::vector<std::byte>> AssetPrepareContext::readFile(std::string_view virtualPath) const {
    return m_registry->readFile(virtualPath);
}

Result<std::vector<std::byte>> AssetLoadContext::readFile(std::string_view virtualPath) const {
    return m_registry->readFile(virtualPath);
}

Result<std::unique_ptr<platform::FileReader>> AssetLoadContext::openRead(std::string_view virtualPath) const {
    return m_registry->openRead(virtualPath);
}

void AssetRegistry::retain(AssetHandle handle) noexcept { // NOLINT(bugprone-exception-escape)
    const std::lock_guard lock(m_referencesMutex);
    ++m_slots.get(handle).references;
}

// push_back() cannot allocate here: insert() reserved a place for every slot.
void AssetRegistry::release(AssetHandle handle) noexcept { // NOLINT(bugprone-exception-escape)
    const std::lock_guard lock(m_referencesMutex);
    Slot& slot = m_slots.get(handle);
    TESERRA_ASSERT(slot.references > 0, "Asset '{}' released more often than referenced", slot.path);
    if (--slot.references == 0 && !slot.queued) {
        slot.queued = true;
        m_unreferenced.push_back(handle);
    }
}

bool AssetRegistry::isReady(AssetHandle handle) const noexcept {
    const Slot* const slot = m_slots.tryGet(handle);
    return slot != nullptr && (slot->object.get() != nullptr || slot->fallback != nullptr);
}

bool AssetRegistry::isLoaded(AssetHandle handle) const noexcept {
    const Slot* const slot = m_slots.tryGet(handle);
    return slot != nullptr && slot->object.get() != nullptr;
}

bool AssetRegistry::isLoading(AssetHandle handle) const noexcept {
    const Slot* const slot = m_slots.tryGet(handle);
    return slot != nullptr && slot->loading != LoadStep::None;
}

AssetId AssetRegistry::idOf(AssetHandle handle) const noexcept {
    const Slot* const slot = m_slots.tryGet(handle);
    return slot != nullptr ? slot->id : AssetId{};
}

u32 AssetRegistry::versionOf(AssetHandle handle) const noexcept {
    const Slot* const slot = m_slots.tryGet(handle);
    return slot != nullptr ? slot->version : 0;
}

AssetRegistry::FileStamps AssetRegistry::readStamps(std::string_view normalizedPath) const {
    FileStamps stamps;
    if (m_config.mounts == nullptr) {
        return stamps;
    }
    if (Result<platform::FileStamp> file = m_config.mounts->stamp(normalizedPath)) {
        stamps.file = *file;
    }
    // The sidecar that readImportSettings() reads: "<file>.tmeta", else the old "<file>.asset.json".
    Result<platform::FileStamp> sidecar = m_config.mounts->stamp(importSettingsPath(normalizedPath));
    if (!sidecar) {
        sidecar = m_config.mounts->stamp(legacyImportSettingsPath(normalizedPath));
    }
    if (sidecar) {
        stamps.sidecar = *sidecar;
    }
    return stamps;
}

void AssetRegistry::watch(AssetHandle handle, ReloadFunction reloadFunction, const FileStamps& stamps) {
    Slot& slot = m_slots.get(handle);
    slot.reload = reloadFunction;
    slot.stamps = stamps;
    m_watched.reserve(m_slots.size());
}

Result<void> AssetRegistry::reloadSlot(AssetHandle handle) {
    const Slot& slot = m_slots.get(handle);
    const ReloadFunction reloadFunction = slot.reload;
    if (reloadFunction == nullptr) {
        return fail(ErrorCode::Unsupported, Module::Assets,
                    "Asset '{}' was not loaded from a file through a loader, so it cannot be reloaded",
                    slot.path);
    }
    Result<void> reloaded = reloadFunction(*this, handle);
    Slot& current = m_slots.get(handle); // the reload may have loaded dependencies, which can move the slots
    if (!reloaded) {
        TESERRA_LOG_WARN(LogCategory::Assets, "Cannot reload '{}', which keeps what it had: {}", current.path,
                         reloaded.error());
        return reloaded;
    }
    ++current.version;
    TESERRA_LOG_INFO(LogCategory::Assets, "Reloaded '{}'", current.path);
    return {};
}

usize AssetRegistry::reloadChanged() {
    assertOwner("reloadChanged()");
    m_watched.clear();
    m_slots.forEach([&](AssetHandle handle, const Slot& slot) {
        if (slot.reload != nullptr) {
            m_watched.push_back(handle);
        }
    });
    usize reloaded = 0;
    for (const AssetHandle handle : m_watched) {
        Slot* const slot = m_slots.tryGet(handle);
        if (slot == nullptr) {
            continue;
        }
        const FileStamps now = readStamps(slot->path);
        if (!now.file.has_value() || now == slot->stamps) {
            slot->changed.reset(); // missing (an editor replacing it, or deleted): wait for it
            continue;
        }
        if (slot->changed != now) {
            slot->changed = now; // changed since the last call: read it once it has settled
            continue;
        }
        slot->changed.reset();
        slot->stamps = now; // a failure is reported once, and retried when the file changes again
        if (reloadSlot(handle)) {
            ++reloaded;
        }
    }
    return reloaded;
}

Result<void> AssetRegistry::reload(AssetId id) {
    assertOwner("reload()");
    const auto found = m_byId.find(id);
    if (found == m_byId.end()) {
        return fail(ErrorCode::NotFound, Module::Assets, "No asset has the ID {:016x}", id.value);
    }
    finishLoadOf(found->second);
    Slot& slot = m_slots.get(found->second);
    if (slot.reload != nullptr) {
        slot.stamps = readStamps(slot.path);
        slot.changed.reset();
    }
    return reloadSlot(found->second);
}

const void* AssetRegistry::object(AssetHandle handle, detail::AssetTypeId type) const {
    const Slot& slot = m_slots.get(handle);
    TESERRA_ASSERT(slot.type == type, "Asset '{}' read as another type than it was loaded as", slot.path);
    if (slot.object.get() != nullptr) {
        return slot.object.get();
    }
    TESERRA_ASSERT(slot.loading == LoadStep::None, "Asset '{}' is not ready: it is still loading", slot.path);
    TESERRA_ASSERT(slot.fallback != nullptr,
                   "Asset '{}' is not ready: its load failed and its type has no fallback", slot.path);
    return slot.fallback;
}

} // namespace teserra::assets
