#pragma once

// Writes JSON text (ADR-0025): what save files and other data a game writes are made with. The parser in
// json.hpp only reads.
//
//   JsonWriter writer;
//   writer.beginObject();
//   writer.key("embers").integer(120);
//   writer.key("volume").number(0.8);
//   writer.key("unlocked").beginArray().string("bolts").string("pierce").endArray();
//   writer.endObject();
//   writer.text();   // {"embers": 120, "volume": 0.8, "unlocked": ["bolts", "pierce"]}
//
// With an indent, objects and arrays that are begun as Layout::Expanded put each member on a line of its own,
// which is what files under version control want (one changed value is one changed line); Layout::Inline ones
// stay on one line, such as a vector.
//
//   JsonWriter pretty(2);
//   pretty.beginObject().key("position").beginArray(JsonWriter::Layout::Inline).integer(0).integer(1).endArray()
//   .endObject();  // {\n  "position": [0, 1]\n}

#include <teserra/core/types.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace teserra::assets {

/// Builds one JSON document as text, in call order. The calls must make a document: one top-level value,
/// `key()` before each member of an object and nowhere else, and every begin matched by an end. A mistake
/// asserts in debug builds. Strings are escaped; text that is not valid UTF-8 is written as it is.
class JsonWriter {
public:
    /// Where the members of an object or an array go when the writer has an indent.
    enum class Layout : u8 {
        /// Each member on a line of its own, indented one level deeper (what an object is begun with).
        Expanded,
        /// All on the line of the opening bracket (what an array is begun with, for the numbers of a vector).
        Inline,
    };

    /// A writer that puts everything on one line, as `{"a": 1, "b": [1, 2]}`.
    JsonWriter() = default;
    /// A writer that indents by `indent` spaces per level (0: one line): see Layout. A container inside an
    /// Inline one is Inline, whatever it is begun with, and an empty one is always `{}` or `[]`.
    explicit JsonWriter(u32 indent)
        : m_indent(indent) {}

    /// Opens an object: a value, or the value of a key.
    JsonWriter& beginObject(Layout layout = Layout::Expanded);
    /// Closes the object that is open.
    JsonWriter& endObject();
    /// Opens an array: a value, or the value of a key.
    JsonWriter& beginArray(Layout layout = Layout::Inline);
    /// Closes the array that is open.
    JsonWriter& endArray();

    /// The name of the next member of an object.
    JsonWriter& key(std::string_view name);

    /// Writes `null`.
    JsonWriter& null();
    /// Writes `true` or `false`.
    JsonWriter& boolean(bool value);
    /// Writes a whole number.
    JsonWriter& integer(i64 value);
    /// A real number, written so that it reads back exactly. NaN and infinity have no JSON spelling and
    /// are written as null.
    JsonWriter& number(f64 value);
    /// Writes a string, escaped and in quotes.
    JsonWriter& string(std::string_view value);

    /// Whether the document is complete: one value, with everything closed.
    [[nodiscard]] bool isComplete() const noexcept { return m_scopes.empty() && m_valueCount == 1; }

    /// The text written so far; the document once isComplete().
    [[nodiscard]] const std::string& text() const noexcept { return m_text; }

private:
    struct Scope {
        bool isObject = false;
        bool hasMembers = false;
        bool keyWritten = false;
        bool expanded = false;
    };

    // Writes the separator before a value and checks that a value may come here.
    void beforeValue();
    // The separator before a member of `scope`: ", " on a line, a comma and a new line when expanded.
    void separate(const Scope& scope);
    // Whether a container begun with `layout` is expanded here.
    [[nodiscard]] bool expandsHere(Layout layout) const noexcept;
    void writeString(std::string_view value);
    void newLine(usize depth);

    std::string m_text;
    std::vector<Scope> m_scopes;
    usize m_valueCount = 0;
    u32 m_indent = 0;
};

} // namespace teserra::assets
