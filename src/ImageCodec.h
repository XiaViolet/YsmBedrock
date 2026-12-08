#pragma once
#include <cstddef>
#include <memory>
#include <cstdint>
#include <string>
#include <vector>

namespace ysm {
struct TextureImage {
    std::string path;
    std::uint32_t width = 0, height = 0;
    std::vector<unsigned char> encoded, rgba;
    std::string format;
};
std::shared_ptr<TextureImage const> fitRgbaImage(std::shared_ptr<TextureImage const> source, unsigned maxWidth, unsigned maxHeight);
TextureImage decodeTexture(std::string path, std::vector<unsigned char> bytes, std::size_t decodedBudget);
}
