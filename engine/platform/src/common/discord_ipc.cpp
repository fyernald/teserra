#include "common/discord_ipc.hpp"

#include <array>
#include <cstring>
#include <format>

namespace teserra::platform::discord {

namespace {

constexpr usize kHeaderBytes = 8;

void appendU32(std::vector<std::byte>& bytes, u32 value) {
    for (u32 shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
    }
}

[[nodiscard]] u32 readU32(std::span<const std::byte> bytes) {
    u32 value = 0;
    for (usize index = 0; index < 4; ++index) {
        value |= static_cast<u32>(std::to_integer<u8>(bytes[index])) << (8U * static_cast<u32>(index));
    }
    return value;
}

// Appends `"key":"value",` to `json` when `value` is not empty.
void appendString(std::string& json, std::string_view key, std::string_view value) {
    if (!value.empty()) {
        json += std::format("\"{}\":\"{}\",", key, escapeJson(value));
    }
}

// Ends an object whose members each end in a comma: drops the last comma and closes it.
void closeObject(std::string& json) {
    if (json.back() == ',') {
        json.pop_back();
    }
    json += '}';
}

} // namespace

std::vector<std::byte> encodeFrame(Opcode opcode, std::string_view json) {
    std::vector<std::byte> bytes;
    bytes.reserve(kHeaderBytes + json.size());
    appendU32(bytes, static_cast<u32>(opcode));
    appendU32(bytes, static_cast<u32>(json.size()));
    for (const char character : json) {
        bytes.push_back(static_cast<std::byte>(character));
    }
    return bytes;
}

Result<std::optional<Frame>> takeFrame(std::vector<std::byte>& buffer) {
    if (buffer.size() < kHeaderBytes) {
        return std::optional<Frame>{};
    }
    const u32 opcode = readU32(std::span(buffer).first(4));
    const u32 length = readU32(std::span(buffer).subspan(4, 4));
    if (opcode > static_cast<u32>(Opcode::Pong) || length > kMaxFrameBytes) {
        return fail(ErrorCode::InvalidData, Module::Platform,
                    "Discord sent a frame that cannot be one (opcode {}, {} bytes)", opcode, length);
    }
    if (buffer.size() < kHeaderBytes + length) {
        return std::optional<Frame>{};
    }
    Frame frame{.opcode = static_cast<Opcode>(opcode), .json = std::string(length, '\0')};
    std::memcpy(frame.json.data(), buffer.data() + kHeaderBytes, length);
    buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(kHeaderBytes + length));
    return std::optional<Frame>{std::move(frame)};
}

std::string escapeJson(std::string_view text) {
    std::string escaped;
    escaped.reserve(text.size());
    for (const char character : text) {
        switch (character) {
            case '"':
                escaped += "\\\"";
                break;
            case '\\':
                escaped += "\\\\";
                break;
            case '\n':
                escaped += "\\n";
                break;
            case '\r':
                escaped += "\\r";
                break;
            case '\t':
                escaped += "\\t";
                break;
            default:
                if (static_cast<unsigned char>(character) < 0x20) {
                    escaped += std::format("\\u{:04x}", static_cast<unsigned>(character));
                } else {
                    escaped += character; // UTF-8 passes through
                }
        }
    }
    return escaped;
}

std::string handshakeJson(std::string_view applicationId) {
    return std::format(R"({{"v":1,"client_id":"{}"}})", escapeJson(applicationId));
}

std::string activityJson(const Presence* presence, u32 processId, u64 nonce) {
    std::string json =
        std::format(R"({{"cmd":"SET_ACTIVITY","nonce":"{}","args":{{"pid":{})", nonce, processId);
    if (presence == nullptr) {
        return json + "}}";
    }
    json += R"(,"activity":{)";
    appendString(json, "state", presence->state);
    appendString(json, "details", presence->details);
    if (presence->startSeconds || presence->endSeconds) {
        json += R"("timestamps":{)";
        if (presence->startSeconds) {
            json += std::format(R"("start":{},)", *presence->startSeconds * 1000);
        }
        if (presence->endSeconds) {
            json += std::format(R"("end":{},)", *presence->endSeconds * 1000);
        }
        closeObject(json);
        json += ',';
    }
    if (!presence->largeImage.empty() || !presence->smallImage.empty()) {
        json += R"("assets":{)";
        appendString(json, "large_image", presence->largeImage);
        appendString(json, "large_text", presence->largeImageText);
        appendString(json, "small_image", presence->smallImage);
        appendString(json, "small_text", presence->smallImageText);
        closeObject(json);
        json += ',';
    }
    if (presence->partySize != 0 && presence->partyMax != 0) {
        json += std::format(R"("party":{{"size":[{},{}]}},)", presence->partySize, presence->partyMax);
    }
    closeObject(json); // the activity
    return json + "}}";
}

bool isReady(std::string_view json) noexcept {
    return json.find(R"("READY")") != std::string_view::npos;
}

} // namespace teserra::platform::discord
