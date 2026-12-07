#pragma once
#include "mc/deps/core_graphics/TextureSetLayerType.h"
#include "mc/deps/minecraft_renderer/renderer/IsMissingTexture.h"
#include "mc/deps/minecraft_renderer/renderer/TextureLoadState.h"
#include <optional>

namespace ysm {
// A live handle can outlast the group's binding after a resource reload. Both must identify this upload.
template<class Group, class Location, class Handle>
bool residentColorTexture(Group& group, Location const& location, Handle const& handle) {
    using Layer = cg::TextureSetLayerType;
    return handle && handle->mIsMissingTexture == IsMissingTexture::No &&
        (static_cast<unsigned char>(handle->mTextureLoadState) & static_cast<unsigned char>(TextureLoadState::LoadedBit)) &&
        group.isLoaded(location, false, Layer::Color) &&
        group.getTexture(location, false, std::nullopt, Layer::Color).mClientTexture == handle;
}
}
