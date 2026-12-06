#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

bool DecodeMapImage(const uint8_t* encodedData, size_t encodedSize,
                    uint32_t& textureWidth, uint32_t& textureHeight,
                    uint32_t& contentWidth, uint32_t& contentHeight,
                    std::vector<uint8_t>& rgbaPixels, std::string& error);
