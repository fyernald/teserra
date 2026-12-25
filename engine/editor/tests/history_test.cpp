// The undo history of a document (#1021): undo and redo move one cursor, a new edit drops the undone ones,
// gestures merge, the limit drops the oldest, and the save point says whether the document is modified.

#include <teserra/editor/history.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace teserra;
using namespace teserra::editor;

namespace {

Edit named(std::string label, u64 mergeKey = 0) {
    Edit edit;
    edit.label = std::move(label);
    edit.mergeKey = mergeKey;
    return edit;
}

} // namespace

TEST_CASE("History: undo and redo walk back and forth over the edits", "[editor][history]") {
    History history;
    CHECK(history.nextUndo() == nullptr);
    CHECK(history.undo() == nullptr);
    history.push(named("Create"));
    history.push(named("Move"));
    REQUIRE(history.nextUndo() != nullptr);
    CHECK(history.nextUndo()->label == "Move");

    const Edit* undone = history.undo();
    REQUIRE(undone != nullptr);
    CHECK(undone->label == "Move");
    CHECK(history.nextRedo()->label == "Move");
    CHECK(history.undo()->label == "Create");
    CHECK(history.undo() == nullptr);
    CHECK(history.redo()->label == "Create");
    CHECK(history.redo()->label == "Move");
    CHECK(history.redo() == nullptr);
    CHECK(history.doneCount() == 2);
}

TEST_CASE("History: a new edit drops the undone ones", "[editor][history]") {
    History history;
    history.push(named("Create"));
    history.push(named("Move"));
    history.undo();
    history.push(named("Rename"));
    CHECK(history.size() == 2);
    CHECK(history.nextRedo() == nullptr);
    CHECK(history.nextUndo()->label == "Rename");
}

TEST_CASE("History: edits of one open gesture merge, and closing it ends them", "[editor][history]") {
    History history;
    CHECK(history.mergeTarget(7) == nullptr);
    history.push(named("Move", 7));
    CHECK(history.mergeTarget(7) == &*history.nextUndo());
    CHECK(history.mergeTarget(8) == nullptr);
    CHECK(history.mergeTarget(0) == nullptr);

    history.closeGesture();
    CHECK(history.mergeTarget(7) == nullptr);

    history.push(named("Move", 7));
    history.undo();
    history.redo();
    CHECK(history.mergeTarget(7) == nullptr); // undo and redo end the gesture too

    history.push(named("Move", 9));
    history.push(named("Rename"));
    CHECK(history.mergeTarget(9) == nullptr); // another kind of edit came between
}

TEST_CASE("History: the limit drops the oldest edits", "[editor][history]") {
    History history(2);
    history.push(named("One"));
    history.push(named("Two"));
    history.push(named("Three"));
    CHECK(history.size() == 2);
    CHECK(history.undo()->label == "Three");
    CHECK(history.undo()->label == "Two");
    CHECK(history.undo() == nullptr);

    const History tiny(0);
    CHECK(tiny.size() == 0); // a limit of 0 keeps one edit; nothing to see before the first
}

TEST_CASE("History: the save point says whether the document matches its file", "[editor][history]") {
    History history;
    CHECK(history.atSavePoint());
    history.push(named("Create"));
    CHECK_FALSE(history.atSavePoint());
    history.markSaved();
    CHECK(history.atSavePoint());

    history.push(named("Move"));
    CHECK_FALSE(history.atSavePoint());
    history.undo();
    CHECK(history.atSavePoint()); // undoing back to the save is clean again
    history.undo();
    CHECK_FALSE(history.atSavePoint());
    history.redo();
    CHECK(history.atSavePoint());

    history.undo();
    history.push(named("Rename")); // the saved state was undone and is now gone
    CHECK_FALSE(history.atSavePoint());
    history.undo();
    CHECK_FALSE(history.atSavePoint());

    history.clear();
    CHECK(history.atSavePoint());
    CHECK(history.size() == 0);
}

TEST_CASE("History: a save point dropped by the limit cannot come back", "[editor][history]") {
    History history(2);
    history.markSaved();
    history.push(named("One"));
    history.push(named("Two"));
    history.push(named("Three"));
    history.undo();
    history.undo();
    CHECK_FALSE(history.atSavePoint()); // the empty state that was saved is older than what is kept
}
