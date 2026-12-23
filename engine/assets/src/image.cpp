#include <teserra/assets/image.hpp>

#include <teserra/core/assert.hpp>

#include "inflate.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cstring>
#include <memory>
#include <new>
#include <string_view>
#include <utility>

namespace {

// stb_image allocates through operator new, so its memory counts like the rest of the engine's, and tests
// can see that an oversized image is rejected before anything is allocated. The nothrow form, because stb
// expects nullptr when an allocation fails.
void* stbMalloc(std::size_t size) noexcept {
    return ::operator new(size, std::nothrow);
}

void stbFree(void* memory) noexcept {
    ::operator delete(memory);
}

void* stbRealloc(void* memory, std::size_t oldSize, std::size_t newSize) noexcept {
    void* resized = stbMalloc(newSize);
    if (resized != nullptr && memory != nullptr) {
        std::memcpy(resized, memory, std::min(oldSize, newSize));
        stbFree(memory);
    }
    return resized;
}

} // namespace

// The one translation unit that compiles stb_image (ADR-0010):
// - STB_IMAGE_STATIC keeps its functions local, so a game that compiles its own stb_image links too.
// - PNG only (docs/architecture/assets.md#image-decoding): every decoder left out is less code reading
//   untrusted bytes. JPEG or TGA would each be one define, plus a test.
// - Memory only: files are read through the platform layer, never by the decoder.
// The names are stb's configuration macros.
// NOLINTBEGIN(readability-identifier-naming)
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_FAILURE_USERMSG
#define STBI_ASSERT(condition) TESERRA_ASSERT(condition)
#define STBI_MALLOC(size) stbMalloc(size)
#define STBI_REALLOC_SIZED(memory, oldSize, newSize) stbRealloc(memory, oldSize, newSize)
#define STBI_FREE(memory) stbFree(memory)
// NOLINTEND(readability-identifier-naming)
#include <stb_image.h>

namespace teserra::assets {

namespace {

// The reason of stb's last failure on this thread.
std::string_view stbFailureReason() noexcept {
    const char* reason = stbi_failure_reason();
    return reason != nullptr ? std::string_view(reason) : std::string_view("unknown error");
}

struct StbImageDeleter {
    void operator()(stbi_uc* pixels) const noexcept { stbi_image_free(pixels); }
};

} // namespace

Result<ImageData> decodeImage(std::span<const std::byte> bytes, const ImageDecodeConfig& config) {
    if (bytes.empty()) {
        return fail(ErrorCode::InvalidData, Module::Assets, "Image data is empty");
    }
    // stb takes the length as an int.
    if (bytes.size() > static_cast<usize>(INT_MAX)) {
        return fail(ErrorCode::Unsupported, Module::Assets,
                    "Image data of {} bytes is over the decoder's limit of {} bytes", bytes.size(), INT_MAX);
    }
    const auto* data = reinterpret_cast<const stbi_uc*>(bytes.data());
    const int length = static_cast<int>(bytes.size());

    // The header first: the limits are checked before the decoder allocates anything.
    int width = 0;
    int height = 0;
    int fileChannels = 0;
    if (stbi_info_from_memory(data, length, &width, &height, &fileChannels) == 0 || width <= 0 ||
        height <= 0) {
        return fail(ErrorCode::InvalidData, Module::Assets, "Cannot read the image header: {}",
                    stbFailureReason());
    }
    const auto imageWidth = static_cast<u32>(width);
    const auto imageHeight = static_cast<u32>(height);
    if (imageWidth > config.maxDimension || imageHeight > config.maxDimension) {
        return fail(ErrorCode::Unsupported, Module::Assets,
                    "Image of {}x{} pixels is over the limit of {} pixels per side", imageWidth, imageHeight,
                    config.maxDimension);
    }
    constexpr ImageFormat kFormat = ImageFormat::Rgba8;
    const u64 size = u64{imageWidth} * imageHeight * bytesPerPixel(kFormat);
    if (size > config.maxSizeInBytes) {
        return fail(ErrorCode::Unsupported, Module::Assets,
                    "Image of {}x{} pixels decodes to {} bytes, over the limit of {} bytes", imageWidth,
                    imageHeight, size, config.maxSizeInBytes);
    }

    int decodedWidth = 0;
    int decodedHeight = 0;
    const std::unique_ptr<stbi_uc, StbImageDeleter> pixels(
        stbi_load_from_memory(data, length, &decodedWidth, &decodedHeight, &fileChannels,
                              static_cast<int>(bytesPerPixel(kFormat))));
    if (pixels == nullptr) {
        const std::string_view reason = stbFailureReason();
        const ErrorCode code = reason == "Out of memory" ? ErrorCode::OutOfMemory : ErrorCode::InvalidData;
        return fail(code, Module::Assets, "Cannot decode the image: {}", reason);
    }
    // The same bytes went through the same header parser.
    TESERRA_ASSERT(decodedWidth == width && decodedHeight == height);

    const auto* first = reinterpret_cast<const std::byte*>(pixels.get());
    return ImageData{
        .width = imageWidth,
        .height = imageHeight,
        .format = kFormat,
        .pixels = std::vector<std::byte>(first, first + size),
    };
}

} // namespace teserra::assets

namespace teserra::assets {

ImageData cropImage(const ImageData& image, UVec2 position, UVec2 size) {
    TESERRA_ASSERT(position.x + size.x <= image.width && position.y + size.y <= image.height,
                   "cropImage() of {}x{} pixels at ({}, {}) from a {}x{} image", size.x, size.y, position.x,
                   position.y, image.width, image.height);
    ImageData cropped{.width = size.x, .height = size.y, .format = image.format};
    const usize texel = bytesPerPixel(image.format);
    const usize pitch = cropped.rowPitch();
    cropped.pixels.resize(pitch * size.y);
    for (u32 row = 0; row < size.y; ++row) {
        const std::byte* const source =
            image.pixels.data() + (usize{position.y + row} * image.rowPitch()) + (usize{position.x} * texel);
        std::memcpy(cropped.pixels.data() + (usize{row} * pitch), source, pitch);
    }
    return cropped;
}

std::span<const std::string_view> ImageLoader::extensions() const {
    static constexpr std::array<std::string_view, 1> kExtensions{"png"};
    return kExtensions;
}

Result<ImageData> ImageLoader::load(AssetLoadContext& context, std::span<const std::byte> bytes) {
    if (auto* const image = context.prepared<ImageData>()) {
        return std::move(*image);
    }
    return decodeImage(bytes, m_config);
}

Result<PreparedAsset> ImageLoader::prepare(const AssetPrepareContext& /*context*/,
                                           std::span<const std::byte> bytes) const {
    TESERRA_TRY_ASSIGN(ImageData image, decodeImage(bytes, m_config));
    return PreparedAsset::make(std::move(image));
}

Result<void> ImageLoader::reload(AssetLoadContext& /*context*/, std::span<const std::byte> bytes,
                                 ImageData& asset) {
    TESERRA_TRY_ASSIGN(ImageData image, decodeImage(bytes, m_config));
    asset = std::move(image);
    return {};
}

} // namespace teserra::assets

namespace teserra::assets::detail {

namespace {

constexpr u32 kGzipHeaderSize = 10;
constexpr u32 kGzipTrailerSize = 8;
// The flags of a gzip header (RFC 1952, 2.3.1) that add fields before the stream.
constexpr u8 kGzipHeaderCrc = 0x02;
constexpr u8 kGzipExtra = 0x04;
constexpr u8 kGzipName = 0x08;
constexpr u8 kGzipComment = 0x10;

u32 readLittleEndian32(std::span<const std::byte> bytes) noexcept {
    return std::to_integer<u32>(bytes[0]) | (std::to_integer<u32>(bytes[1]) << 8U) |
           (std::to_integer<u32>(bytes[2]) << 16U) | (std::to_integer<u32>(bytes[3]) << 24U);
}

// The CRC-32 of gzip (RFC 1952, 8), bit by bit: layer data is small and decoded once.
u32 crc32(std::span<const std::byte> bytes) noexcept {
    u32 crc = 0xFFFFFFFFU;
    for (const std::byte byte : bytes) {
        crc ^= std::to_integer<u32>(byte);
        for (u32 bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1U) ^ (0xEDB88320U & (0U - (crc & 1U)));
        }
    }
    return ~crc;
}

// Where the deflate stream of a gzip member starts; 0 for a header that is broken or runs past the data.
usize gzipStreamStart(std::span<const std::byte> bytes) noexcept {
    if (bytes.size() < kGzipHeaderSize + kGzipTrailerSize || bytes[0] != std::byte{0x1F} ||
        bytes[1] != std::byte{0x8B} || bytes[2] != std::byte{8}) { // 8: deflate, the only method
        return 0;
    }
    const auto flags = std::to_integer<u8>(bytes[3]);
    usize at = kGzipHeaderSize;
    const usize end = bytes.size() - kGzipTrailerSize;
    if ((flags & kGzipExtra) != 0) {
        if (at + 2 > end) {
            return 0;
        }
        at += 2 + (std::to_integer<usize>(bytes[at]) | (std::to_integer<usize>(bytes[at + 1]) << 8U));
    }
    for (const u8 field : {kGzipName, kGzipComment}) { // zero-terminated
        if ((flags & field) != 0) {
            while (at < end && bytes[at] != std::byte{0}) {
                ++at;
            }
            ++at;
        }
    }
    if ((flags & kGzipHeaderCrc) != 0) {
        at += 2;
    }
    return at < end ? at : 0;
}

} // namespace

bool inflateExactly(std::span<const std::byte> bytes, DeflateFrame frame, std::span<std::byte> out) {
    // stb takes the lengths as ints.
    if (bytes.size() > static_cast<usize>(INT_MAX) || out.size() > static_cast<usize>(INT_MAX)) {
        return false;
    }
    auto* const output = reinterpret_cast<char*>(out.data());
    const int outputSize = static_cast<int>(out.size());
    if (frame == DeflateFrame::Zlib) {
        const int written = stbi_zlib_decode_buffer(
            output, outputSize, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()));
        return written == outputSize;
    }
    const usize start = gzipStreamStart(bytes);
    if (start == 0) {
        return false;
    }
    const std::span<const std::byte> stream = bytes.subspan(start, bytes.size() - kGzipTrailerSize - start);
    const int written = stbi_zlib_decode_noheader_buffer(
        output, outputSize, reinterpret_cast<const char*>(stream.data()), static_cast<int>(stream.size()));
    const std::span<const std::byte> trailer = bytes.last(kGzipTrailerSize);
    return written == outputSize && readLittleEndian32(trailer) == crc32(out) &&
           readLittleEndian32(trailer.subspan(4)) == static_cast<u32>(out.size());
}

} // namespace teserra::assets::detail
