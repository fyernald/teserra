#pragma once

// Typed, reference-counted asset handles, the loaders that produce assets and the registry that owns them
// (docs/architecture/assets.md#handles-and-ids, docs/architecture/assets.md#loaders, ADR-0020).
//
//   AssetRegistry assets{{.mounts = &mounts}};
//   assets.registerLoader<ImageData>(std::make_unique<ImageLoader>());
//   Asset<ImageData> hero = assets.load<ImageData>("assets://sprites/hero.png");   // read and decoded
//   Asset<ImageData> made = assets.load<ImageData>("game://noise", [&] { return makeNoise(); });
//   if (hero.isReady()) { use(hero.get()); }
//   Asset<ImageData> again = assets.load<ImageData>("assets://sprites/hero.png", ...);  // same slot
//   hero = {};  again = {};        // no references left: unloaded at the next endFrame()
//   assets.endFrame();
//
// Loading a path that is loaded already returns its slot without calling `create`. A failed `create` is
// logged once and leaves a failed slot, deduplicated like a loaded one: it resolves to the fallback of its
// type (setFallback()), or is not ready without one. Copying an
// Asset<T> adds a reference and destroying one removes it; a slot without references is unloaded by the
// next endFrame(), so an asset dropped and loaded again within one frame is not loaded twice.
//
// In the background (#967, docs/architecture/assets.md#background-loading): loadAsync() gives a handle at
// once, which is not ready until a later frame; a thread of the registry reads and decodes the file, and
// finishLoads(), which the App calls each frame, makes the asset:
//
//   Asset<Texture> boss = assets.loadAsync<Texture>("assets://boss.png");
//   ...
//   if (boss.isReady()) { ... }                     // loaded, or failed with a fallback
//   bar.value = assets.loadProgress().fraction();   // for a loading bar
//
// Threads (docs/architecture/threading.md#what-runs-where): loading, reloading, endFrame(), forEach() and
// registering loaders and fallbacks happen on the thread that created the registry (asserted), while no job
// uses assets. Copying, moving and destroying Asset<T>s is thread-safe: the reference counts are guarded by a
// std::mutex, so jobs may hold and drop handles. Reading a ready asset (isReady(), get(), id(), version())
// from jobs is safe while the creating thread does not load or unload, which the frame guarantees: the App
// loads in systems and callbacks and unloads at the end of the frame, not while a parallelFor runs.
//
// Hot reload (docs/architecture/assets.md#hot-reload): reloadChanged() loads again the assets whose file or
// sidecar changed since it was read, through their loader's reload(), and bumps their version():
//
//   assets.reloadChanged();          // the App does it every 0.25 s when AppConfig::hotReload is on

#include <teserra/assets/asset_id.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/assets/texture_sampling.hpp>
#include <teserra/core/assert.hpp>
#include <teserra/core/handle.hpp>
#include <teserra/core/handle_pool.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <chrono>
#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace teserra::assets {

/// The registry's slot of an asset. Asset<T> wraps it with a type and a reference.
using AssetHandle = Handle<struct AssetTag>;

template <typename T>
class Asset;
class AssetRegistry;
class AssetPrepareContext;
class PreparedAsset;
struct AssetImportSettings;

namespace detail {

// The address of assetTypeTag<T> identifies T within the program, without RTTI. The variable is writable
// on purpose: linkers may fold identical read-only constants into one address, but never writable ones.
template <typename T>
inline char assetTypeTag = 0;

using AssetTypeId = const void*;

template <typename T>
[[nodiscard]] AssetTypeId assetTypeId() noexcept {
    return &assetTypeTag<T>;
}

// An object of any type with the function that destroys it.
class ErasedObject {
public:
    ErasedObject() noexcept = default;

    template <typename T>
    [[nodiscard]] static ErasedObject make(T&& value) {
        using Object = std::remove_cvref_t<T>;
        ErasedObject erased;
        erased.m_object = new Object(std::forward<T>(value)); // NOLINT(cppcoreguidelines-owning-memory)
        erased.m_destroy = [](void* object) noexcept {
            delete static_cast<Object*>(object); // NOLINT(cppcoreguidelines-owning-memory)
        };
        return erased;
    }

    ErasedObject(ErasedObject&& other) noexcept
        : m_object(std::exchange(other.m_object, nullptr)),
          m_destroy(std::exchange(other.m_destroy, nullptr)) {}

    ErasedObject& operator=(ErasedObject&& other) noexcept {
        if (this != &other) {
            reset();
            m_object = std::exchange(other.m_object, nullptr);
            m_destroy = std::exchange(other.m_destroy, nullptr);
        }
        return *this;
    }

    ErasedObject(const ErasedObject&) = delete;
    ErasedObject& operator=(const ErasedObject&) = delete;

    ~ErasedObject() { reset(); }

    [[nodiscard]] void* get() const noexcept { return m_object; }

private:
    void reset() noexcept {
        if (m_object != nullptr) {
            m_destroy(std::exchange(m_object, nullptr));
        }
    }

    void* m_object = nullptr;
    void (*m_destroy)(void*) noexcept = nullptr;
};

// What the registry knows of an AssetLoader<T>: something it owns and destroys.
class AssetLoaderBase {
public:
    virtual ~AssetLoaderBase() = default;

    /// The readable name of the type the loader makes ("Texture"), which AssetRegistry::forEach() reports
    /// for every asset of that type; empty by default.
    [[nodiscard]] virtual std::string_view typeName() const { return {}; }

    /// Whether the registry reads the whole file for load() and reload(). A loader that reads it in parts
    /// while the asset is used (music streamed from disk) returns false for such settings: it then gets no
    /// bytes, and opens the file itself (AssetLoadContext::openRead()), so a long file is never all in
    /// memory. true by default.
    [[nodiscard]] virtual bool readsWholeFile(const AssetImportSettings& settings) const {
        static_cast<void>(settings);
        return true;
    }

    /// The part of a load that needs neither the main thread nor another asset, such as decoding an image:
    /// AssetRegistry::loadAsync() calls it on the registry's loading thread, before load(), which finds the
    /// result in AssetLoadContext::prepared(). A load() that is not in the background has none, so load()
    /// must do the work itself without one. It runs while the main thread uses the loader, so it is const and
    /// must not write anything the loader shares. An error fails the load. Prepares nothing by default.
    [[nodiscard]] virtual Result<PreparedAsset> prepare(const AssetPrepareContext& context,
                                                        std::span<const std::byte> bytes) const;

protected:
    AssetLoaderBase() = default;
    AssetLoaderBase(const AssetLoaderBase&) = default;
    AssetLoaderBase& operator=(const AssetLoaderBase&) = default;
    AssetLoaderBase(AssetLoaderBase&&) = default;
    AssetLoaderBase& operator=(AssetLoaderBase&&) = default;
};

} // namespace detail

/// How an asset file is imported, from the optional sidecar `<file>.tmeta` next to it
/// (docs/architecture/assets.md#import-settings). Without a sidecar every field has its default. A sidecar
/// named `<file>.asset.json`, the name before docs/adr/0039, is read when there is no `.tmeta`.
///
///     {"srgb": false, "mipmaps": true}        // assets://textures/normals.png.tmeta
///     {"filter": "nearest", "wrap": "repeat"} // assets://sprites/chain.png.tmeta
struct AssetImportSettings {
    /// Color textures are sRGB; data (normal maps, masks) is linear: "srgb": false.
    bool srgb = true;
    /// Textures get a full mip chain, generated on the GPU.
    bool mipmaps = false;
    /// Audio clips are streamed: read from disk and decoded while they play instead of when they load
    /// (music, ADR-0040).
    bool stream = false;
    /// Where a looping audio clip starts over, in frames (samples per channel) from its start: a track with
    /// an intro loops its body only. 0 loops the whole clip.
    u64 loopStart = 0;
    /// How a texture is filtered and wrapped where it is drawn: "filter" ("default", "nearest" or "linear")
    /// and "wrap" ("clamp", "repeat" or "mirror"). A tiled rope wants "wrap": "repeat".
    TextureSampling sampling{};

    /// Whether every setting is equal.
    friend bool operator==(const AssetImportSettings&, const AssetImportSettings&) = default;
};

/// The virtual path of the import-settings sidecar of `virtualPath`: "<virtualPath>.tmeta".
[[nodiscard]] std::string importSettingsPath(std::string_view virtualPath);

/// Parses the content of a sidecar at `sidecarPath` (for messages). Errors: InvalidData for malformed JSON
/// and settings of the wrong type, naming the sidecar. Keys it does not know are logged as one warning, so
/// a misspelled setting does not go unnoticed.
[[nodiscard]] Result<AssetImportSettings> parseImportSettings(std::span<const std::byte> bytes,
                                                              std::string_view sidecarPath);

/// What AssetLoaderBase::prepare() made for load(): an object of any type, or nothing. It may be destroyed on
/// either thread.
class PreparedAsset {
public:
    /// Nothing.
    PreparedAsset() noexcept = default;

    /// Holds `value`.
    template <typename T>
    [[nodiscard]] static PreparedAsset make(T&& value) {
        PreparedAsset prepared;
        prepared.m_object = detail::ErasedObject::make(std::forward<T>(value));
        prepared.m_type = detail::assetTypeId<std::remove_cvref_t<T>>();
        return prepared;
    }

    /// The object, to use or to move from; null when there is none or it is not a T.
    template <typename T>
    [[nodiscard]] T* get() const noexcept {
        return m_type == detail::assetTypeId<T>() ? static_cast<T*>(m_object.get()) : nullptr;
    }

private:
    detail::ErasedObject m_object;
    detail::AssetTypeId m_type = nullptr;
};

enum class AssetPriority : u8;

namespace detail {

// An asset that AssetPrepareContext::dependsOn() named: how to load it, and then the Asset<T>, which keeps
// it.
struct AssetDependency {
    using Start = ErasedObject (*)(AssetRegistry& registry, std::string_view path, AssetPriority priority,
                                   AssetHandle& handle);

    std::string path{};
    Start start = nullptr;
    ErasedObject asset{};
    AssetHandle handle{};
};

} // namespace detail

/// What a loader can use in AssetLoaderBase::prepare(), on the loading thread. Only valid during the call.
class AssetPrepareContext {
public:
    /// The normalized virtual path of the asset being loaded.
    [[nodiscard]] std::string_view path() const noexcept { return m_path; }

    /// The asset's import settings: its sidecar's, or the defaults when it has none.
    [[nodiscard]] const AssetImportSettings& settings() const noexcept { return m_settings; }

    /// The whole content of another file, read through the registry's mount points.
    [[nodiscard]] Result<std::vector<std::byte>> readFile(std::string_view virtualPath) const;

    /// Names an asset that load() will ask for with AssetLoadContext::load(): it is loaded in the background
    /// as well, with the priority of this one, and load() runs when all that were named have ended. One that
    /// is not named is loaded by load(), on the main thread. Name only what load() uses.
    template <typename T>
    void dependsOn(std::string_view virtualPath) const;

private:
    friend class AssetRegistry;

    AssetPrepareContext(const AssetRegistry& registry, std::string_view path,
                        const AssetImportSettings& settings,
                        std::vector<detail::AssetDependency>& dependencies) noexcept
        : m_registry(&registry), m_path(path), m_settings(settings), m_dependencies(&dependencies) {}

    const AssetRegistry* m_registry;
    std::string_view m_path;
    const AssetImportSettings& m_settings;
    std::vector<detail::AssetDependency>* m_dependencies;
};

/// What a loader can do while it loads an asset: load the assets it depends on, read other files, and see
/// the asset's import settings. Only valid during AssetLoader::load().
class AssetLoadContext {
public:
    /// The normalized virtual path of the asset being loaded.
    [[nodiscard]] std::string_view path() const noexcept { return m_path; }

    /// The asset's import settings: its sidecar's, or the defaults when it has none.
    [[nodiscard]] const AssetImportSettings& settings() const noexcept { return m_settings; }

    /// What the loader's prepare() made for this load, to use or to move from. Null when it is not a load in
    /// the background, or prepare() made nothing or something else.
    template <typename T>
    [[nodiscard]] T* prepared() const noexcept {
        return m_prepared != nullptr ? m_prepared->get<T>() : nullptr;
    }

    /// A dependency, loaded through the registry like AssetRegistry::load<T>(path): a material's textures.
    /// The asset being loaded may keep it.
    template <typename T>
    [[nodiscard]] Asset<T> load(std::string_view virtualPath);

    /// A dependency made by `create`, like AssetRegistry::load<T>(path, create): data shared by the assets of
    /// a type, such as the material every font draws with, made once and deduplicated by its path.
    template <typename T, typename Create>
        requires std::invocable<Create&> && std::same_as<std::invoke_result_t<Create&>, Result<T>>
    [[nodiscard]] Asset<T> load(std::string_view virtualPath, Create&& create);

    /// The registry loading the asset: for code that makes an asset with its dependencies outside a loader
    /// too (renderer::Font::create()).
    [[nodiscard]] AssetRegistry& registry() const noexcept { return *m_registry; }

    /// The whole content of another file, read through the registry's mount points.
    [[nodiscard]] Result<std::vector<std::byte>> readFile(std::string_view virtualPath) const;

    /// A file opened for reads at any offset through the registry's mount points (MountTable::openRead()):
    /// the asset's own file for a loader that does not read it whole (AssetLoaderBase::readsWholeFile()).
    [[nodiscard]] Result<std::unique_ptr<platform::FileReader>> openRead(std::string_view virtualPath) const;

private:
    friend class AssetRegistry;

    AssetLoadContext(AssetRegistry& registry, std::string_view path, const AssetImportSettings& settings,
                     const PreparedAsset* prepared = nullptr) noexcept
        : m_registry(&registry), m_path(path), m_settings(settings), m_prepared(prepared) {}

    AssetRegistry* m_registry;
    std::string_view m_path;
    const AssetImportSettings& m_settings;
    const PreparedAsset* m_prepared;
};

/// Produces assets of type T from the bytes of their files. Registered per type with
/// AssetRegistry::registerLoader() and chosen by the extension of the path, so a new asset type only
/// needs a loader, not a change to the registry.
template <typename T>
class AssetLoader : public detail::AssetLoaderBase {
public:
    /// The file extensions this loader reads, lowercase and without the dot: {"png"}. The span must stay
    /// valid while the loader lives.
    [[nodiscard]] virtual std::span<const std::string_view> extensions() const = 0;

    /// The asset in `bytes`, the whole content of the file at context.path(). The registry logs a failure
    /// once, with the path, so the loader's errors do not need to name it.
    [[nodiscard]] virtual Result<T> load(AssetLoadContext& context, std::span<const std::byte> bytes) = 0;

    /// Updates `asset`, loaded from context.path() before, from the file's new content in `bytes`, for hot
    /// reload (AssetRegistry::reloadChanged()). On failure `asset` must keep its previous content. The asset
    /// stays at its address, so what refers to it keeps working. A loader whose assets cannot change in
    /// place (GPU objects others hold handles to, sounds that are playing) returns Unsupported, which is the
    /// default.
    [[nodiscard]] virtual Result<void> reload(AssetLoadContext& context, std::span<const std::byte> bytes,
                                              T& asset) {
        static_cast<void>(context);
        static_cast<void>(bytes);
        static_cast<void>(asset);
        return fail(ErrorCode::Unsupported, Module::Assets, "{} assets are not reloaded",
                    typeName().empty() ? std::string_view("These") : typeName());
    }
};

/// A shared reference to an asset of type T in an AssetRegistry. The registry must outlive it.
template <typename T>
class Asset {
public:
    /// A null asset: refers to nothing, never ready.
    Asset() noexcept = default;

    /// Another handle to the same asset.
    Asset(const Asset& other) noexcept;
    /// Takes the handle of `other`, which refers to nothing afterwards.
    Asset(Asset&& other) noexcept
        : m_registry(std::exchange(other.m_registry, nullptr)),
          m_handle(std::exchange(other.m_handle, AssetHandle{})) {}
    /// Refers to the asset of `other`, and lets go of the one it had.
    Asset& operator=(const Asset& other) noexcept;
    /// Takes the handle of `other`, which refers to nothing afterwards, and lets go of the one it had.
    Asset& operator=(Asset&& other) noexcept;
    ~Asset();

    /// Whether this handle refers to no asset (default-constructed or moved from).
    [[nodiscard]] bool isNull() const noexcept { return m_registry == nullptr; }

    /// Whether get() may be called: the asset loaded, or its load failed and a fallback is bound. False for a
    /// null asset, for one that is still loading and for a failed load of a type without a fallback.
    [[nodiscard]] bool isReady() const noexcept;

    /// Whether the asset itself loaded (not a fallback).
    [[nodiscard]] bool isLoaded() const noexcept;

    /// Whether the asset is being loaded in the background (AssetRegistry::loadAsync()).
    [[nodiscard]] bool isLoading() const noexcept;

    /// Whether the load failed and get() returns the fallback of the type.
    [[nodiscard]] bool isFallback() const noexcept { return isReady() && !isLoaded(); }

    /// The asset, or the fallback its failed load resolved to. Asserts isReady().
    [[nodiscard]] const T& get() const;

    /// The asset, to change in place, e.g. a material instance's parameters: every Asset<T> that refers to it
    /// sees the change. Asserts isLoaded(), so that the fallback every failed load shares is never changed.
    [[nodiscard]] T& edit() const;

    /// The ID of the asset's path; null for a null asset.
    [[nodiscard]] AssetId id() const noexcept;

    /// How many times the asset was reloaded (AssetRegistry::reloadChanged()); 0 after its first load and
    /// for a null asset. What is built from the asset rebuilds when this changes.
    [[nodiscard]] u32 version() const noexcept;

    /// The registry slot; null for a null asset. Two registries number their slots alike: compare assets with
    /// == rather than their handles.
    [[nodiscard]] AssetHandle handle() const noexcept { return m_handle; }

    /// Two assets are equal when they refer to the same slot of the same registry: two registries number
    /// their slots alike, so a handle alone does not say which asset it is.
    friend bool operator==(const Asset& left, const Asset& right) noexcept {
        return left.m_registry == right.m_registry && left.m_handle == right.m_handle;
    }

private:
    friend class AssetRegistry;

    // Adopts one reference the registry counted already.
    Asset(AssetRegistry& registry, AssetHandle handle) noexcept
        : m_registry(&registry), m_handle(handle) {}

    AssetRegistry* m_registry = nullptr;
    AssetHandle m_handle{};
};

/// Options of an AssetRegistry.
/// Whether an asset loaded, or its load failed (AssetRegistry::forEach()). An asset is never seen
/// half-loaded.
enum class AssetState : u8 {
    Loaded,
    /// The load failed, and the asset resolves to the fallback of its type (AssetRegistry::setFallback()).
    Fallback,
    /// The load failed, and its type has no fallback: the asset is not ready.
    Failed,
    /// It is being loaded in the background (AssetRegistry::loadAsync()): not ready yet.
    Loading,
};

/// Which of the assets waiting to be loaded in the background is read first; those of one priority in the
/// order they were asked for.
enum class AssetPriority : u8 {
    /// Needed later, such as the next level.
    Low,
    /// The default.
    Normal,
    /// Needed on the screen now.
    High,
};

/// How far the loads in the background are (AssetRegistry::loadProgress()).
struct AssetLoadProgress {
    /// Those that ended, well or not.
    u32 finished = 0;
    /// All of them since the last time none was left.
    u32 total = 0;

    /// Whether nothing is loading.
    [[nodiscard]] bool isDone() const noexcept { return finished == total; }
    /// From 0 to 1, by the number of assets; 1 when nothing is loading.
    [[nodiscard]] f32 fraction() const noexcept {
        return isDone() ? 1.0F : static_cast<f32>(finished) / static_cast<f32>(total);
    }
};

/// What AssetRegistry::forEach() reports of an asset. The views are valid during the visit only.
struct AssetInfo {
    /// The asset's id.
    AssetId id;
    /// The normalized virtual path.
    std::string_view path;
    /// The name given by the loader of the asset's type (AssetLoader::typeName()); empty when its type has no
    /// loader or the loader gives none.
    std::string_view typeName;
    /// Whether the asset loaded, resolves to the fallback of its type, or failed to load.
    AssetState state = AssetState::Loaded;
    /// The Asset<T> handles that refer to it; 0 for one that the next endFrame() unloads.
    u32 references = 0;
};

/// The settings of an AssetRegistry.
struct AssetRegistryConfig {
    /// Hashes a normalized path into an AssetId value. Null uses FNV-1a (AssetId::fromPath()); tests
    /// inject collisions with it.
    u64 (*hashPath)(std::string_view normalizedPath) = nullptr;
    /// Where load<T>(path) reads files; it must outlive the registry. Null: only load<T>(path, create)
    /// works.
    const MountTable* mounts = nullptr;
    /// Whether loadAsync() reads files on a thread, which starts with the first one. Off, finishLoads() and
    /// waitForLoads() read them on the calling thread.
    bool loadingThread = true;
};

/// Owns the assets, deduplicated by path, and unloads them once nothing refers to them.
class AssetRegistry {
public:
    /// An empty registry with the given settings.
    explicit AssetRegistry(AssetRegistryConfig config = {});

    /// Unloads what nothing refers to and asserts that no Asset<T> of this registry is left.
    ~AssetRegistry();

    // Asset<T>s point to their registry.
    AssetRegistry(const AssetRegistry&) = delete;
    AssetRegistry& operator=(const AssetRegistry&) = delete;
    AssetRegistry(AssetRegistry&&) = delete;
    AssetRegistry& operator=(AssetRegistry&&) = delete;

    /// Makes `loader` load the assets of type T in files with its extensions. Asserts if another loader of
    /// T reads one of them, or if an extension is empty, or has a dot or an uppercase letter.
    template <typename T>
    void registerLoader(std::unique_ptr<AssetLoader<T>> loader);

    /// Makes the failed loads of T resolve to `fallback` (a magenta texture, an error shader), so that a
    /// missing file shows instead of crashing. Only paths that end with `pathSuffix` (compared without case)
    /// use it; "" matches every path, and the longest matching suffix wins. Failed slots that exist already
    /// are bound too. The registry owns the fallback until it is destroyed. Asserts if T has a fallback for
    /// `pathSuffix` already.
    template <typename T>
    void setFallback(T fallback, std::string_view pathSuffix = {});

    /// The asset at `virtualPath`, which the loader of T for the path's extension (compared without case)
    /// makes from the file's bytes, read through the mount points. Otherwise like load(path, create): loaded
    /// once and deduplicated, and a failure is logged once with the path and gives an asset that is not
    /// ready. Failures: no loader of T for the extension or no mount table (Unsupported), and the errors of
    /// MountTable::readFile() and of the loader.
    template <typename T>
    [[nodiscard]] Asset<T> load(std::string_view virtualPath);

    /// The asset at `virtualPath`. If the path is loaded already (or failed already), returns its slot
    /// with one more reference; otherwise calls `create` once, which returns Result<T>. A failure is logged
    /// with the path and gives an asset that is not ready. Asserts if the path was loaded as another type,
    /// or if another path has the same AssetId. `create` may load other assets (dependencies).
    template <typename T, typename Create>
        requires std::invocable<Create&> && std::same_as<std::invoke_result_t<Create&>, Result<T>>
    [[nodiscard]] Asset<T> load(std::string_view virtualPath, Create&& create);

    /// Like load(path), in the background: returns at once with an asset that isLoading(). The file is read
    /// and prepared (AssetLoaderBase::prepare()) on the registry's loading thread, and a later finishLoads()
    /// makes the asset, or logs the failure and binds the fallback. A path that is loaded or loading already
    /// returns its slot, whatever the priority. load() of an asset that is loading finishes it before it
    /// returns. Dropping every handle cancels the load at the next endFrame().
    ///
    /// What the loader loads with AssetLoadContext::load() is loaded in the background too if its prepare()
    /// names it (AssetPrepareContext::dependsOn()), as a sprite sheet does with its texture; the rest is
    /// loaded on the main thread.
    template <typename T>
    [[nodiscard]] Asset<T> loadAsync(std::string_view virtualPath,
                                     AssetPriority priority = AssetPriority::Normal);

    /// Makes the assets whose files were read by the loading thread, until `budget` is used up, and at least
    /// one if any is read. Returns how many ended. The App calls it once a frame, before the systems run.
    usize finishLoads(std::chrono::nanoseconds budget);

    /// Finishes every load in the background, those that this starts included, before it returns.
    void waitForLoads();

    /// How far the loads in the background are, for a loading bar. The assets that an asset needs are counted
    /// from when it is read, so the share can go back a little.
    [[nodiscard]] AssetLoadProgress loadProgress() const noexcept { return m_progress; }

    /// Unloads the assets nothing refers to. The App calls it at the end of each frame.
    void endFrame();

    /// Hot reload: checks the file and the sidecar of every asset that load<T>(path) read through its loader,
    /// and loads again those that changed since they were read and have not changed since the previous call,
    /// so that a file is not read while an editor is still writing it. A loaded asset is updated by its
    /// loader's reload(); one whose load had failed is loaded with load(), so fixing a broken file replaces
    /// the fallback. A reloaded asset's version() goes up. A failure is logged once per change, and the asset
    /// keeps what it had. A missing file is waited for. Returns the number of assets reloaded. Assets made by
    /// load(path, create) are never checked.
    usize reloadChanged();

    /// Loads the asset with `id` again from its file now, as reloadChanged() does for a changed one.
    /// Errors: NotFound (no asset has `id`), Unsupported (it was not loaded through a loader, or its loader
    /// cannot reload it), and the errors of reading and loading the file. On failure the asset keeps what it
    /// had.
    Result<void> reload(AssetId id);

    /// The normalized path of a loaded or failed asset; empty when `id` is unknown.
    [[nodiscard]] std::string_view path(AssetId id) const noexcept;

    /// Loaded and failed assets, including those waiting for endFrame() to unload them.
    [[nodiscard]] usize size() const noexcept { return m_slots.size(); }

    /// Calls `function(const AssetInfo&)` for every asset size() counts, in no particular order. The function
    /// must not load or release assets.
    template <typename Function>
    void forEach(Function&& function) const {
        m_slots.forEach([&](AssetHandle, const Slot& slot) {
            const AssetState state = slot.loading != LoadStep::None ? AssetState::Loading
                                     : slot.object.get() != nullptr ? AssetState::Loaded
                                     : slot.fallback != nullptr     ? AssetState::Fallback
                                                                    : AssetState::Failed;
            function(AssetInfo{.id = slot.id,
                               .path = slot.path,
                               .typeName = typeNameOf(slot.type),
                               .state = state,
                               .references = slot.references});
        });
    }

private:
    template <typename T>
    friend class Asset;
    friend class AssetLoadContext;
    friend class AssetPrepareContext;

    struct LoaderEntry {
        detail::AssetTypeId type = nullptr;
        std::span<const std::string_view> extensions;
        std::unique_ptr<detail::AssetLoaderBase> loader;
    };

    struct FallbackEntry {
        detail::AssetTypeId type = nullptr;
        std::string suffix; // lowercase
        detail::ErasedObject object;
    };

    // The stamps of an asset's file and sidecar; std::nullopt for a file that does not exist.
    struct FileStamps {
        std::optional<platform::FileStamp> file;
        std::optional<platform::FileStamp> sidecar;

        friend bool operator==(const FileStamps&, const FileStamps&) = default;
    };

    // Loads the asset of a slot again from its file, through the loader of its type.
    using ReloadFunction = Result<void> (*)(AssetRegistry& registry, AssetHandle handle);

    // Where a load in the background is.
    enum class LoadStep : u8 {
        None,      // not loading
        Reading,   // in m_queue, or in m_blocked
        Finishing, // its loader makes the asset
    };

    // A load in the background: what the main thread asks for, then what the loading thread made of it.
    struct BackgroundLoad {
        // Makes the asset, on the main thread.
        using Finish = Result<detail::ErasedObject> (*)(AssetRegistry& registry, BackgroundLoad& load);

        AssetHandle handle{};
        std::string path{};
        detail::AssetLoaderBase* loader = nullptr;
        Finish finish = nullptr;
        ReloadFunction reload = nullptr;
        AssetPriority priority{};

        FileStamps stamps{};
        AssetImportSettings settings{};
        std::vector<std::byte> bytes{};
        PreparedAsset prepared{};
        std::vector<detail::AssetDependency> dependencies{};
        std::optional<Error> error{};
    };
    class LoadQueue;

    struct Slot {
        AssetId id;
        std::string path;
        detail::AssetTypeId type = nullptr;
        detail::ErasedObject object;    // empty when the load failed
        const void* fallback = nullptr; // what a failed slot resolves to, owned by m_fallbacks; or null
        u32 references = 0;
        bool queued = false; // listed for endFrame(), at most once
        LoadStep loading = LoadStep::None;
        // Hot reload, for assets loaded through a loader: how to load the file again, the stamps it was
        // read with, the new stamps the previous reloadChanged() saw (waiting to settle), and the number of
        // reloads.
        ReloadFunction reload = nullptr;
        FileStamps stamps{};
        std::optional<FileStamps> changed{};
        u32 version = 0;
    };

    [[nodiscard]] AssetId idOf(std::string_view normalizedPath) const noexcept;
    // The live slot of `id` with one more reference, or a null handle. Asserts on a collision or another
    // type.
    [[nodiscard]] AssetHandle acquire(AssetId id, std::string_view normalizedPath, detail::AssetTypeId type);
    // A new slot with one reference.
    [[nodiscard]] AssetHandle insert(AssetId id, std::string normalizedPath, detail::AssetTypeId type,
                                     detail::ErasedObject object);
    void logFailure(std::string_view normalizedPath, const Error& error) const;
    // The name the first loader of `type` gives, or empty.
    [[nodiscard]] std::string_view typeNameOf(detail::AssetTypeId type) const;

    void addLoader(detail::AssetTypeId type, std::span<const std::string_view> extensions,
                   std::unique_ptr<detail::AssetLoaderBase> loader);
    // The loader of `type` for the extension of `virtualPath`, or Unsupported.
    [[nodiscard]] Result<detail::AssetLoaderBase*> findLoader(detail::AssetTypeId type,
                                                              std::string_view virtualPath) const;
    // Through the mount table, or Unsupported without one.
    [[nodiscard]] Result<std::vector<std::byte>> readFile(std::string_view virtualPath) const;
    // Through the mount table, or Unsupported without one.
    [[nodiscard]] Result<std::unique_ptr<platform::FileReader>> openRead(std::string_view virtualPath) const;
    // The bytes a loader reads: the whole file, or none for a loader that reads it in parts.
    [[nodiscard]] Result<std::vector<std::byte>> readForLoader(const detail::AssetLoaderBase& loader,
                                                               std::string_view virtualPath,
                                                               const AssetImportSettings& settings) const;
    // The settings of the sidecar of `normalizedPath`, or the defaults if it has none.
    [[nodiscard]] Result<AssetImportSettings> readImportSettings(std::string_view normalizedPath) const;

    // The current stamps of an asset's file and sidecar.
    [[nodiscard]] FileStamps readStamps(std::string_view normalizedPath) const;
    // Makes a slot that load<T>(path) created reloadable.
    void watch(AssetHandle handle, ReloadFunction reloadFunction, const FileStamps& stamps);
    // Calls the slot's reload function; bumps the version on success, logs a failure.
    Result<void> reloadSlot(AssetHandle handle);
    // Gives a new slot's load to the queue.
    void startLoad(std::unique_ptr<BackgroundLoad> load, AssetPriority priority);
    // Reads the file of `load` and lets its loader prepare it. On the loading thread: uses nothing of the
    // registry but the mount table.
    void readLoad(BackgroundLoad& load) const;
    // The next load to finish: read, and with all that it needs loaded. Null when there is none, with `wait`
    // only when no load is left.
    [[nodiscard]] std::unique_ptr<BackgroundLoad> nextToFinish(bool wait);
    // The load of `handle` out of m_blocked, or null.
    [[nodiscard]] std::unique_ptr<BackgroundLoad> takeBlocked(AssetHandle handle);
    // Whether an asset that `load` needs is still loading.
    [[nodiscard]] bool isBlocked(const BackgroundLoad& load) const noexcept;
    // Makes the asset of a load that is read.
    void finishLoad(BackgroundLoad& load);
    // Finishes the load of `handle` now, if it is loading.
    void finishLoadOf(AssetHandle handle);
    template <typename T>
    static Result<detail::ErasedObject> finishWithLoader(AssetRegistry& registry, BackgroundLoad& load);
    template <typename T>
    static Result<void> reloadWithLoader(AssetRegistry& registry, AssetHandle handle);

    void addFallback(detail::AssetTypeId type, std::string_view pathSuffix, detail::ErasedObject fallback);
    // The fallback object for a failed load of `type` at `normalizedPath`, or null.
    [[nodiscard]] const void* findFallback(detail::AssetTypeId type,
                                           std::string_view normalizedPath) const noexcept;

    // Asserts that the calling thread created the registry.
    void assertOwner(std::string_view operation) const;
    void retain(AssetHandle handle) noexcept;
    void release(AssetHandle handle) noexcept;
    [[nodiscard]] bool isReady(AssetHandle handle) const noexcept;
    [[nodiscard]] bool isLoaded(AssetHandle handle) const noexcept;
    [[nodiscard]] bool isLoading(AssetHandle handle) const noexcept;
    [[nodiscard]] AssetId idOf(AssetHandle handle) const noexcept;
    [[nodiscard]] u32 versionOf(AssetHandle handle) const noexcept;
    [[nodiscard]] const void* object(AssetHandle handle, detail::AssetTypeId type) const;

    AssetRegistryConfig m_config;
    // Before the slots, so that the loaders outlive the assets they made.
    std::vector<LoaderEntry> m_loaders;
    // Before the slots, which point to them. Each object is on the heap, so growing the vector moves none.
    std::vector<FallbackEntry> m_fallbacks;
    HandlePool<Slot, AssetTag> m_slots;
    std::unordered_map<AssetId, AssetHandle> m_byId;
    // Slots whose count reached zero since the last endFrame(), and endFrame()'s working list. A slot is in
    // at most one of them, once, so insert() reserves a place in each for every slot and release() never
    // allocates.
    std::vector<AssetHandle> m_unreferenced;
    std::vector<AssetHandle> m_unloading;
    // reloadChanged()'s working list: the slots to check, taken before any reload may add slots.
    std::vector<AssetHandle> m_watched;
    // The thread that loads and unloads (asserted).
    std::thread::id m_owner = std::this_thread::get_id();
    // Guards every slot's `references` and `queued`, m_unreferenced, and the slot table while slots are added
    // or removed: always taken with std::lock_guard. Never held while an asset object is created or
    // destroyed, because those may load or release other assets.
    mutable std::mutex m_referencesMutex;
    AssetLoadProgress m_progress;
    // Read, and waiting for assets they need, in the order they were read.
    std::vector<std::unique_ptr<BackgroundLoad>> m_blocked;
    // Made by the first loadAsync(); last, so that its thread ends before what it uses.
    std::unique_ptr<LoadQueue> m_queue;
};

template <typename T>
void AssetRegistry::registerLoader(std::unique_ptr<AssetLoader<T>> loader) {
    TESERRA_ASSERT(loader != nullptr, "registerLoader() needs a loader");
    const std::span<const std::string_view> extensions = loader->extensions();
    addLoader(detail::assetTypeId<T>(), extensions, std::move(loader));
}

template <typename T>
void AssetRegistry::setFallback(T fallback, std::string_view pathSuffix) {
    addFallback(detail::assetTypeId<T>(), pathSuffix, detail::ErasedObject::make(std::move(fallback)));
}

template <typename T>
Asset<T> AssetRegistry::load(std::string_view virtualPath) {
    std::optional<FileStamps> stamps; // set when this call loads the file, read before the file
    Asset<T> asset = load<T>(virtualPath, [this, virtualPath, &stamps]() -> Result<T> {
        const std::string normalized = normalizeAssetPath(virtualPath);
        stamps = readStamps(normalized);
        TESERRA_TRY_ASSIGN(detail::AssetLoaderBase* const loader,
                           findLoader(detail::assetTypeId<T>(), virtualPath));
        TESERRA_TRY_ASSIGN(const AssetImportSettings settings, readImportSettings(normalized));
        TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes, readForLoader(*loader, virtualPath, settings));
        AssetLoadContext context(*this, normalized, settings);
        return static_cast<AssetLoader<T>*>(loader)->load(context, bytes);
    });
    if (stamps.has_value()) {
        watch(asset.handle(), &reloadWithLoader<T>, *stamps);
    }
    return asset;
}

template <typename T>
Asset<T> AssetRegistry::loadAsync(std::string_view virtualPath, AssetPriority priority) {
    std::string normalized = normalizeAssetPath(virtualPath);
    const AssetId id = idOf(normalized);
    const detail::AssetTypeId type = detail::assetTypeId<T>();
    if (const AssetHandle known = acquire(id, normalized, type); !known.isNull()) {
        return Asset<T>(*this, known);
    }
    const Result<detail::AssetLoaderBase*> loader = findLoader(type, virtualPath);
    if (!loader) {
        return load<T>(virtualPath); // which fails at once
    }
    auto started = std::make_unique<BackgroundLoad>();
    started->path = normalized;
    started->loader = *loader;
    started->finish = &finishWithLoader<T>;
    started->reload = &reloadWithLoader<T>;
    const AssetHandle handle = insert(id, std::move(normalized), type, {});
    started->handle = handle;
    startLoad(std::move(started), priority);
    return Asset<T>(*this, handle);
}

template <typename T>
void AssetPrepareContext::dependsOn(std::string_view virtualPath) const {
    m_dependencies->push_back({.path = std::string(virtualPath),
                               .start = [](AssetRegistry& registry, std::string_view path,
                                           AssetPriority priority, AssetHandle& handle) {
                                   Asset<T> asset = registry.loadAsync<T>(path, priority);
                                   handle = asset.handle();
                                   return detail::ErasedObject::make(std::move(asset));
                               }});
}

template <typename T>
Result<detail::ErasedObject> AssetRegistry::finishWithLoader(AssetRegistry& registry, BackgroundLoad& load) {
    AssetLoadContext context(registry, load.path, load.settings, &load.prepared);
    TESERRA_TRY_ASSIGN(T loaded, static_cast<AssetLoader<T>*>(load.loader)->load(context, load.bytes));
    return detail::ErasedObject::make(std::move(loaded));
}

template <typename T>
Result<void> AssetRegistry::reloadWithLoader(AssetRegistry& registry, AssetHandle handle) {
    // A copy: the loader may load dependencies, which can move the slots.
    const std::string path = registry.m_slots.get(handle).path;
    TESERRA_TRY_ASSIGN(detail::AssetLoaderBase* const found,
                       registry.findLoader(detail::assetTypeId<T>(), path));
    auto* const loader = static_cast<AssetLoader<T>*>(found);
    TESERRA_TRY_ASSIGN(const AssetImportSettings settings, registry.readImportSettings(path));
    TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes, registry.readForLoader(*loader, path, settings));
    AssetLoadContext context(registry, path, settings);
    // The object lives on the heap, so its address survives slots moving.
    if (auto* const asset = static_cast<T*>(registry.m_slots.get(handle).object.get())) {
        return loader->reload(context, bytes, *asset);
    }
    TESERRA_TRY_ASSIGN(T loaded, loader->load(context, bytes));
    registry.m_slots.get(handle).object = detail::ErasedObject::make(std::move(loaded));
    return {};
}

template <typename T>
Asset<T> AssetLoadContext::load(std::string_view virtualPath) {
    return m_registry->load<T>(virtualPath);
}

template <typename T, typename Create>
    requires std::invocable<Create&> && std::same_as<std::invoke_result_t<Create&>, Result<T>>
Asset<T> AssetLoadContext::load(std::string_view virtualPath, Create&& create) {
    return m_registry->load<T>(virtualPath, std::forward<Create>(create));
}

template <typename T, typename Create>
    requires std::invocable<Create&> && std::same_as<std::invoke_result_t<Create&>, Result<T>>
Asset<T> AssetRegistry::load(std::string_view virtualPath, Create&& create) {
    std::string normalized = normalizeAssetPath(virtualPath);
    const AssetId id = idOf(normalized);
    const detail::AssetTypeId type = detail::assetTypeId<T>();
    if (const AssetHandle loaded = acquire(id, normalized, type); !loaded.isNull()) {
        Asset<T> asset(*this, loaded);
        finishLoadOf(loaded);
        return asset;
    }
    Result<T> created = std::invoke(create);
    detail::ErasedObject object;
    if (created) {
        object = detail::ErasedObject::make(std::move(*created));
    } else {
        logFailure(normalized, created.error());
    }
    return Asset<T>(*this, insert(id, std::move(normalized), type, std::move(object)));
}

template <typename T>
Asset<T>::Asset(const Asset& other) noexcept
    : m_registry(other.m_registry), m_handle(other.m_handle) {
    if (m_registry != nullptr) {
        m_registry->retain(m_handle);
    }
}

template <typename T>
Asset<T>& Asset<T>::operator=(const Asset& other) noexcept {
    if (this == &other) {
        return *this;
    }
    Asset copy(other);
    std::swap(m_registry, copy.m_registry);
    std::swap(m_handle, copy.m_handle);
    return *this;
}

template <typename T>
Asset<T>& Asset<T>::operator=(Asset&& other) noexcept {
    Asset moved(std::move(other));
    std::swap(m_registry, moved.m_registry);
    std::swap(m_handle, moved.m_handle);
    return *this;
}

template <typename T>
Asset<T>::~Asset() {
    if (m_registry != nullptr) {
        m_registry->release(m_handle);
    }
}

template <typename T>
bool Asset<T>::isReady() const noexcept {
    return m_registry != nullptr && m_registry->isReady(m_handle);
}

template <typename T>
bool Asset<T>::isLoaded() const noexcept {
    return m_registry != nullptr && m_registry->isLoaded(m_handle);
}

template <typename T>
bool Asset<T>::isLoading() const noexcept {
    return m_registry != nullptr && m_registry->isLoading(m_handle);
}

template <typename T>
const T& Asset<T>::get() const {
    TESERRA_ASSERT(m_registry != nullptr, "Asset::get() on a null asset");
    return *static_cast<const T*>(m_registry->object(m_handle, detail::assetTypeId<T>()));
}

template <typename T>
T& Asset<T>::edit() const {
    TESERRA_ASSERT(isLoaded(), "Asset::edit() needs a loaded asset, not a null asset or a fallback");
    // The registry owns the object as a T; get() only hands it out as const.
    return const_cast<T&>(get()); // NOLINT(cppcoreguidelines-pro-type-const-cast)
}

template <typename T>
AssetId Asset<T>::id() const noexcept {
    return m_registry != nullptr ? m_registry->idOf(m_handle) : AssetId{};
}

template <typename T>
u32 Asset<T>::version() const noexcept {
    return m_registry != nullptr ? m_registry->versionOf(m_handle) : 0;
}

} // namespace teserra::assets
