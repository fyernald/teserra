#include <teserra/assets/json_writer.hpp>

#include <teserra/core/assert.hpp>

#include <array>
#include <charconv>
#include <cmath>

namespace teserra::assets {

namespace {

constexpr std::string_view kHexDigits = "0123456789abcdef";

} // namespace

void JsonWriter::newLine(usize depth) {
    m_text += '\n';
    m_text.append(depth * m_indent, ' ');
}

void JsonWriter::separate(const Scope& scope) {
    if (scope.expanded) {
        if (scope.hasMembers) {
            m_text += ',';
        }
        newLine(m_scopes.size());
    } else if (scope.hasMembers) {
        m_text += ", ";
    }
}

bool JsonWriter::expandsHere(Layout layout) const noexcept {
    return m_indent > 0 && layout == Layout::Expanded && (m_scopes.empty() || m_scopes.back().expanded);
}

void JsonWriter::beforeValue() {
    if (m_scopes.empty()) {
        TESERRA_ASSERT(m_valueCount == 0, "A JSON document has one top-level value");
        ++m_valueCount;
        return;
    }
    Scope& scope = m_scopes.back();
    if (scope.isObject) {
        TESERRA_ASSERT(scope.keyWritten, "A member of a JSON object needs key() first");
        scope.keyWritten = false;
        return; // key() wrote the separator
    }
    separate(scope);
    scope.hasMembers = true;
}

void JsonWriter::writeString(std::string_view value) {
    m_text += '"';
    for (const char character : value) {
        switch (character) {
            case '"':
                m_text += "\\\"";
                break;
            case '\\':
                m_text += "\\\\";
                break;
            case '\n':
                m_text += "\\n";
                break;
            case '\r':
                m_text += "\\r";
                break;
            case '\t':
                m_text += "\\t";
                break;
            default:
                if (static_cast<unsigned char>(character) < 0x20) {
                    const auto code = static_cast<unsigned char>(character);
                    m_text += "\\u00";
                    m_text += kHexDigits[code >> 4U];
                    m_text += kHexDigits[code & 0xFU];
                } else {
                    m_text += character;
                }
        }
    }
    m_text += '"';
}

JsonWriter& JsonWriter::beginObject(Layout layout) {
    const bool expanded = expandsHere(layout);
    beforeValue();
    m_text += '{';
    m_scopes.push_back({.isObject = true, .expanded = expanded});
    return *this;
}

JsonWriter& JsonWriter::endObject() {
    TESERRA_ASSERT(!m_scopes.empty() && m_scopes.back().isObject && !m_scopes.back().keyWritten,
                   "endObject() closes an object whose last key has its value");
    const Scope scope = m_scopes.back();
    m_scopes.pop_back();
    if (scope.expanded && scope.hasMembers) {
        newLine(m_scopes.size());
    }
    m_text += '}';
    return *this;
}

JsonWriter& JsonWriter::beginArray(Layout layout) {
    const bool expanded = expandsHere(layout);
    beforeValue();
    m_text += '[';
    m_scopes.push_back({.expanded = expanded});
    return *this;
}

JsonWriter& JsonWriter::endArray() {
    TESERRA_ASSERT(!m_scopes.empty() && !m_scopes.back().isObject, "endArray() closes an array");
    const Scope scope = m_scopes.back();
    m_scopes.pop_back();
    if (scope.expanded && scope.hasMembers) {
        newLine(m_scopes.size());
    }
    m_text += ']';
    return *this;
}

JsonWriter& JsonWriter::key(std::string_view name) {
    TESERRA_ASSERT(!m_scopes.empty() && m_scopes.back().isObject && !m_scopes.back().keyWritten,
                   "key() names the next member of an object");
    Scope& scope = m_scopes.back();
    separate(scope);
    scope.hasMembers = true;
    scope.keyWritten = true;
    writeString(name);
    m_text += ": ";
    return *this;
}

JsonWriter& JsonWriter::null() {
    beforeValue();
    m_text += "null";
    return *this;
}

JsonWriter& JsonWriter::boolean(bool value) {
    beforeValue();
    m_text += value ? "true" : "false";
    return *this;
}

JsonWriter& JsonWriter::integer(i64 value) {
    beforeValue();
    std::array<char, 24> digits{};
    const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), value);
    m_text.append(digits.data(), result.ptr);
    return *this;
}

JsonWriter& JsonWriter::number(f64 value) {
    beforeValue();
    if (!std::isfinite(value)) {
        m_text += "null";
        return *this;
    }
    std::array<char, 40> digits{};
    // The shortest text that reads back as the same value. A whole number gets a ".0", so that it reads
    // back as a real number, as it was written.
    const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), value);
    const std::string_view written(digits.data(), static_cast<usize>(result.ptr - digits.data()));
    m_text += written;
    if (written.find_first_of(".eE") == std::string_view::npos) {
        m_text += ".0";
    }
    return *this;
}

JsonWriter& JsonWriter::string(std::string_view value) {
    beforeValue();
    writeString(value);
    return *this;
}

} // namespace teserra::assets
