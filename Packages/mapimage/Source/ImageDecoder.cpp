#include "ImageDecoder.h"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#define STB_IMAGE_RESIZE_STATIC
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb_image_resize2.h>

#include <algorithm>
#include <limits.h>
#include <string.h>

namespace
{
constexpr uint32_t kMaxSourceDimension = 2048;
constexpr uint64_t kMaxSourcePixels = 1024 * 1024;
constexpr uint32_t kMaxTextureDimension = 1024;

uint32_t NextPowerOfTwo(uint32_t value)
{
    uint32_t result = 1;
    while (result < value && result < kMaxTextureDimension)
    {
        result <<= 1;
    }
    return result;
}
}

bool DecodeMapImage(const uint8_t* encodedData, size_t encodedSize,
                    uint32_t& textureWidth, uint32_t& textureHeight,
                    uint32_t& contentWidth, uint32_t& contentHeight,
                    std::vector<uint8_t>& rgbaPixels, std::string& error)
{
    if (encodedData == nullptr || encodedSize == 0 ||
        encodedSize > static_cast<size_t>(INT_MAX))
    {
        error = "image data is invalid or too large";
        return false;
    }

    static const uint8_t kPngSignature[] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    const bool isPng = encodedSize >= sizeof(kPngSignature) &&
        memcmp(encodedData, kPngSignature, sizeof(kPngSignature)) == 0;
    const bool isJpeg = encodedSize >= 3 &&
        encodedData[0] == 0xFF && encodedData[1] == 0xD8 && encodedData[2] == 0xFF;
    if (!isPng && !isJpeg)
    {
        error = "only PNG and JPEG images are supported";
        return false;
    }
    int sourceWidth = 0;
    int sourceHeight = 0;
    int sourceChannels = 0;
    stbi_uc* decoded = stbi_load_from_memory(
        encodedData, static_cast<int>(encodedSize),
        &sourceWidth, &sourceHeight, &sourceChannels, STBI_rgb_alpha);
    if (decoded == nullptr || sourceWidth <= 0 || sourceHeight <= 0)
    {
        if (decoded != nullptr)
        {
            stbi_image_free(decoded);
        }
        error = stbi_failure_reason() != nullptr ? stbi_failure_reason() :
                                                  "could not decode image";
        return false;
    }

    const uint64_t sourcePixels =
        static_cast<uint64_t>(sourceWidth) * static_cast<uint64_t>(sourceHeight);
    if (static_cast<uint32_t>(sourceWidth) > kMaxSourceDimension ||
        static_cast<uint32_t>(sourceHeight) > kMaxSourceDimension ||
        sourcePixels > kMaxSourcePixels)
    {
        stbi_image_free(decoded);
        error = "source image exceeds the 2048-pixel or 1-megapixel limit";
        return false;
    }

    textureWidth = NextPowerOfTwo(static_cast<uint32_t>(sourceWidth));
    textureHeight = NextPowerOfTwo(static_cast<uint32_t>(sourceHeight));
    const float scale = std::min(
        static_cast<float>(textureWidth) / static_cast<float>(sourceWidth),
        static_cast<float>(textureHeight) / static_cast<float>(sourceHeight));
    contentWidth = std::max(1u, static_cast<uint32_t>(sourceWidth * scale + 0.5f));
    contentHeight = std::max(1u, static_cast<uint32_t>(sourceHeight * scale + 0.5f));

    std::vector<uint8_t> resized(
        static_cast<size_t>(contentWidth) * contentHeight * 4);
    if (contentWidth == static_cast<uint32_t>(sourceWidth) &&
        contentHeight == static_cast<uint32_t>(sourceHeight))
    {
        memcpy(resized.data(), decoded, resized.size());
    }
    else if (stbir_resize_uint8_srgb(
                 decoded, sourceWidth, sourceHeight, 0,
                 resized.data(), static_cast<int>(contentWidth),
                 static_cast<int>(contentHeight), 0, STBIR_RGBA) == nullptr)
    {
        stbi_image_free(decoded);
        error = "could not resize image";
        return false;
    }
    stbi_image_free(decoded);

    rgbaPixels.assign(static_cast<size_t>(textureWidth) * textureHeight * 4, 0);
    for (uint32_t row = 0; row < contentHeight; ++row)
    {
        memcpy(rgbaPixels.data() + static_cast<size_t>(row) * textureWidth * 4,
               resized.data() + static_cast<size_t>(row) * contentWidth * 4,
               static_cast<size_t>(contentWidth) * 4);
    }
    return true;
}
