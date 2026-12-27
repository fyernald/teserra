#pragma once

// The undo history of an editor document ([ADR-0050](docs/adr/0050-editor-documents-and-undo.md),
// docs/architecture/editor.md#undo, #1021): edits as the text of the entities they touched, before and after,
// so that undoing one reads the text from before back onto the world. No code per kind of edit. A kept edit
// holds only the part of the two texts that differs (#1056); the document makes the whole text again from the
// entities as they are when it is undone or redone.

#include <teserra/core/types.hpp>

#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace teserra::editor {

/// One change to a document that can be undone and redone: of entities of its scene, or of one file of the
/// project that the document's editors write, such as a clip a timeline edits (`file`, ADR-0053).
struct Edit {
    /// What people call it in a menu: "Move", "Delete 3 entities".
    std::string label;
    /// The entities the edit touched that existed before it, as scene::writeEntities() writes them; for an
    /// edit of a file, the file's text before it. Once `trimmed`, only the part that differs from `after`.
    std::string before;
    /// The entities the edit touched that exist after it, and those it made, as scene::writeEntities() writes
    /// them; for an edit of a file, the file's text after it. Once `trimmed`, only the part that differs from
    /// `before`.
    std::string after;
    /// Whether `before` and `after` are only the parts that differ: the whole texts share their first
    /// `sharedHead` and last `sharedTail` characters, which are left out.
    bool trimmed = false;
    /// The length of the start the whole texts share, left out of a trimmed edit.
    usize sharedHead = 0;
    /// The length of the end the whole texts share, left out of a trimmed edit.
    usize sharedTail = 0;
    /// For an edit of entities: the stable ids of the entities `before` writes, in its order.
    std::vector<u64> beforeIds;
    /// For an edit of entities: the stable ids of the entities `after` writes, in its order.
    std::vector<u64> afterIds;
    /// Whether `after` is still to be written: the edit is the newest of an open gesture, which merged edits
    /// into it without writing the text each time. The document writes it when the gesture ends.
    bool afterPending = false;
    /// The virtual path of the file the edit changed; empty for an edit of entities.
    std::string file;
    /// The stable ids of the entities the edit made: undo destroys them.
    std::vector<u64> made;
    /// The stable ids of the entities the edit destroyed: redo destroys them again.
    std::vector<u64> destroyed;
    /// The stable ids selected before the edit, which undo selects again.
    std::vector<u64> selectionBefore;
    /// The stable ids selected after the edit, which redo selects again.
    std::vector<u64> selectionAfter;
    /// Not 0: the gesture the edit belongs to (a drag). While the newest edit is open with the same key, a
    /// new one merges into it.
    u64 mergeKey = 0;
};

/// Edits in the order they were made, with a cursor between those that are done and those that were undone.
/// Keeps up to its limit, dropping the oldest, and remembers the edit at which the document was saved.
class History {
public:
    /// How many edits a history keeps unless it is told otherwise.
    static constexpr usize kDefaultLimit = 256;

    /// An empty history that keeps up to `limit` edits (at least 1), at its save point.
    explicit History(usize limit = kDefaultLimit) noexcept;

    /// Adds `edit` after the edits that are done: the undone ones after the cursor are dropped, and the
    /// oldest when there are more than the limit. A gesture stays open for edits with its merge key.
    void push(Edit edit);
    /// The newest done edit if a new edit with `key` merges into it: `key` is not 0, it is the edit's merge
    /// key, its gesture is still open and nothing was undone since; nullptr otherwise. The caller updates its
    /// `after` and `selectionAfter`.
    [[nodiscard]] Edit* mergeTarget(u64 key) noexcept;
    /// Ends the open gesture, so the next edit is a step of its own even with the same key.
    void closeGesture() noexcept { m_open = false; }

    /// The edit that undo() would take back, or nullptr.
    [[nodiscard]] const Edit* nextUndo() const noexcept;
    /// The same edit, for its document to finish writing it (Edit::afterPending), or nullptr.
    [[nodiscard]] Edit* newest() noexcept;
    /// The edit that redo() would make again, or nullptr.
    [[nodiscard]] const Edit* nextRedo() const noexcept;
    /// Moves the cursor back over one edit and returns it, for the caller to take it back; nullptr if none.
    const Edit* undo() noexcept;
    /// Moves the cursor forward over one edit and returns it, for the caller to make it again; nullptr if
    /// none.
    const Edit* redo() noexcept;

    /// Remembers the cursor as the state the document was saved in.
    void markSaved() noexcept { m_saved = m_done; }
    /// Forgets the save point: no state of the history is the saved one until markSaved().
    void forgetSavePoint() noexcept { m_saved.reset(); }
    /// Whether the edits that are done are those of the last save. False for good once the save point's edits
    /// were dropped, by the limit or by a new edit after undoing past the save.
    [[nodiscard]] bool atSavePoint() const noexcept { return m_saved == m_done; }

    /// How many edits are kept, done and undone.
    [[nodiscard]] usize size() const noexcept { return m_edits.size(); }
    /// The characters its edits keep of text, labels included: what the history costs in memory, near enough.
    [[nodiscard]] usize keptCharacters() const noexcept;
    /// How many edits are done (the cursor).
    [[nodiscard]] usize doneCount() const noexcept { return m_done; }
    /// Forgets every edit and makes the empty state the save point.
    void clear() noexcept;

private:
    std::deque<Edit> m_edits;
    usize m_done = 0;
    std::optional<usize> m_saved = 0; // nullopt: the saved state can no longer be reached
    usize m_limit;
    bool m_open = false;
};

} // namespace teserra::editor
