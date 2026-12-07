#pragma once
#include <span>
#include <string>
#include <filesystem>
#include <cstdint>

namespace ysm {

std::string contentSha256(std::span<unsigned char const> bytes);
std::string contentFileSha256(std::filesystem::path const& file, std::uint64_t maximum);
}
