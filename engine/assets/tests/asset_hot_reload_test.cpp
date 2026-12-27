// Hot reload (#139): AssetRegistry::reloadChanged() loads again the assets whose file or sidecar changed and
// then settled, through their loader's reload(), keeps an asset as it was when its reload fails, waits for a
// missing file, and replaces a fallback once the file loads. reload(id) does the same at once.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/image.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/result.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>
#include <teserra/test/png.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::assets;

namespace {

// A text asset that remembers its import settings.
struct Note {
    std::string text;
    bool srgb = true;
};

std::string textOf(std::span<const std::byte> bytes) {
    std::string text(bytes.size(), '\0');
    std::ranges::transform(bytes, text.begin(), [](std::byte byte) { return static_cast<char>(byte); });
    return text;
}

// Loads .note files; an empty file is an error. Reloads in place unless made without reload support.
class NoteLoader final : public AssetLoader<Note> {
public:
    explicit NoteLoader(bool canReload = true) noexcept
        : m_canReload(canReload) {}

    [[nodiscard]] std::string_view typeName() const override { return "Note"; }
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }

    [[nodiscard]] Result<Note> load(AssetLoadContext& context, std::span<const std::byte> bytes) override {
        ++loads;
        if (bytes.empty()) {
            return fail(ErrorCode::InvalidData, Module::Game, "The note is empty");
        }
        return Note{.text = textOf(bytes), .srgb = context.settings().srgb};
    }

    [[nodiscard]] Result<void> reload(AssetLoadContext& context, std::span<const std::byte> bytes,
                                      Note& asset) override {
        if (!m_canReload) {
            return AssetLoader<Note>::reload(context, bytes, asset);
        }
        ++reloads;
        TESERRA_TRY_ASSIGN(Note note, load(context, bytes));
        asset = std::move(note);
        return {};
    }

    int loads = 0;
    int reloads = 0;

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"note"};
    bool m_canReload;
};

struct Fixture {
    explicit Fixture(bool canReload = true) {
        REQUIRE(mounts.mount("assets", "/game/assets"));
        auto created = std::make_unique<NoteLoader>(canReload);
        loader = created.get();
        registry.registerLoader<Note>(std::move(created));
    }

    test::MemoryFileSystem files;
    MountTable mounts{files};
    AssetRegistry registry{{.mounts = &mounts}};
    NoteLoader* loader = nullptr;
};

usize logsMentioning(const test::LogCapture& logs, LogLevel level, std::string_view text) {
    return static_cast<usize>(std::ranges::count_if(logs.records(), [&](const test::CapturedLog& record) {
        return record.level == level && record.message.find(text) != std::string::npos;
    }));
}

} // namespace

TEST_CASE("Hot reload: a changed file is reloaded in place once it has settled", "[assets][hot_reload]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/hello.note", "hello");
    const Asset<Note> note = fixture.registry.load<Note>("assets://hello.note");
    REQUIRE(note.isLoaded());
    const Note* const address = &note.get();
    CHECK(note.version() == 0);
    CHECK(fixture.registry.reloadChanged() == 0); // nothing changed

    fixture.files.addTextFile("/game/assets/hello.note", "hello again");
    CHECK(fixture.registry.reloadChanged() == 0); // changed: wait one call for the write to finish
    CHECK(note.get().text == "hello");
    const test::LogCapture logs;
    CHECK(fixture.registry.reloadChanged() == 1);
    CHECK(note.get().text == "hello again");
    CHECK(&note.get() == address);
    CHECK(note.version() == 1);
    CHECK(fixture.loader->reloads == 1);
    CHECK(logsMentioning(logs, LogLevel::Info, "Reloaded 'assets://hello.note'") == 1);

    CHECK(fixture.registry.reloadChanged() == 0); // read once per change
    CHECK(fixture.loader->reloads == 1);

    SECTION("a file that keeps changing is read when it stops") {
        fixture.files.addTextFile("/game/assets/hello.note", "one");
        CHECK(fixture.registry.reloadChanged() == 0);
        fixture.files.addTextFile("/game/assets/hello.note", "two");
        CHECK(fixture.registry.reloadChanged() == 0);
        CHECK(fixture.registry.reloadChanged() == 1);
        CHECK(note.get().text == "two");
        CHECK(note.version() == 2);
    }
    SECTION("a changed sidecar reloads the asset with its new settings") {
        fixture.files.addTextFile("/game/assets/hello.note.tmeta", R"({"srgb": false})");
        CHECK(fixture.registry.reloadChanged() == 0);
        CHECK(fixture.registry.reloadChanged() == 1);
        CHECK_FALSE(note.get().srgb);
        CHECK(note.version() == 2);
    }
    SECTION("an old .asset.json sidecar is watched too") {
        fixture.files.addTextFile("/game/assets/hello.note.asset.json", R"({"srgb": false})");
        CHECK(fixture.registry.reloadChanged() == 0);
        CHECK(fixture.registry.reloadChanged() == 1);
        CHECK_FALSE(note.get().srgb);
        CHECK(note.version() == 2);
    }
}

TEST_CASE("Hot reload: a failed reload keeps the asset and is logged once", "[assets][hot_reload]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/hello.note", "hello");
    const Asset<Note> note = fixture.registry.load<Note>("assets://hello.note");
    const test::LogCapture logs;

    fixture.files.addTextFile("/game/assets/hello.note", "");
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(note.get().text == "hello");
    CHECK(note.version() == 0);
    CHECK(logsMentioning(logs, LogLevel::Warn, "Cannot reload 'assets://hello.note'") == 1);
    CHECK(logsMentioning(logs, LogLevel::Warn, "The note is empty") == 1);

    // Fixing the file reloads it.
    fixture.files.addTextFile("/game/assets/hello.note", "fixed");
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(fixture.registry.reloadChanged() == 1);
    CHECK(note.get().text == "fixed");
    CHECK(note.version() == 1);
}

TEST_CASE("Hot reload: a missing file is waited for", "[assets][hot_reload]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/hello.note", "hello");
    const Asset<Note> note = fixture.registry.load<Note>("assets://hello.note");

    // Editors may delete a file before writing it again.
    REQUIRE(fixture.files.removeFile("/game/assets/hello.note").has_value());
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(note.get().text == "hello");

    fixture.files.addTextFile("/game/assets/hello.note", "back");
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(fixture.registry.reloadChanged() == 1);
    CHECK(note.get().text == "back");
}

TEST_CASE("Hot reload: a failed load is loaded once the file is fixed, replacing the fallback",
          "[assets][hot_reload]") {
    Fixture fixture;
    fixture.registry.setFallback(Note{.text = "fallback"});
    const test::LogCapture logs;
    const Asset<Note> missing = fixture.registry.load<Note>("assets://later.note");
    REQUIRE(missing.isFallback());
    CHECK(fixture.registry.reloadChanged() == 0);

    fixture.files.addTextFile("/game/assets/later.note", "");
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(fixture.registry.reloadChanged() == 0); // empty: still the fallback
    CHECK(missing.isFallback());

    fixture.files.addTextFile("/game/assets/later.note", "here now");
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(fixture.registry.reloadChanged() == 1);
    CHECK(missing.isLoaded());
    CHECK(missing.get().text == "here now");
    CHECK(missing.version() == 1);
    CHECK(fixture.loader->reloads == 0); // loaded, not reloaded: there was nothing to update
}

TEST_CASE("Hot reload: loaders reload only when they say they can", "[assets][hot_reload]") {
    Fixture fixture(false);
    fixture.files.addTextFile("/game/assets/hello.note", "hello");
    const Asset<Note> note = fixture.registry.load<Note>("assets://hello.note");
    const test::LogCapture logs;

    fixture.files.addTextFile("/game/assets/hello.note", "changed");
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(note.get().text == "hello");
    CHECK(logsMentioning(logs, LogLevel::Warn, "Note assets are not reloaded") == 1);

    const Result<void> forced = fixture.registry.reload(note.id());
    REQUIRE_FALSE(forced);
    CHECK(forced.error().code == ErrorCode::Unsupported);
}

TEST_CASE("Hot reload: reload(id) reloads at once; assets made in code are never checked",
          "[assets][hot_reload]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/hello.note", "hello");
    const Asset<Note> note = fixture.registry.load<Note>("assets://hello.note");
    fixture.files.addTextFile("/game/assets/hello.note", "now");
    REQUIRE(fixture.registry.reload(note.id()));
    CHECK(note.get().text == "now");
    CHECK(note.version() == 1);
    CHECK(fixture.registry.reloadChanged() == 0); // the change was read already
    CHECK(fixture.registry.reloadChanged() == 0);

    // A file at the path of an asset made in code is not its source.
    fixture.files.addTextFile("/game/assets/made.note", "file");
    const Asset<Note> made =
        fixture.registry.load<Note>("assets://made.note", [] { return Result<Note>(Note{.text = "code"}); });
    fixture.files.addTextFile("/game/assets/made.note", "file changed");
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(made.get().text == "code");
    const Result<void> forced = fixture.registry.reload(made.id());
    REQUIRE_FALSE(forced);
    CHECK(forced.error().code == ErrorCode::Unsupported);

    const Result<void> unknown = fixture.registry.reload(AssetId{.value = 42});
    REQUIRE_FALSE(unknown);
    CHECK(unknown.error().code == ErrorCode::NotFound);
    CHECK(Asset<Note>{}.version() == 0);
}

TEST_CASE("Hot reload: ImageLoader reloads images in place", "[assets][hot_reload]") {
    test::MemoryFileSystem files;
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));
    AssetRegistry registry{{.mounts = &mounts}};
    registry.registerLoader<ImageData>(std::make_unique<ImageLoader>());
    const std::array<u8, 4> red{255, 0, 0, 255};
    const std::array<u8, 8> blueGreen{0, 0, 255, 255, 0, 255, 0, 255};
    files.addFile("/game/assets/image.png", test::writePng(1, 1, test::PngColor::Rgba, red));
    const Asset<ImageData> image = registry.load<ImageData>("assets://image.png");
    REQUIRE(image.isLoaded());

    files.addFile("/game/assets/image.png", test::writePng(2, 1, test::PngColor::Rgba, blueGreen));
    CHECK(registry.reloadChanged() == 0);
    CHECK(registry.reloadChanged() == 1);
    CHECK(image.get().width == 2);
    CHECK(image.get().pixels.size() == 8);
    CHECK(std::to_integer<u8>(image.get().pixels[2]) == 255);
}
