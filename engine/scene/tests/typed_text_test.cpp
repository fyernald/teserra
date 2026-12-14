// Typed text (#682): a TypedText shows the Text of its entity a character at a time, at its own pace, cuts
// at whole code points, pauses after punctuation, skips on confirm and sends TypedTextFinished once.

#include <teserra/scene/typed_text.hpp>

#include <teserra/ecs/events.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace teserra;
using namespace teserra::scene;

namespace {

struct Fixture {
    Fixture() {
        box = level.spawn();
        level.add<Text>(box);
        level.add<TypedText>(box, TypedText{.charsPerSecond = 10.0F, .punctuationPause = 0.0F});
    }

    TypedText& typed() { return level.world().get<TypedText>(box); }
    const std::string& shown() { return level.world().get<Text>(box).text; }

    // One Update of `seconds` of real and game time; returns the TypedTextFinished events it sent.
    usize step(f32 seconds) {
        auto& events = level.world().resource<ecs::Events<TypedTextFinished>>();
        ecs::EventCursor cursor = events.latest();
        level.time().advance(seconds, seconds);
        level.run(ecs::Phase::Update);
        usize count = 0;
        events.read(cursor, [&](const TypedTextFinished& done) {
            CHECK(done.entity == box);
            ++count;
        });
        return count;
    }

    Scene level{"typed"};
    ecs::Entity box{};
};

} // namespace

TEST_CASE("TypedText: shows a character every 1 / charsPerSecond", "[scene][typed_text]") {
    Fixture fixture;
    fixture.typed().show("Hello");
    CHECK_FALSE(fixture.typed().finished());
    CHECK(fixture.step(0.05F) == 0);
    CHECK(fixture.shown().empty());
    CHECK(fixture.step(0.06F) == 0); // 0.11 s: one character
    CHECK(fixture.shown() == "H");
    CHECK(fixture.step(0.2F) == 0); // 0.31 s: three in all
    CHECK(fixture.shown() == "Hel");
    CHECK(fixture.step(1.0F) == 1);
    CHECK(fixture.shown() == "Hello");
    CHECK(fixture.typed().finished());
    CHECK(fixture.step(1.0F) == 0); // once per text
}

TEST_CASE("TypedText: a long frame shows several characters and keeps the remainder", "[scene][typed_text]") {
    Fixture fixture;
    fixture.typed().show("abcdef");
    fixture.step(0.26F); // two characters and 0.06 s over
    CHECK(fixture.shown() == "ab");
    fixture.step(0.06F); // the third arrives with the saved 0.06 s
    CHECK(fixture.shown() == "abc");
}

TEST_CASE("TypedText: cuts at whole code points", "[scene][typed_text]") {
    Fixture fixture;
    fixture.typed().show("a\xC3\xA9\xE7\x82\xB9\xF0\x9F\x98\x80"); // a é 点 😀
    fixture.step(0.1F);
    CHECK(fixture.shown() == "a");
    fixture.step(0.1F);
    CHECK(fixture.shown() == "a\xC3\xA9");
    fixture.step(0.1F);
    CHECK(fixture.shown() == "a\xC3\xA9\xE7\x82\xB9");
    CHECK(fixture.step(0.1F) == 1);
    CHECK(fixture.shown() == "a\xC3\xA9\xE7\x82\xB9\xF0\x9F\x98\x80");
}

TEST_CASE("TypedText: pauses after punctuation", "[scene][typed_text]") {
    Fixture fixture;
    fixture.typed().punctuationPause = 0.5F;
    fixture.typed().show("A. B,C");
    fixture.step(0.11F);
    CHECK(fixture.shown() == "A");
    fixture.step(0.1F); // the full stop shows at the usual pace: the pause follows it
    CHECK(fixture.shown() == "A.");
    fixture.step(0.5F); // the space waits 0.1 s and a pause of 0.5 s
    CHECK(fixture.shown() == "A.");
    fixture.step(0.15F);
    CHECK(fixture.shown() == "A. ");
    fixture.step(0.1F);
    CHECK(fixture.shown() == "A. B");
    fixture.step(0.1F); // the comma shows, and half a pause (0.25 s) comes before 'C'
    CHECK(fixture.shown() == "A. B,");
    fixture.step(0.25F);
    CHECK(fixture.shown() == "A. B,");
    fixture.step(0.2F);
    CHECK(fixture.shown() == "A. B,C");
}

TEST_CASE("TypedText: confirm skips while typing and says move on once it is complete",
          "[scene][typed_text]") {
    Fixture fixture;
    fixture.typed().show("Hello there");
    fixture.step(0.2F);
    CHECK(fixture.typed().confirm() == false);
    CHECK(fixture.typed().finished());
    CHECK(fixture.step(0.0F) == 1);
    CHECK(fixture.shown() == "Hello there");
    CHECK(fixture.typed().confirm() == true);
    // A new line starts over, and its event comes again.
    fixture.typed().show("Next");
    CHECK_FALSE(fixture.typed().finished());
    CHECK(fixture.step(0.0F) == 0);
    CHECK(fixture.shown().empty());
    CHECK(fixture.step(1.0F) == 1);
    CHECK(fixture.shown() == "Next");
}

TEST_CASE("TypedText: without a speed it shows everything at once, and an empty text finishes",
          "[scene][typed_text]") {
    Fixture fixture;
    fixture.typed().charsPerSecond = 0.0F;
    fixture.typed().show("All of it");
    CHECK(fixture.step(0.0F) == 1);
    CHECK(fixture.shown() == "All of it");
    fixture.typed().show("");
    CHECK(fixture.step(0.0F) == 1);
    CHECK(fixture.shown().empty());
}

TEST_CASE("TypedText: real time by default, game time when asked", "[scene][typed_text]") {
    Fixture fixture;
    fixture.level.time().setTimeScale(0.0F); // the game is paused
    fixture.typed().show("abc");
    fixture.step(0.2F);
    CHECK(fixture.shown() == "ab"); // still typed: real time
    fixture.typed().show("abc");
    fixture.typed().unscaled = false;
    fixture.step(1.0F);
    CHECK(fixture.shown().empty()); // frozen with the game
}

TEST_CASE("TypedText: typing allocates nothing once the text has its capacity",
          "[scene][typed_text][allocation]") {
    Fixture fixture;
    fixture.typed().show("A line of dialogue that is long enough");
    fixture.step(10.0F); // the Text has grown to the whole line
    fixture.typed().show("Another line of dialogue of the same length");
    fixture.step(0.0F);
    const test::AllocationCounter counter;
    for (int i = 0; i < 10; ++i) {
        fixture.level.time().advance(0.1F, 0.1F);
        fixture.level.run(ecs::Phase::Update);
    }
    CHECK(counter.count() == 0);
}
