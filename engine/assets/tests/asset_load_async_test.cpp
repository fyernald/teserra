// Loads in the background (#967): loadAsync() returns before anything is read, the loading thread reads and
// prepares, and finishLoads() makes the asset with the result a load() has. Dropped, repeated and failed
// loads, priorities, dependencies and the end of the registry.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/image.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/assets/pack_file.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/result.hpp>
#include <teserra/test/assert.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>
#include <teserra/test/png.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::assets;

namespace {

std::string textOf(std::span<const std::byte> bytes) {
    std::string text;
    text.reserve(bytes.size());
    for (const std::byte byte : bytes) {
        text.push_back(static_cast<char>(byte));
    }
    return text;
}

struct Note {
    std::string text;
    std::thread::id preparedOn{};
    std::thread::id madeOn{};
};

// What the loaders of a test share: a gate that holds prepare(), and what they did.
struct Desk {
    std::mutex gate;
    std::atomic<int> preparing{0};
    std::mutex orderMutex;
    std::vector<std::string> order; // the paths prepared

    std::vector<std::string> prepared() {
        const std::lock_guard lock(orderMutex);
        return order;
    }

    // Waits until prepare() was entered `count` times.
    void waitUntilPreparing(int count) const {
        while (preparing.load() < count) {
            std::this_thread::yield();
        }
    }
};

// Text files. "bad" fails in prepare(), "worse" in load().
class NoteLoader final : public AssetLoader<Note> {
public:
    explicit NoteLoader(Desk& desk) noexcept
        : m_desk(&desk) {}

    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }

    [[nodiscard]] Result<PreparedAsset> prepare(const AssetPrepareContext& context,
                                                std::span<const std::byte> bytes) const override {
        ++m_desk->preparing;
        const std::lock_guard held(m_desk->gate);
        {
            const std::lock_guard lock(m_desk->orderMutex);
            m_desk->order.emplace_back(context.path());
        }
        if (textOf(bytes) == "bad") {
            return fail(ErrorCode::InvalidData, Module::Game, "It is bad");
        }
        return PreparedAsset::make(Note{.text = textOf(bytes), .preparedOn = std::this_thread::get_id()});
    }

    [[nodiscard]] Result<Note> load(AssetLoadContext& context, std::span<const std::byte> bytes) override {
        Note note;
        if (const Note* const prepared = context.prepared<Note>()) {
            CHECK(context.prepared<int>() == nullptr);
            note = *prepared;
        } else {
            note.text = textOf(bytes);
        }
        if (note.text == "worse") {
            return fail(ErrorCode::InvalidData, Module::Game, "It is worse");
        }
        note.madeOn = std::this_thread::get_id();
        return note;
    }

    [[nodiscard]] Result<void> reload(AssetLoadContext& /*context*/, std::span<const std::byte> bytes,
                                      Note& asset) override {
        asset.text = textOf(bytes);
        return {};
    }

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"note"};
    Desk* m_desk;
};

// A file with the path of a note, its dependency.
struct Folder {
    Asset<Note> note;
    Asset<Folder> inner; // instead of a note, when the path is one of a folder
};

class FolderLoader final : public AssetLoader<Folder> {
public:
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }

    // Names its dependency when it is "declared", and not when it is a plain folder.
    [[nodiscard]] Result<PreparedAsset> prepare(const AssetPrepareContext& context,
                                                std::span<const std::byte> bytes) const override {
        if (context.path().find("declared") != std::string_view::npos) {
            const std::string path = textOf(bytes);
            path.ends_with(".folder") ? context.dependsOn<Folder>(path) : context.dependsOn<Note>(path);
        }
        return PreparedAsset{};
    }

    [[nodiscard]] Result<Folder> load(AssetLoadContext& context, std::span<const std::byte> bytes) override {
        const std::string path = textOf(bytes);
        if (path.ends_with(".folder")) {
            return Folder{.note = {}, .inner = context.load<Folder>(path)};
        }
        return Folder{.note = context.load<Note>(path), .inner = {}};
    }

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"folder"};
};

struct Fixture {
    explicit Fixture(bool thread = true)
        : assets({.mounts = &mounts, .loadingThread = thread}) {
        REQUIRE(mounts.mount("assets", "/game/assets").has_value());
        assets.registerLoader<Note>(std::make_unique<NoteLoader>(desk));
        assets.registerLoader<Folder>(std::make_unique<FolderLoader>());
        for (const std::string_view name : {"a", "b", "c", "d"}) {
            files.addTextFile("/game/assets/" + std::string(name) + ".note", "text " + std::string(name));
        }
    }

    // Finishes loads as frames do, until none is left.
    usize runFrames() {
        usize finished = 0;
        while (!assets.loadProgress().isDone()) {
            finished += assets.finishLoads(std::chrono::nanoseconds{0});
            std::this_thread::yield();
        }
        return finished;
    }

    test::MemoryFileSystem files;
    MountTable mounts{files};
    Desk desk;
    AssetRegistry assets;
};

usize count(const test::LogCapture& log, std::string_view text) {
    usize found = 0;
    for (const test::CapturedLog& record : log.records()) {
        found += record.message.find(text) != std::string::npos ? 1U : 0U;
    }
    return found;
}

} // namespace

TEST_CASE("loadAsync: prepares on another thread and makes the asset on this one", "[assets][async]") {
    Fixture fixture;
    std::unique_lock held(fixture.desk.gate);
    const Asset<Note> note = fixture.assets.loadAsync<Note>("assets://a.note");
    CHECK(note.isLoading());
    CHECK_FALSE(note.isReady());
    CHECK_FALSE(note.isLoaded());
    CHECK_FALSE(note.isNull());
    CHECK(fixture.assets.finishLoads(std::chrono::seconds{1}) == 0); // nothing is read: it does not wait
    fixture.assets.forEach([](const AssetInfo& info) { CHECK(info.state == AssetState::Loading); });

    held.unlock();
    CHECK(fixture.runFrames() == 1);
    CHECK_FALSE(note.isLoading());
    REQUIRE(note.isLoaded());
    CHECK(note.get().text == "text a");
    CHECK(note.get().madeOn == std::this_thread::get_id());
    CHECK(note.get().preparedOn != std::this_thread::get_id());
    CHECK(note.get().preparedOn != std::thread::id{});
    // The same slot from now on.
    CHECK(fixture.assets.load<Note>("assets://a.note") == note);
    CHECK(fixture.assets.loadAsync<Note>("assets://a.note") == note);
    CHECK(fixture.assets.loadProgress().isDone());
}

TEST_CASE("loadAsync: without a loading thread finishLoads() reads, one asset for a spent budget",
          "[assets][async]") {
    Fixture fixture(false);
    const Asset<Note> first = fixture.assets.loadAsync<Note>("assets://a.note");
    const Asset<Note> second = fixture.assets.loadAsync<Note>("assets://b.note");
    CHECK(fixture.files.reads().empty());
    CHECK(fixture.assets.finishLoads(std::chrono::nanoseconds{0}) == 1);
    CHECK(first.isLoaded());
    CHECK(second.isLoading());
    CHECK(fixture.assets.finishLoads(std::chrono::nanoseconds{0}) == 1);
    CHECK(second.get().preparedOn == std::this_thread::get_id());
    CHECK(fixture.assets.finishLoads(std::chrono::nanoseconds{0}) == 0);
}

TEST_CASE("loadAsync: progress counts the loads since none was left", "[assets][async]") {
    Fixture fixture(false);
    CHECK(fixture.assets.loadProgress().fraction() == 1.0F);
    const Asset<Note> a = fixture.assets.loadAsync<Note>("assets://a.note");
    const Asset<Note> b = fixture.assets.loadAsync<Note>("assets://b.note");
    CHECK(fixture.assets.loadProgress().total == 2);
    CHECK(fixture.assets.loadProgress().fraction() == 0.0F);
    fixture.assets.finishLoads(std::chrono::nanoseconds{0});
    CHECK(fixture.assets.loadProgress().fraction() == 0.5F);
    fixture.assets.waitForLoads();
    CHECK(fixture.assets.loadProgress().isDone());
    const Asset<Note> c = fixture.assets.loadAsync<Note>("assets://c.note");
    CHECK(fixture.assets.loadProgress().total == 1);
    CHECK(fixture.assets.loadProgress().finished == 0);
    fixture.assets.waitForLoads();
}

TEST_CASE("loadAsync: a higher priority is read first", "[assets][async]") {
    Fixture fixture(false);
    const std::array<Asset<Note>, 4> notes{
        fixture.assets.loadAsync<Note>("assets://a.note", AssetPriority::Low),
        fixture.assets.loadAsync<Note>("assets://b.note"),
        fixture.assets.loadAsync<Note>("assets://c.note", AssetPriority::High),
        fixture.assets.loadAsync<Note>("assets://d.note"),
    };
    fixture.assets.waitForLoads();
    CHECK(fixture.desk.prepared() == std::vector<std::string>{"assets://c.note", "assets://b.note",
                                                              "assets://d.note", "assets://a.note"});
}

TEST_CASE("load() of an asset that is loading finishes it at once, wherever it is", "[assets][async]") {
    Fixture fixture;
    std::unique_lock held(fixture.desk.gate);
    const Asset<Note> reading = fixture.assets.loadAsync<Note>("assets://a.note");
    const Asset<Note> waiting = fixture.assets.loadAsync<Note>("assets://b.note");
    fixture.desk.waitUntilPreparing(1); // a is being read, b waits behind it
    held.unlock();
    CHECK(fixture.assets.load<Note>("assets://b.note") == waiting);
    CHECK(waiting.isLoaded());
    CHECK(fixture.assets.load<Note>("assets://a.note") == reading);
    CHECK(reading.isLoaded());
    CHECK(fixture.assets.loadProgress().isDone());
    CHECK(fixture.desk.prepared().size() == 2); // each once
}

TEST_CASE("loadAsync: a failure is logged once and gives the fallback, as with load()", "[assets][async]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/bad.note", "bad");
    fixture.files.addTextFile("/game/assets/worse.note", "worse");
    const test::LogCapture log;
    const Asset<Note> bad = fixture.assets.loadAsync<Note>("assets://bad.note");
    const Asset<Note> worse = fixture.assets.loadAsync<Note>("assets://worse.note");
    const Asset<Note> missing = fixture.assets.loadAsync<Note>("assets://missing.note");
    fixture.assets.setFallback(Note{.text = "fallback"});
    CHECK_FALSE(bad.isReady()); // no fallback while it may still load
    fixture.assets.waitForLoads();
    for (const Asset<Note>* const note : {&bad, &worse, &missing}) {
        REQUIRE(note->isFallback());
        CHECK(note->get().text == "fallback");
    }
    CHECK(count(log, "Cannot load 'assets://bad.note'") == 1);
    CHECK(count(log, "Cannot load 'assets://worse.note'") == 1);
    CHECK(count(log, "Cannot load 'assets://missing.note'") == 1);

    // No loader reads it: it fails at once.
    const Asset<Note> unknown = fixture.assets.loadAsync<Note>("assets://a.xyz");
    CHECK_FALSE(unknown.isLoading());
    CHECK(unknown.isFallback());
}

TEST_CASE("loadAsync: a dropped load is cancelled, waiting or being read", "[assets][async]") {
    Fixture fixture;
    std::unique_lock held(fixture.desk.gate);
    Asset<Note> reading = fixture.assets.loadAsync<Note>("assets://a.note");
    Asset<Note> waiting = fixture.assets.loadAsync<Note>("assets://b.note");
    const Asset<Note> kept = fixture.assets.loadAsync<Note>("assets://c.note");
    fixture.desk.waitUntilPreparing(1);
    reading = {};
    waiting = {};
    fixture.assets.endFrame();
    CHECK(fixture.assets.size() == 1);
    CHECK(fixture.assets.loadProgress().finished == 2);
    // Asked for again while the first read of it goes on: a load of its own.
    const Asset<Note> again = fixture.assets.loadAsync<Note>("assets://a.note");
    held.unlock();
    fixture.assets.waitForLoads();
    CHECK(kept.isLoaded());
    CHECK(again.isLoaded());
    CHECK(fixture.assets.size() == 2);
    CHECK(fixture.desk.prepared() ==
          std::vector<std::string>{"assets://a.note", "assets://c.note", "assets://a.note"});
}

TEST_CASE("loadAsync: a dependency that is loading too is finished for the asset that needs it",
          "[assets][async]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/x.folder", "assets://d.note");
    const Asset<Folder> folder = fixture.assets.loadAsync<Folder>("assets://x.folder", AssetPriority::High);
    const Asset<Note> note = fixture.assets.loadAsync<Note>("assets://d.note");
    fixture.assets.waitForLoads();
    REQUIRE(folder.isLoaded());
    CHECK(folder.get().note == note);
    CHECK(note.isLoaded());
    CHECK(fixture.desk.prepared().size() == 1);
}

TEST_CASE(
    "loadAsync: a dependency that prepare() names is loaded in the background, and the asset waits for it",
    "[assets][async][dependencies]") {
    const bool thread = GENERATE(true, false);
    Fixture fixture(thread);
    // A folder in a folder: two levels.
    fixture.files.addTextFile("/game/assets/outer_declared.folder", "assets://inner_declared.folder");
    fixture.files.addTextFile("/game/assets/inner_declared.folder", "assets://d.note");
    std::unique_lock held(fixture.desk.gate, std::defer_lock);
    const Asset<Folder> outer = fixture.assets.loadAsync<Folder>("assets://outer_declared.folder");
    if (thread) {
        held.lock();
        while (fixture.desk.preparing.load() == 0) {
            fixture.assets.finishLoads(std::chrono::nanoseconds{0});
            std::this_thread::yield();
        }
        CHECK(outer.isLoading()); // the note is being read, and the frame goes on
        CHECK(fixture.assets.finishLoads(std::chrono::nanoseconds{0}) == 0);
        CHECK(fixture.assets.loadProgress().total == 3);
        held.unlock();
    }
    CHECK(fixture.runFrames() == 3);
    REQUIRE(outer.isLoaded());
    REQUIRE(outer.get().inner.isLoaded());
    const Asset<Note> note = outer.get().inner.get().note;
    REQUIRE(note.isLoaded());
    CHECK((note.get().preparedOn != std::this_thread::get_id()) == thread);
    CHECK(fixture.assets.size() == 3);
}

TEST_CASE("loadAsync: a named dependency that fails gives its fallback", "[assets][async][dependencies]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/declared.folder", "assets://missing.note");
    fixture.assets.setFallback(Note{.text = "fallback"});
    const test::LogCapture log;
    const Asset<Folder> folder = fixture.assets.loadAsync<Folder>("assets://declared.folder");
    fixture.assets.waitForLoads();
    REQUIRE(folder.isLoaded());
    CHECK(folder.get().note.isFallback());
    CHECK(count(log, "Cannot load 'assets://missing.note'") == 1);
}

TEST_CASE("loadAsync: dropping an asset that waits for a dependency drops both, and load() does not wait",
          "[assets][async][dependencies]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/declared.folder", "assets://d.note");
    std::unique_lock held(fixture.desk.gate);
    Asset<Folder> folder = fixture.assets.loadAsync<Folder>("assets://declared.folder");
    while (fixture.desk.preparing.load() == 0) {
        fixture.assets.finishLoads(std::chrono::nanoseconds{0});
        std::this_thread::yield();
    }
    SECTION("dropped") {
        folder = {};
        fixture.assets.endFrame();
        CHECK(fixture.assets.size() == 0);
        CHECK(fixture.assets.loadProgress().isDone());
        held.unlock();
    }
    SECTION("the registry ends first") {
        folder = {};
        held.unlock();
    }
    SECTION("loaded now") {
        held.unlock();
        CHECK(fixture.assets.load<Folder>("assets://declared.folder") == folder);
        REQUIRE(folder.isLoaded());
        CHECK(folder.get().note.isLoaded());
        CHECK(fixture.assets.loadProgress().isDone());
        CHECK(fixture.desk.prepared().size() == 1);
    }
}

#if TESERRA_ENABLE_ASSERTS

TEST_CASE("loadAsync: a dependency cycle asserts and does not hang",
          "[assets][async][dependencies][validation]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/x_declared.folder", "assets://y_declared.folder");
    fixture.files.addTextFile("/game/assets/y_declared.folder", "assets://x_declared.folder");
    const Asset<Folder> x = fixture.assets.loadAsync<Folder>("assets://x_declared.folder");
    CHECK(
        test::requireAssert([&] { fixture.assets.waitForLoads(); }).message().find("(a dependency cycle)") !=
        std::string::npos);
}

#endif

TEST_CASE("loadAsync: the asset is reloaded when its file changes", "[assets][async]") {
    Fixture fixture;
    const Asset<Note> note = fixture.assets.loadAsync<Note>("assets://a.note");
    fixture.assets.waitForLoads();
    fixture.files.addTextFile("/game/assets/a.note", "new text");
    CHECK(fixture.assets.reloadChanged() == 0); // it settles first
    CHECK(fixture.assets.reloadChanged() == 1);
    CHECK(note.get().text == "new text");
}

TEST_CASE("AssetRegistry: ends while assets are loading", "[assets][async]") {
    Fixture fixture;
    for (int round = 0; round < 20; ++round) {
        AssetRegistry assets({.mounts = &fixture.mounts});
        assets.registerLoader<Note>(std::make_unique<NoteLoader>(fixture.desk));
        for (const std::string_view path : {"assets://a.note", "assets://b.note", "assets://c.note"}) {
            static_cast<void>(assets.loadAsync<Note>(path));
        }
    }
    SUCCEED("no hang and no leak");
}

TEST_CASE("loadAsync: an image is decoded by the loading thread", "[assets][async][image]") {
    Fixture fixture;
    fixture.assets.registerLoader<ImageData>(std::make_unique<ImageLoader>());
    const std::vector<u8> samples(usize{8} * 4 * 4, u8{200});
    const std::vector<std::byte> pixels(samples.size(), std::byte{200});
    fixture.files.addFile("/game/assets/i.png", test::writePng(8, 4, test::PngColor::Rgba, samples));
    fixture.files.addTextFile("/game/assets/broken.png", "not a png");
    const Asset<ImageData> image = fixture.assets.loadAsync<ImageData>("assets://i.png");
    const Asset<ImageData> broken = fixture.assets.loadAsync<ImageData>("assets://broken.png");
    fixture.assets.waitForLoads();
    REQUIRE(image.isLoaded());
    CHECK(image.get().width == 8);
    CHECK(image.get().height == 4);
    CHECK(image.get().pixels == pixels);
    CHECK_FALSE(broken.isReady());
}

TEST_CASE("MountTable: two threads read a directory and a pack while another is mounted",
          "[assets][async][mounts]") {
    Fixture fixture;
    const std::string text(5000, 'x');
    std::vector<std::byte> bytes(text.size(), std::byte{'x'});
    const std::array<PackInput, 2> inputs{
        {{.path = "one.note", .bytes = bytes}, {.path = "two.note", .bytes = bytes, .compress = false}}};
    const Result<std::vector<std::byte>> pack = writePack(inputs);
    REQUIRE(pack.has_value());
    fixture.files.addFile("/game/p.tpak", pack.value_or(std::vector<std::byte>{}));
    REQUIRE(fixture.mounts.mountPack("pack", "/game/p.tpak").has_value());

    std::vector<Asset<Note>> notes;
    for (const std::string_view path : {"pack://one.note", "pack://two.note", "assets://a.note"}) {
        notes.push_back(fixture.assets.loadAsync<Note>(path));
    }
    for (int i = 0; i < 200; ++i) {
        const auto read = fixture.mounts.readFile("pack://two.note");
        REQUIRE(read.has_value());
        REQUIRE(read.value_or(std::vector<std::byte>{}) == bytes);
        REQUIRE(fixture.mounts.mount("extra", "/game/extra").has_value());
        REQUIRE(fixture.mounts.unmount("extra"));
    }
    fixture.assets.waitForLoads();
    CHECK(notes[0].get().text == text);
    CHECK(notes[1].get().text == text);
    CHECK(notes[2].get().text == "text a");
}
