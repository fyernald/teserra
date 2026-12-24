// Animation clip files and Aseprite exports (#437): the sample files in tests/data load as clips and sheets,
// frame tags become sheet clips with their durations, a clip reloads in place when its file changes, and
// malformed clips fail once with the reason.

#include <teserra/renderer/animation_clip.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/log.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>
#include <teserra/test/png.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::renderer;
using Catch::Approx;

namespace {

std::string sample(std::string_view name) {
    std::ifstream file(std::string(TESERRA_RENDERER_TEST_DATA) + "/" + std::string(name), std::ios::binary);
    REQUIRE(file);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// assets:// over files in memory, holding the samples of tests/data and an 80x16 hero.png.
struct Fixture {
    Fixture() {
        REQUIRE(mounts.mount("assets", "/game/assets"));
        const std::vector<u8> texels(usize{80} * 16 * 4, 255);
        files.addFile("/game/assets/hero.png", test::writePng(80, 16, test::PngColor::Rgba, texels));
        for (const std::string_view name :
             {"hero.aseprite.json", "hero.tsheet", "walk.tanim", "walk_tag.tanim"}) {
            add(name, sample(name));
        }
        REQUIRE(registerAssetLoaders(registry, *device));
    }

    void add(std::string_view name, std::string_view text) {
        files.addTextFile("/game/assets/" + std::string(name), text);
    }

    assets::Asset<AnimationClip> clip(std::string_view name) {
        return registry.load<AnimationClip>("assets://" + std::string(name));
    }

    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry{{.mounts = &mounts}};
};

usize errorsMentioning(const test::LogCapture& logs, std::string_view text) {
    return static_cast<usize>(std::ranges::count_if(logs.records(), [&](const test::CapturedLog& record) {
        return record.level == LogLevel::Error && record.message.find(text) != std::string::npos;
    }));
}

} // namespace

TEST_CASE("Animation clips: a clip file picks frames of its sheet by prefix", "[renderer][animation_clip]") {
    Fixture fixture;
    const assets::Asset<AnimationClip> walk = fixture.clip("walk.tanim");
    REQUIRE(walk.isLoaded());
    CHECK(walk.get().frames == std::vector<u32>{0, 1, 2, 3, 4});
    CHECK(walk.get().durations.empty());
    CHECK(walk.get().fps == Approx(8.0F));
    CHECK(walk.get().mode == AnimationMode::Loop);
    REQUIRE(walk.get().sheet.isLoaded());
    CHECK(walk.get().sheet.get().regions().size() == 5);
}

TEST_CASE("Animation clips: a clip in the background brings its sheet and texture with it",
          "[renderer][animation_clip][async]") {
    Fixture fixture;
    const assets::Asset<AnimationClip> walk =
        fixture.registry.loadAsync<AnimationClip>("assets://walk.tanim");
    // The Aseprite export names its image in another place.
    const assets::Asset<SpriteSheet> exported =
        fixture.registry.loadAsync<SpriteSheet>("assets://hero.aseprite.json");
    fixture.registry.waitForLoads();
    REQUIRE(walk.isLoaded());
    REQUIRE(walk.get().sheet.isLoaded());
    CHECK(walk.get().sheet.get().texture().isLoaded());
    REQUIRE(exported.isLoaded());
    CHECK(exported.get().texture() == walk.get().sheet.get().texture());
    // The clip, both sheets and the texture they share, each of them a load in the background.
    CHECK(fixture.registry.loadProgress().total == 4);
    CHECK(fixture.registry.loadProgress().finished == 4);
}

TEST_CASE("Animation clips: sheet and clip files named before ADR-0039 still load",
          "[renderer][animation_clip]") {
    Fixture fixture;
    fixture.add("old.sheet.json", sample("hero.tsheet"));
    fixture.add("old.anim.json", R"({"sheet": "old.sheet.json", "frames": [1, 0], "fps": 4})");
    const assets::Asset<AnimationClip> old = fixture.clip("old.anim.json");
    REQUIRE(old.isLoaded());
    CHECK(old.get().frames == std::vector<u32>{1, 0});
    CHECK(old.get().sheet.isLoaded());
}

TEST_CASE("Animation clips: an Aseprite export is a sheet whose frame tags are clips",
          "[renderer][animation_clip]") {
    Fixture fixture;
    const assets::Asset<SpriteSheet> sheet =
        fixture.registry.load<SpriteSheet>("assets://hero.aseprite.json");
    REQUIRE(sheet.isLoaded());
    REQUIRE(sheet.get().regions().size() == 5);
    CHECK(sheet.get().regions()[3] ==
          SpriteRegion{.name = "hero 3.aseprite", .position = {48, 0}, .size = {16, 16}});
    REQUIRE(sheet.get().clips().size() == 3);

    const SheetClip* idle = sheet.get().findClip("idle");
    REQUIRE(idle != nullptr);
    CHECK(idle->frames == std::vector<u32>{0, 1});
    CHECK(idle->durations == std::vector<f32>{0.3F, 0.3F});
    CHECK(idle->mode == AnimationMode::Loop);

    const SheetClip* walk = sheet.get().findClip("walk");
    REQUIRE(walk != nullptr);
    CHECK(walk->frames == std::vector<u32>{2, 3, 4});
    CHECK(walk->mode == AnimationMode::PingPong);

    // Reversed, and played once because it repeats once.
    const SheetClip* hurt = sheet.get().findClip("hurt");
    REQUIRE(hurt != nullptr);
    CHECK(hurt->frames == std::vector<u32>{2, 1});
    CHECK(hurt->durations == std::vector<f32>{0.1F, 0.3F});
    CHECK(hurt->mode == AnimationMode::Once);
    CHECK(sheet.get().findClip("run") == nullptr);
}

TEST_CASE("Animation clips: a clip file takes a sheet's tag, and may retime it",
          "[renderer][animation_clip]") {
    Fixture fixture;
    const assets::Asset<AnimationClip> walk = fixture.clip("walk_tag.tanim");
    REQUIRE(walk.isLoaded());
    CHECK(walk.get().frames == std::vector<u32>{2, 3, 4});
    CHECK(walk.get().durations == std::vector<f32>{0.1F, 0.15F, 0.25F});
    CHECK(walk.get().mode == AnimationMode::PingPong);

    fixture.add("fast.tanim", R"({"sheet": "hero.aseprite.json", "tag": "walk", "fps": 20})");
    const assets::Asset<AnimationClip> fast = fixture.clip("fast.tanim");
    REQUIRE(fast.isLoaded());
    CHECK(fast.get().durations.empty());
    CHECK(fast.get().fps == Approx(20.0F));

    fixture.add("listed.tanim",
                R"({"sheet": "hero.tsheet", "frames": [1, 3, 1], "durations": [50, 100, 200],
                    "mode": "once"})");
    const assets::Asset<AnimationClip> listed = fixture.clip("listed.tanim");
    REQUIRE(listed.isLoaded());
    CHECK(listed.get().frames == std::vector<u32>{1, 3, 1});
    CHECK(listed.get().durations == std::vector<f32>{0.05F, 0.1F, 0.2F});
    CHECK(listed.get().mode == AnimationMode::Once);

    fixture.add("all.tanim", R"({"sheet": "hero.tsheet"})");
    CHECK(fixture.clip("all.tanim").get().frames.size() == 5);
}

TEST_CASE("Animation clips: a changed clip file reloads in place", "[renderer][animation_clip][hot_reload]") {
    Fixture fixture;
    const assets::Asset<AnimationClip> walk = fixture.clip("walk.tanim");
    REQUIRE(walk.isLoaded());
    const AnimationClip* const address = &walk.get();

    fixture.add("walk.tanim", R"({"sheet": "hero.tsheet", "frames": [0, 1], "fps": 24})");
    static_cast<void>(fixture.registry.reloadChanged()); // changed: settles first
    CHECK(fixture.registry.reloadChanged() == 1);
    CHECK(&walk.get() == address);
    CHECK(walk.version() == 1);
    CHECK(walk.get().fps == Approx(24.0F));
    CHECK(walk.get().frames == std::vector<u32>{0, 1});

    // A broken edit keeps what the clip had.
    fixture.add("walk.tanim", R"({"sheet": "hero.tsheet", "fps": -1})");
    static_cast<void>(fixture.registry.reloadChanged());
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(walk.get().fps == Approx(24.0F));
}

TEST_CASE("Animation clips: sheet files reload in place too", "[renderer][animation_clip][hot_reload]") {
    Fixture fixture;
    const assets::Asset<SpriteSheet> sheet = fixture.registry.load<SpriteSheet>("assets://hero.tsheet");
    REQUIRE(sheet.isLoaded());
    fixture.add("hero.tsheet", R"({"texture": "hero.png", "grid": {"cellSize": [8, 8]}})");
    static_cast<void>(fixture.registry.reloadChanged());
    CHECK(fixture.registry.reloadChanged() == 1);
    CHECK(sheet.get().regions().size() == 20);
}

TEST_CASE("Animation clips: malformed files fail once, naming the reason", "[renderer][animation_clip]") {
    struct Case {
        std::string_view json;
        std::string_view reason;
    };
    const std::vector<Case> cases{
        {R"([1])", "holds an object"},
        {R"({"fps": 4})", "'sheet' must be a string"},
        {R"({"sheet": "missing.tsheet"})", "could not be loaded"},
        {R"({"sheet": "hero.tsheet", "frames": [9]})", "region indices"},
        {R"({"sheet": "hero.tsheet", "frames": []})", "region indices"},
        {R"({"sheet": "hero.tsheet", "prefix": "swim"})", "starts with 'swim'"},
        {R"({"sheet": "hero.aseprite.json", "tag": "swim"})", "no tag 'swim'"},
        {R"({"sheet": "hero.tsheet", "prefix": "step", "frames": [0]})", "at most one"},
        {R"({"sheet": "hero.tsheet", "mode": "twice"})", "'mode'"},
        {R"({"sheet": "hero.tsheet", "durations": [100]})", "'durations'"},
    };
    for (const Case& broken : cases) {
        Fixture fixture;
        test::LogCapture logs;
        fixture.add("broken.tanim", broken.json);
        const assets::Asset<AnimationClip> clip = fixture.clip("broken.tanim");
        INFO(broken.json);
        CHECK_FALSE(clip.isReady());
        CHECK(errorsMentioning(logs, broken.reason) >= 1);
    }
}

TEST_CASE("Animation clips: Aseprite exports that cannot be a sheet are refused",
          "[renderer][animation_clip]") {
    Fixture fixture;
    test::LogCapture logs;
    constexpr std::string_view kHash = R"({"frames": {}, "meta": {"image": "hero.png"}})";
    constexpr std::string_view kFrame =
        R"({"frame": {"x": 0, "y": 0, "w": 8, "h": 8}, "trimmed": true, "duration": 100})";
    fixture.add("hash.aseprite.json", kHash);
    fixture.add("trimmed.aseprite.json",
                std::format(R"({{"frames": [{}], "meta": {{"image": "hero.png"}}}})", kFrame));
    CHECK_FALSE(fixture.registry.load<SpriteSheet>("assets://hash.aseprite.json").isReady());
    CHECK_FALSE(fixture.registry.load<SpriteSheet>("assets://trimmed.aseprite.json").isReady());
    CHECK(errorsMentioning(logs, "json-array") == 1);
    CHECK(errorsMentioning(logs, "without rotation and trimming") == 1);
}
