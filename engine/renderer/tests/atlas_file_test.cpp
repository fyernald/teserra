// Texture atlas files (ADR-0049): the images of a .tatlas packed into one texture with a region each, grids
// cut into named cells, a reload that packs again in place, and errors that name the image or the field.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/log.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>
#include <teserra/test/png.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace teserra;
using namespace teserra::renderer;
using Catch::Matchers::ContainsSubstring;

namespace {

// assets:// over files in memory, with the renderer's loaders on a null device.
struct Fixture {
    Fixture() {
        REQUIRE(mounts.mount("assets", "/game/assets"));
        REQUIRE(registerAssetLoaders(registry, *device));
    }

    // A PNG of `width` x `height` texels of one color {red, 0, 0, 255} at assets://<name>.
    void addImage(std::string_view name, u32 width, u32 height, u8 red) {
        std::vector<u8> texels(usize{width} * height * 4, 0);
        for (usize i = 0; i < texels.size(); i += 4) {
            texels[i] = red;
            texels[i + 3] = 255;
        }
        files.addFile("/game/assets/" + std::string(name),
                      test::writePng(width, height, test::PngColor::Rgba, texels));
    }

    void addAtlas(std::string_view json) { files.addTextFile("/game/assets/ui/icons.tatlas", json); }

    [[nodiscard]] assets::Asset<SpriteSheet> atlas() {
        return registry.load<SpriteSheet>("assets://ui/icons.tatlas");
    }

    // The red value of texel (x, y) of `texture`.
    [[nodiscard]] u8 redAt(const Texture& texture, u32 x, u32 y) const {
        const std::span<const std::byte> texels = device->textureData(texture.handle());
        return static_cast<u8>(texels[((usize{y} * texture.size().x) + x) * 4]);
    }

    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry{{.mounts = &mounts}};
};

} // namespace

TEST_CASE("Atlas files: each image becomes a region of one texture, named after its file",
          "[renderer][sprite_sheet][atlas]") {
    Fixture fixture;
    fixture.addImage("ui/coin.png", 8, 8, 10);
    fixture.addImage("ui/gem.png", 6, 12, 20);
    fixture.addImage("panels/frame.png", 16, 16, 30);
    fixture.addAtlas(R"({"images": ["coin.png", "gem.png",
                                   {"path": "assets://panels/frame.png", "name": "panel", "border": [4, 4, 4, 4]}],
                         "pixelsPerUnit": 8})");

    const assets::Asset<SpriteSheet> atlas = fixture.atlas();

    REQUIRE(atlas.isLoaded());
    const SpriteSheet& sheet = atlas.get();
    REQUIRE(sheet.regions().size() == 3);
    REQUIRE(sheet.texture().isLoaded());
    const Texture& texture = sheet.texture().get();
    CHECK(texture.size() == UVec2{32, 16});
    CHECK(texture.format() == rhi::Format::Rgba8Srgb);
    CHECK(sheet.pixelsPerUnit() == 8.0F);
    const std::array<std::string_view, 3> names{"coin", "gem", "panel"};
    const std::array<u8, 3> reds{10, 20, 30};
    for (usize i = 0; i < names.size(); ++i) {
        const std::optional<usize> region = sheet.find(names[i]);
        REQUIRE(region == i);
        const SpriteRegion& rect = sheet.regions()[i];
        CHECK(fixture.redAt(texture, rect.position.x, rect.position.y) == reds[i]);
        CHECK(fixture.redAt(texture, rect.position.x + rect.size.x - 1, rect.position.y + rect.size.y - 1) ==
              reds[i]);
    }
    CHECK(sheet.regions()[1].size == UVec2{6, 12});
    CHECK(sheet.regions()[2].border == std::array<u32, 4>{4, 4, 4, 4});
    CHECK(sheet.worldSize(2) == Vec2{2.0F, 2.0F});
}

TEST_CASE("Atlas files: a grid cuts its image into cells named after the image, packed one by one",
          "[renderer][sprite_sheet][atlas]") {
    Fixture fixture;
    fixture.addImage("ui/walk.png", 32, 16, 40);
    fixture.addImage("ui/run.png", 32, 16, 50);
    fixture.addAtlas(R"({"images": [{"path": "walk.png", "grid": {"cellSize": [16, 16]}},
                                   {"path": "run.png", "grid": {"cellSize": [16, 16], "count": 1, "namePrefix": "dash"}}],
                         "padding": 2, "extrude": 1})");

    const assets::Asset<SpriteSheet> atlas = fixture.atlas();

    REQUIRE(atlas.isLoaded());
    const SpriteSheet& sheet = atlas.get();
    REQUIRE(sheet.regions().size() == 3);
    CHECK(sheet.regions()[0].name == "walk0");
    CHECK(sheet.regions()[1].name == "walk1");
    CHECK(sheet.regions()[2].name == "dash0");
    CHECK(regionsNamed(sheet, "walk") == std::vector<u32>{0, 1});
    for (const SpriteRegion& region : sheet.regions()) {
        CHECK(region.size == UVec2{16, 16});
        CHECK(region.position.x >= 1);
        CHECK(region.position.y >= 1);
    }
    const Texture& texture = sheet.texture().get();
    const SpriteRegion& dash = sheet.regions()[2];
    CHECK(fixture.redAt(texture, dash.position.x - 1, dash.position.y) == 50); // the extruded edge
}

TEST_CASE("Atlas files: import settings make the atlas linear", "[renderer][sprite_sheet][atlas]") {
    Fixture fixture;
    fixture.addImage("ui/mask.png", 4, 4, 1);
    fixture.addAtlas(R"({"images": ["mask.png"]})");
    fixture.files.addTextFile("/game/assets/ui/icons.tatlas.tmeta", R"({"srgb": false})");

    const assets::Asset<SpriteSheet> atlas = fixture.atlas();

    REQUIRE(atlas.isLoaded());
    CHECK(atlas.get().texture().get().format() == rhi::Format::Rgba8Unorm);
}

TEST_CASE("Atlas files: a changed atlas packs again in place, and a broken one keeps the last",
          "[renderer][sprite_sheet][atlas][hot_reload]") {
    Fixture fixture;
    fixture.addImage("ui/coin.png", 8, 8, 10);
    fixture.addImage("ui/gem.png", 8, 8, 20);
    fixture.addAtlas(R"({"images": ["coin.png"]})");
    const assets::Asset<SpriteSheet> atlas = fixture.atlas();
    REQUIRE(atlas.isLoaded());
    const SpriteSheet* const address = &atlas.get();
    const assets::Asset<Texture> before = atlas.get().texture();

    fixture.addAtlas(R"({"images": ["coin.png", "gem.png"]})");
    static_cast<void>(fixture.registry.reloadChanged()); // changed: settles first
    CHECK(fixture.registry.reloadChanged() == 1);

    CHECK(&atlas.get() == address);
    CHECK(atlas.get().regions().size() == 2);
    CHECK(atlas.get().find("gem") == 1U);
    CHECK(atlas.get().texture().handle() != before.handle()); // a sprite made before keeps its texture
    CHECK(before.isLoaded());

    const test::LogCapture logs;
    fixture.addAtlas(R"({"images": ["coin.png", "missing.png"]})");
    static_cast<void>(fixture.registry.reloadChanged());
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(atlas.get().regions().size() == 2);
}

TEST_CASE("Atlas files: malformed atlases fail with the image or the field",
          "[renderer][sprite_sheet][atlas]") {
    Fixture fixture;
    fixture.addImage("ui/coin.png", 8, 8, 10);
    fixture.files.addTextFile("/game/assets/ui/not_png.png", "text");
    const test::LogCapture logs;
    const auto failure = [&](std::string_view json) {
        fixture.addAtlas(json);
        fixture.registry.endFrame(); // drops the failed slot of the last atlas, so it loads again
        const assets::Asset<SpriteSheet> atlas = fixture.atlas();
        CHECK_FALSE(atlas.isReady());
        REQUIRE_FALSE(logs.records().empty());
        return logs.records().back().message;
    };

    CHECK_THAT(failure(R"({"images": []})"), ContainsSubstring("'images' must be an array of at least one"));
    CHECK_THAT(failure(R"({"images": [5]})"), ContainsSubstring("image 0: an image is a path"));
    CHECK_THAT(failure(R"({"images": ["coin.png", "gone.png"]})"), ContainsSubstring("image 1: cannot read"));
    CHECK_THAT(failure(R"({"images": ["not_png.png"]})"),
               ContainsSubstring("image 0: 'assets://ui/not_png.png'"));
    CHECK_THAT(failure(R"({"images": ["coin.png", {"path": "coin.png"}]})"),
               ContainsSubstring("image 1: a second region named 'coin'"));
    CHECK_THAT(failure(R"({"images": [{"path": "coin.png", "grid": {"cellSize": [16, 16], "count": 1}}]})"),
               ContainsSubstring("image 0: grid: "));
    CHECK_THAT(failure(R"({"images": ["coin.png"], "padding": -1})"),
               ContainsSubstring("'padding' must be an integer from 0 to 64"));
    CHECK_THAT(failure(R"({"images": ["coin.png"], "maxSize": 4})"), ContainsSubstring("larger than 4"));
}

TEST_CASE("Atlas files: an atlas in the background is packed there, and is the same sheet",
          "[renderer][sprite_sheet][atlas][async]") {
    constexpr std::string_view kAtlas =
        R"({"images": ["coin.png", {"path": "walk.png", "grid": {"cellSize": [8, 8]}}], "pixelsPerUnit": 8})";
    const auto fill = [&](Fixture& fixture) {
        fixture.addImage("ui/coin.png", 8, 8, 10);
        fixture.addImage("ui/walk.png", 16, 8, 20);
        fixture.addAtlas(kAtlas);
    };
    Fixture now;
    fill(now);
    const assets::Asset<SpriteSheet> expected = now.atlas();
    REQUIRE(expected.isLoaded());

    Fixture later;
    fill(later);
    const assets::Asset<SpriteSheet> atlas =
        later.registry.loadAsync<SpriteSheet>("assets://ui/icons.tatlas");
    // The loading thread reads the images by itself: the main thread has done nothing for the load yet.
    const auto readsImages = [&] {
        return std::ranges::count_if(later.files.readsSoFar(),
                                     [](const std::string& path) { return path.ends_with(".png"); });
    };
    while (readsImages() < 2) {
        std::this_thread::yield();
    }
    CHECK_FALSE(atlas.isReady());
    later.registry.waitForLoads();
    REQUIRE(atlas.isLoaded());
    CHECK(readsImages() == 2); // load() read none of them again

    const SpriteSheet& sheet = atlas.get();
    REQUIRE(sheet.regions().size() == expected.get().regions().size());
    CHECK(sheet.pixelsPerUnit() == expected.get().pixelsPerUnit());
    for (usize i = 0; i < sheet.regions().size(); ++i) {
        CHECK(sheet.regions()[i].name == expected.get().regions()[i].name);
        CHECK(sheet.regions()[i].position == expected.get().regions()[i].position);
        CHECK(sheet.regions()[i].size == expected.get().regions()[i].size);
    }
    CHECK(std::ranges::equal(later.device->textureData(sheet.texture().get().handle()),
                             now.device->textureData(expected.get().texture().get().handle())));
}

TEST_CASE("Atlas files: a wrong atlas in the background fails with the message of load()",
          "[renderer][sprite_sheet][atlas][async]") {
    Fixture fixture;
    fixture.addImage("ui/coin.png", 8, 8, 10);
    fixture.addAtlas(R"({"images": ["coin.png", "gone.png"]})");
    const test::LogCapture logs;
    const assets::Asset<SpriteSheet> atlas =
        fixture.registry.loadAsync<SpriteSheet>("assets://ui/icons.tatlas");
    fixture.registry.waitForLoads();
    CHECK_FALSE(atlas.isReady());
    REQUIRE_FALSE(logs.records().empty());
    CHECK_THAT(logs.records().back().message, ContainsSubstring("image 1: cannot read"));
}
