#include <teserra/editor/history.hpp>

#include <algorithm>
#include <utility>

namespace teserra::editor {

History::History(usize limit) noexcept
    : m_limit(std::max<usize>(limit, 1)) {
}

void History::push(Edit edit) {
    if (m_done < m_edits.size()) {
        m_edits.erase(m_edits.begin() + static_cast<std::ptrdiff_t>(m_done), m_edits.end());
        if (m_saved && *m_saved > m_done) {
            m_saved.reset(); // the saved state was among the undone edits
        }
    }
    m_open = edit.mergeKey != 0;
    m_edits.push_back(std::move(edit));
    ++m_done;
    while (m_edits.size() > m_limit) {
        m_edits.pop_front();
        --m_done;
        if (m_saved) {
            m_saved = *m_saved == 0 ? std::nullopt : std::optional<usize>(*m_saved - 1);
        }
    }
}

Edit* History::mergeTarget(u64 key) noexcept {
    if (key == 0 || !m_open || m_done == 0 || m_done != m_edits.size()) {
        return nullptr;
    }
    Edit& newest = m_edits[m_done - 1];
    return newest.mergeKey == key ? &newest : nullptr;
}

const Edit* History::nextUndo() const noexcept {
    return m_done > 0 ? &m_edits[m_done - 1] : nullptr;
}

Edit* History::newest() noexcept {
    return m_done > 0 ? &m_edits[m_done - 1] : nullptr;
}

const Edit* History::nextRedo() const noexcept {
    return m_done < m_edits.size() ? &m_edits[m_done] : nullptr;
}

const Edit* History::undo() noexcept {
    m_open = false;
    if (m_done == 0) {
        return nullptr;
    }
    --m_done;
    return &m_edits[m_done];
}

const Edit* History::redo() noexcept {
    m_open = false;
    if (m_done == m_edits.size()) {
        return nullptr;
    }
    return &m_edits[m_done++];
}

usize History::keptCharacters() const noexcept {
    usize characters = 0;
    for (const Edit& edit : m_edits) {
        characters += edit.label.size() + edit.before.size() + edit.after.size() + edit.file.size();
    }
    return characters;
}

void History::clear() noexcept {
    m_edits.clear();
    m_done = 0;
    m_saved = 0;
    m_open = false;
}

} // namespace teserra::editor
