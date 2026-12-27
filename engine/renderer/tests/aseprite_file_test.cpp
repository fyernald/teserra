// Aseprite files as sprite sheets: each frame a region packed into one texture, tags as clips with the
// frames' durations, slices as regions with their borders, and a saved file reloading in place.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/test/aseprite.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::renderer;
using Catch::Approx;

namespace {

struct Fixture {
    Fixture() {
        REQUIRE(mounts.mount("assets", "/game/assets"));
        REQUIRE(registerAssetLoaders(registry, *device));
    }

    [[nodiscard]] u8 redAt(const Texture& texture, UVec2 texel) const {
        const std::span<const std::byte> texels = device->textureData(texture.handle());
        return static_cast<u8>(texels[((usize{texel.y} * texture.size().x) + texel.x) * 4]);
    }

    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry{{.mounts = &mounts}};
};

// A knight of `frames` 8x8 frames, frame i filled with red value 10 * (i + 1), a "walk" tag over the first
// two frames and a "shield" slice.
test::AseDocument knight(u16 frames) {
    test::AseDocument doc{.width = 8, .height = 8};
    doc.layers = {{.name = "body"}};
    for (u16 i = 0; i < frames; ++i) {
        std::vector<u8> pixels;
        for (usize p = 0; p < 64; ++p) {
            pixels.insert(pixels.end(), {static_cast<u8>(10 * (i + 1)), 0, 0, 255});
        }
        doc.frames.push_back({.duration = static_cast<u16>(50 * (i + 1)),
                              .cels = {{.layer = 0, .width = 8, .height = 8, .pixels = std::move(pixels)}}});
    }
    doc.tags = {{.name = "walk", .from = 0, .to = 1, .direction = 1}};
    doc.slices = {{.name = "shield",
                   .x = 4,
                   .y = 2,
                   .width = 6,
                   .height = 4,
                   .center = std::array<i32, 4>{1, 1, 2, 2}}};
    return doc;
}

} // namespace

TEST_CASE("Aseprite files: frames, tags and slices make a sheet of one texture",
          "[renderer][sprite_sheet][aseprite]") {
    Fixture fixture;
    fixture.files.addFile("/game/assets/sprites/knight.aseprite", test::writeAseprite(knight(3)));

    const assets::Asset<SpriteSheet> sheet =
        fixture.registry.load<SpriteSheet>("assets://sprites/knight.aseprite");

    REQUIRE(sheet.isLoaded());
    const SpriteSheet& knightSheet = sheet.get();
    REQUIRE(knightSheet.regions().size() == 4);
    CHECK(knightSheet.find("knight0") == 0U);
    CHECK(knightSheet.find("knight2") == 2U);
    REQUIRE(knightSheet.texture().isLoaded());
    const Texture& texture = knightSheet.texture().get();
    for (usize i = 0; i < 3; ++i) {
        CHECK(knightSheet.regions()[i].size == UVec2{8, 8});
        CHECK(fixture.redAt(texture, knightSheet.regions()[i].position) == 10 * (i + 1));
    }
    // The slice is cut where it lies on the canvas: its right two columns stick out.
    const std::optional<usize> shield = knightSheet.find("shield");
    REQUIRE(shield == 3U);
    CHECK(knightSheet.regions()[3].size == UVec2{4, 4});
    CHECK(knightSheet.regions()[3].border == std::array<u32, 4>{1, 1, 3, 1});
    CHECK(fixture.redAt(texture, knightSheet.regions()[3].position) == 10);

    const SheetClip* const walk = knightSheet.findClip("walk");
    REQUIRE(walk != nullptr);
    CHECK(walk->frames == std::vector<u32>{1, 0}); // a reverse tag
    CHECK(walk->durations[0] == Approx(0.1F));
    CHECK(walk->durations[1] == Approx(0.05F));
    CHECK(walk->mode == AnimationMode::Loop);
}

TEST_CASE("Aseprite files: a saved file reloads in place, and a broken save keeps the last",
          "[renderer][sprite_sheet][aseprite][hot_reload]") {
    Fixture fixture;
    fixture.files.addFile("/game/assets/sprites/knight.ase", test::writeAseprite(knight(2)));
    const assets::Asset<SpriteSheet> sheet =
        fixture.registry.load<SpriteSheet>("assets://sprites/knight.ase");
    REQUIRE(sheet.isLoaded());
    const SpriteSheet* const address = &sheet.get();

    fixture.files.addFile("/game/assets/sprites/knight.ase", test::writeAseprite(knight(4)));
    static_cast<void>(fixture.registry.reloadChanged()); // changed: settles first
    CHECK(fixture.registry.reloadChanged() == 1);
    CHECK(&sheet.get() == address);
    CHECK(sheet.get().find("knight3") == 3U);

    const test::LogCapture logs;
    fixture.files.addTextFile("/game/assets/sprites/knight.ase", "not an aseprite file");
    static_cast<void>(fixture.registry.reloadChanged());
    CHECK(fixture.registry.reloadChanged() == 0);
    CHECK(sheet.get().find("knight3") == 3U);
}

TEST_CASE("Aseprite files: a file in the background is the same sheet as with load()",
          "[renderer][sprite_sheet][aseprite][async]") {
    Fixture now;
    Fixture later;
    for (Fixture* fixture : {&now, &later}) {
        fixture->files.addFile("/game/assets/knight.ase", test::writeAseprite(knight(3)));
    }
    const assets::Asset<SpriteSheet> expected = now.registry.load<SpriteSheet>("assets://knight.ase");
    const assets::Asset<SpriteSheet> sheet = later.registry.loadAsync<SpriteSheet>("assets://knight.ase");
    later.registry.waitForLoads();
    REQUIRE(expected.isLoaded());
    REQUIRE(sheet.isLoaded());
    REQUIRE(sheet.get().regions().size() == expected.get().regions().size());
    for (usize i = 0; i < sheet.get().regions().size(); ++i) {
        CHECK(sheet.get().regions()[i].name == expected.get().regions()[i].name);
        CHECK(sheet.get().regions()[i].position == expected.get().regions()[i].position);
        CHECK(sheet.get().regions()[i].border == expected.get().regions()[i].border);
    }
    REQUIRE(sheet.get().findClip("walk") != nullptr);
    CHECK(sheet.get().findClip("walk")->durations == expected.get().findClip("walk")->durations);
    CHECK(std::ranges::equal(later.device->textureData(sheet.get().texture().get().handle()),
                             now.device->textureData(expected.get().texture().get().handle())));
}
