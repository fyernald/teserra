// Import settings: an asset without a sidecar loads with the defaults; a <file>.tmeta sidecar's settings
// reach the loader, and an old <file>.asset.json when there is no .tmeta; unknown keys are one warning; a
// malformed sidecar fails the load with its path; a loader that reads its file in parts for some settings
// gets no bytes for them.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/log.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <string_view>

using namespace teserra;
using namespace teserra::assets;

namespace {

// An asset that records the import settings its loader saw.
struct SettingsProbe {
    AssetImportSettings settings;
};

class SettingsProbeLoader final : public AssetLoader<SettingsProbe> {
public:
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<SettingsProbe> load(AssetLoadContext& context, std::span<const std::byte>) override {
        return SettingsProbe{.settings = context.settings()};
    }

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"probe"};
};

// An asset that a loader made from the bytes it got, or from the file it opened when its settings stream it.
struct Track {
    usize bytesGiven = 0;
    u64 openedSize = 0;
};

class TrackLoader final : public AssetLoader<Track> {
public:
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] bool readsWholeFile(const AssetImportSettings& settings) const override {
        return !settings.stream;
    }
    [[nodiscard]] Result<Track> load(AssetLoadContext& context, std::span<const std::byte> bytes) override {
        Track track{.bytesGiven = bytes.size()};
        if (context.settings().stream) {
            TESERRA_TRY_ASSIGN(const std::unique_ptr<platform::FileReader> reader,
                               context.openRead(context.path()));
            track.openedSize = reader->size();
        }
        return track;
    }

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"track"};
};

struct Fixture {
    Fixture() {
        REQUIRE(mounts.mount("assets", "/game/assets"));
        registry.registerLoader<SettingsProbe>(std::make_unique<SettingsProbeLoader>());
        registry.registerLoader<Track>(std::make_unique<TrackLoader>());
        files.addTextFile("/game/assets/a.probe", "data");
    }

    test::MemoryFileSystem files;
    MountTable mounts{files};
    AssetRegistry registry{{.mounts = &mounts}};
};

usize logsMentioning(const test::LogCapture& logs, LogLevel level, std::string_view text) {
    return static_cast<usize>(std::ranges::count_if(logs.records(), [&](const test::CapturedLog& record) {
        return record.level == level && record.message.find(text) != std::string::npos;
    }));
}

} // namespace

TEST_CASE("Import settings: without a sidecar the loader sees the defaults", "[assets][import]") {
    Fixture fixture;
    const Asset<SettingsProbe> probe = fixture.registry.load<SettingsProbe>("assets://a.probe");
    REQUIRE(probe.isLoaded());
    CHECK(probe.get().settings == AssetImportSettings{});
    CHECK(probe.get().settings.srgb);
    CHECK_FALSE(probe.get().settings.mipmaps);
    CHECK_FALSE(probe.get().settings.stream);
    CHECK(importSettingsPath("assets://a.probe") == "assets://a.probe.tmeta");
}

TEST_CASE("Import settings: a sidecar's settings reach the loader", "[assets][import]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/a.probe.tmeta",
                              R"({"srgb": false, "mipmaps": true, "stream": true})");
    const test::LogCapture logs;
    const Asset<SettingsProbe> probe = fixture.registry.load<SettingsProbe>("assets://a.probe");
    REQUIRE(probe.isLoaded());
    CHECK(probe.get().settings == AssetImportSettings{.srgb = false, .mipmaps = true, .stream = true});
    CHECK(logsMentioning(logs, LogLevel::Warn, "") == 0);
}

TEST_CASE("Import settings: a loop start in frames", "[assets][import]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/a.probe.tmeta", R"({"stream": true, "loopStart": 529200})");
    const Asset<SettingsProbe> probe = fixture.registry.load<SettingsProbe>("assets://a.probe");
    REQUIRE(probe.isLoaded());
    CHECK(probe.get().settings.loopStart == 529'200);
    CHECK(AssetImportSettings{}.loopStart == 0);
}

TEST_CASE("Import settings: a loader that reads its file in parts gets no bytes and opens it",
          "[assets][import]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/day.track", "0123456789");
    fixture.files.addTextFile("/game/assets/night.track", "0123456789");
    fixture.files.addTextFile("/game/assets/night.track.tmeta", R"({"stream": true})");

    const Asset<Track> whole = fixture.registry.load<Track>("assets://day.track");
    REQUIRE(whole.isLoaded());
    CHECK(whole.get().bytesGiven == 10);
    CHECK(whole.get().openedSize == 0);

    const Asset<Track> streamed = fixture.registry.load<Track>("assets://night.track");
    REQUIRE(streamed.isLoaded());
    CHECK(streamed.get().bytesGiven == 0);
    CHECK(streamed.get().openedSize == 10);
    // The sidecar was read whole, the streamed file never was.
    CHECK(std::ranges::count(fixture.files.reads(), std::string("/game/assets/night.track")) == 0);
    CHECK(std::ranges::count(fixture.files.reads(), std::string("/game/assets/day.track")) == 1);
}

TEST_CASE("Import settings: an old .asset.json sidecar is read when there is no .tmeta", "[assets][import]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/a.probe.asset.json", R"({"srgb": false})");
    {
        const Asset<SettingsProbe> probe = fixture.registry.load<SettingsProbe>("assets://a.probe");
        REQUIRE(probe.isLoaded());
        CHECK(probe.get().settings == AssetImportSettings{.srgb = false});
    }
    fixture.registry.endFrame(); // unload it, so the next load reads the sidecars again

    fixture.files.addTextFile("/game/assets/a.probe.tmeta", R"({"mipmaps": true})");
    const Asset<SettingsProbe> probe = fixture.registry.load<SettingsProbe>("assets://a.probe");
    REQUIRE(probe.isLoaded());
    CHECK(probe.get().settings == AssetImportSettings{.mipmaps = true}); // the .tmeta wins
}

TEST_CASE("Import settings: unknown keys are one warning", "[assets][import]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/a.probe.tmeta", R"({"mipmap": true, "srgb": false, "color": 1})");
    const test::LogCapture logs;
    const Asset<SettingsProbe> probe = fixture.registry.load<SettingsProbe>("assets://a.probe");
    REQUIRE(probe.isLoaded());
    CHECK_FALSE(probe.get().settings.srgb); // the known key still applies
    CHECK_FALSE(probe.get().settings.mipmaps);
    CHECK(logsMentioning(
              logs, LogLevel::Warn,
              "Import settings 'assets://a.probe.tmeta': unknown settings ignored: mipmap, color") == 1);
    CHECK(logs.records().size() == 1);
}

TEST_CASE("Import settings: a texture's filter and wrap", "[assets][import][sampling]") {
    Fixture fixture;
    fixture.files.addTextFile("/game/assets/a.probe.tmeta", R"({"filter": "nearest", "wrap": "repeat"})");
    fixture.files.addTextFile("/game/assets/b.probe", "data");
    fixture.files.addTextFile("/game/assets/b.probe.tmeta", R"({"filter": "linear", "wrap": "mirror"})");
    const Asset<SettingsProbe> a = fixture.registry.load<SettingsProbe>("assets://a.probe");
    const Asset<SettingsProbe> b = fixture.registry.load<SettingsProbe>("assets://b.probe");
    REQUIRE(a.isLoaded());
    REQUIRE(b.isLoaded());
    CHECK(a.get().settings.sampling ==
          TextureSampling{.filter = TextureFilter::Nearest, .wrap = TextureWrap::Repeat});
    CHECK(b.get().settings.sampling ==
          TextureSampling{.filter = TextureFilter::Linear, .wrap = TextureWrap::Mirror});
    CHECK(AssetImportSettings{}.sampling ==
          TextureSampling{.filter = TextureFilter::Default, .wrap = TextureWrap::Clamp});
    CHECK(textureFilterFromName("default") == TextureFilter::Default);
    CHECK(textureWrapFromName("clamp") == TextureWrap::Clamp);
    CHECK_FALSE(textureFilterFromName("Nearest").has_value()); // the names are lowercase, like the JSON's
    CHECK_FALSE(textureWrapFromName("tile").has_value());
}

TEST_CASE("Import settings: a malformed sidecar fails the load with its path", "[assets][import]") {
    const auto failure = [](std::string_view sidecar, std::string_view reason) {
        Fixture fixture;
        fixture.files.addTextFile("/game/assets/a.probe.tmeta", sidecar);
        const test::LogCapture logs;
        const Asset<SettingsProbe> probe = fixture.registry.load<SettingsProbe>("assets://a.probe");
        CHECK_FALSE(probe.isReady());
        CHECK(logsMentioning(logs, LogLevel::Error, "Import settings 'assets://a.probe.tmeta'") == 1);
        CHECK(logsMentioning(logs, LogLevel::Error, reason) == 1);
    };
    failure(R"({"srgb": false,)", "line 1, column ");
    failure(R"({"srgb": "no"})", "'srgb' must be a boolean, not string");
    failure(R"([true])", "hold array, not an object");
    failure(R"({"loopStart": 1.5})", "'loopStart' must be an integer, not number");
    failure(R"({"loopStart": -1})", "'loopStart' is a frame from the start, not -1");
    failure(R"({"filter": "bilinear"})",
            R"('filter' must be "default", "nearest" or "linear", not "bilinear")");
    failure(R"({"wrap": true})", R"('wrap' must be "clamp", "repeat" or "mirror", not boolean)");
}
