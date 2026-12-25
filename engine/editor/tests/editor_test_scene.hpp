#pragma once

// The scene the editor's tests edit, and a document of it with ids that are the same on every run.

#include <teserra/editor/document.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/scene_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace teserra::editor::test {

// A room with a door and its handle, a camera that follows the door, a crate in the room, and a lamp with a
// component that this build does not know.
inline constexpr std::string_view kRoom = R"({
  "version": 1,
  "entities": [
    {"id": "10", "components": {"Name": {"value": "Room"}, "Transform": {}}},
    {"id": "11", "components": {"Name": {"value": "Door"}, "Transform": {"position": [2, 0, 0]},
                                "Parent": {"entity": "10"}}},
    {"id": "12", "components": {"Name": {"value": "Handle"}, "Transform": {"position": [0.5, 1, 0]},
                                "Parent": {"entity": "11"}, "Collider": {"size": [0.25, 0.25]}}},
    {"id": "13", "components": {"Name": {"value": "Camera"}, "Transform": {},
                                "CameraFollow": {"target": "11", "smoothTime": 0.5}}},
    {"id": "14", "components": {"Name": {"value": "Crate"}, "Transform": {"position": [4, 0, 0]},
                                "Parent": {"entity": "10"}, "Collider": {"size": [1, 1]}}},
    {"id": "15", "components": {"Name": {"value": "Lamp"}, "Transform": {}, "Parent": {"entity": "10"},
                                "FutureGlow": {"strength": 3}}}
  ]
})";

/// Undoes the newest edit of `document`, which must not fail; whether there was one.
inline bool undo(Document& document) {
    const Result<bool> undone = document.undo();
    REQUIRE(undone.has_value());
    return *undone;
}

/// Redoes the newest undone edit of `document`, which must not fail; whether there was one.
inline bool redo(Document& document) {
    const Result<bool> redone = document.redo();
    REQUIRE(redone.has_value());
    return *redone;
}

/// The ids `document` has selected, in its order.
inline std::vector<u64> selected(const Document& document) {
    return {document.selection().begin(), document.selection().end()};
}

/// A document of kRoom, whose new ids count up from 0x100.
struct RoomDocument {
    RoomDocument() { REQUIRE(document.open(kRoom, "assets://levels/room.tscene").has_value()); }

    /// The scene as its file now.
    [[nodiscard]] std::string file() {
        const Result<std::string> text = document.save();
        REQUIRE(text.has_value());
        return *text;
    }

    /// The entity of the file's id `id`, which must exist.
    [[nodiscard]] ecs::Entity at(u64 id) {
        const ecs::Entity entity = document.entity(id);
        REQUIRE(document.world().isAlive(entity));
        return entity;
    }

    scene::SceneSchema schema = scene::SceneSchema::builtIn();
    scene::Scene edited{"Edited"};
    Document document{edited, schema,
                      DocumentOptions{.newId = [next = u64{0x100}]() mutable { return next++; }}};
};

} // namespace teserra::editor::test
