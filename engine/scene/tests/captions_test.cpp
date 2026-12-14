// Captions (#722): what is heard, written, with its time and its side.

#include <teserra/scene/captions.hpp>

#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

TEST_CASE("CaptionQueue: nothing shows while captions are off, a caption shows for its time and leaves",
          "[scene][captions]") {
    CaptionQueue queue;
    queue.show("Footsteps", "", CaptionDirection::Left, 1.0F);
    CHECK(queue.active().empty()); // off by default
    queue.setEnabled(true);
    queue.show("Footsteps", "", CaptionDirection::Left, 1.0F);
    REQUIRE(queue.active().size() == 1);
    CHECK(queue.active()[0].text == "Footsteps");
    queue.update(0.6F);
    REQUIRE(queue.active().size() == 1);
    CHECK(queue.active()[0].remaining == Approx(0.4F));
    queue.update(0.6F);
    CHECK(queue.active().empty());
    queue.show("", "", CaptionDirection::None, 1.0F); // no text, no caption
    CHECK(queue.active().empty());
    queue.show("Door", "", CaptionDirection::None, 0.0F); // a time of nothing still shows for a moment
    REQUIRE(queue.active().size() == 1);
    CHECK(queue.active()[0].duration > 0.0F);
    queue.setEnabled(false); // turning them off takes them away
    CHECK(queue.active().empty());
}

TEST_CASE("CaptionQueue: the same caption starts over, and beyond the limit the oldest leaves",
          "[scene][captions]") {
    CaptionQueue queue;
    queue.setEnabled(true);
    queue.show("Footsteps", "", CaptionDirection::Left, 1.0F);
    queue.update(0.9F);
    queue.show("Footsteps", "", CaptionDirection::Right, 1.0F); // again, from the other side
    REQUIRE(queue.active().size() == 1);
    CHECK(queue.active()[0].remaining == Approx(1.0F));
    CHECK(queue.active()[0].direction == CaptionDirection::Right);
    queue.show("Footsteps", "Guard", CaptionDirection::Right, 1.0F); // another speaker: another caption
    CHECK(queue.active().size() == 2);
    for (int index = 0; index < 5; ++index) {
        queue.show("Sound " + std::to_string(index), "", CaptionDirection::None, 5.0F);
    }
    REQUIRE(queue.active().size() == CaptionQueue::kMaxActive);
    CHECK(queue.active().front().text == "Sound 1"); // the older ones left first
    CHECK(queue.active().back().text == "Sound 4");
    queue.clear();
    CHECK(queue.active().empty());
}

TEST_CASE("captionDirection: front, behind, left and right of the way the listener faces",
          "[scene][captions]") {
    const Vec2 listener{10.0F, 10.0F};
    // Facing +y: a source above is in front, below behind, and the sides are left and right of it.
    CHECK(captionDirection(listener, {10.0F, 15.0F}) == CaptionDirection::Front);
    CHECK(captionDirection(listener, {10.0F, 5.0F}) == CaptionDirection::Behind);
    CHECK(captionDirection(listener, {4.0F, 10.0F}) == CaptionDirection::Left);
    CHECK(captionDirection(listener, {16.0F, 10.0F}) == CaptionDirection::Right);
    CHECK(captionDirection(listener, listener) == CaptionDirection::None);
    // Facing +x (right): up is now to the left, down to the right.
    CHECK(captionDirection(listener, {15.0F, 10.0F}, {1.0F, 0.0F}) == CaptionDirection::Front);
    CHECK(captionDirection(listener, {10.0F, 15.0F}, {1.0F, 0.0F}) == CaptionDirection::Left);
    CHECK(captionDirection(listener, {10.0F, 5.0F}, {1.0F, 0.0F}) == CaptionDirection::Right);
    // A facing that is not unit length counts by its direction, and none at all faces +y.
    CHECK(captionDirection(listener, {10.0F, 15.0F}, {0.0F, 7.0F}) == CaptionDirection::Front);
    CHECK(captionDirection(listener, {10.0F, 15.0F}, {0.0F, 0.0F}) == CaptionDirection::Front);
    // Just inside and just outside 45 degrees.
    CHECK(captionDirection(listener, {14.0F, 15.0F}) == CaptionDirection::Front);
    CHECK(captionDirection(listener, {16.0F, 15.0F}) == CaptionDirection::Right);
}

TEST_CASE("formatCaption: one line with the speaker and an arrow for the side", "[scene][captions]") {
    CHECK(formatCaption({.text = "Footsteps", .direction = CaptionDirection::Left}) == "<- Footsteps");
    CHECK(formatCaption({.text = "Explosion", .direction = CaptionDirection::Right}) == "-> Explosion");
    CHECK(formatCaption({.text = "Roar", .direction = CaptionDirection::Front}) == "^ Roar");
    CHECK(formatCaption({.text = "Growl", .direction = CaptionDirection::Behind}) == "v Growl");
    CHECK(formatCaption({.text = "Welcome.", .speaker = "Elder"}) == "[Elder] Welcome.");
    CHECK(formatCaption({.text = "Hey!", .speaker = "Guard", .direction = CaptionDirection::Left}) ==
          "<- [Guard] Hey!");
}

TEST_CASE("Scene: the caption queue follows the accessibility setting and counts real time",
          "[scene][captions]") {
    Scene level{"captions"};
    CaptionQueue& queue = level.world().resource<CaptionQueue>();
    queue.show("Ignored", "", CaptionDirection::None, 2.0F); // captions are off
    CHECK(queue.active().empty());
    level.world().resource<AccessibilitySettings>().captions = true;
    level.time().advance(0.0F, 0.02F);
    level.run(ecs::Phase::PreUpdate);
    CHECK(queue.enabled());
    queue.show("Door", "", CaptionDirection::None, 2.0F);
    level.time().advance(1.0F, 0.02F);
    level.run(ecs::Phase::PreUpdate);
    REQUIRE(queue.active().size() == 1);
    CHECK(queue.active()[0].remaining == Approx(1.0F));
    // Slow game time does not hold a caption on the screen: it counts the unscaled seconds.
    level.time().setTimeScale(0.0F);
    level.time().advance(1.5F, 0.02F);
    level.run(ecs::Phase::PreUpdate);
    CHECK(queue.active().empty());
    level.world().resource<AccessibilitySettings>().captions = false;
    queue.setEnabled(true);
    level.time().advance(0.0F, 0.02F);
    level.run(ecs::Phase::PreUpdate);
    CHECK_FALSE(queue.enabled()); // turned off through the setting
}
