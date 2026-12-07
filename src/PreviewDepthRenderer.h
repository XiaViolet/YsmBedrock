#pragma once
#include "PreviewTypes.h"
#include "ImageCodec.h"
#include <span>

namespace ysm {

class PreviewDepthRenderer {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    PreviewDepthRenderer();
    ~PreviewDepthRenderer();
    void clearFrame();
    std::uint64_t skinUploadCount() const;

    std::uint64_t geometryUploadCount() const;
    std::uint64_t targetAllocationCount() const;
    TextureImage renderRigged(PreviewRigDraw const& draw, unsigned width, unsigned height);
    std::vector<TextureImage> renderRiggedBatch(std::span<PreviewRigDraw const> draws, unsigned width, unsigned height);
    bool submitRiggedBatch(std::span<PreviewRigDraw const> draws, unsigned width, unsigned height);
    std::vector<TextureImage> pollRiggedBatch();
    void discardPendingBatches();
    TextureImage render(PreviewMesh const& mesh, unsigned side);

    TextureImage render(PreviewMesh const& mesh, unsigned width, unsigned height);
};
}
