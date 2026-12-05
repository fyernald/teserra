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
    JsonWriter& beginObject();
    JsonWriter& endObject();
    JsonWriter& beginArray();
    JsonWriter& endArray();

    /// The name of the next member of an object.
    JsonWriter& key(std::string_view name);

    JsonWriter& null();
    JsonWriter& boolean(bool value);
    JsonWriter& integer(i64 value);
    /// A real number, written so that it reads back exactly. NaN and infinity have no JSON spelling and
    /// are written as null.
    JsonWriter& number(f64 value);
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
    };

    // Writes the separator before a value and checks that a value may come here.
    void beforeValue();
    void writeString(std::string_view value);

    std::string m_text;
    std::vector<Scope> m_scopes;
    usize m_valueCount = 0;
};

} // namespace teserra::assets
