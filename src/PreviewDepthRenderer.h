#pragma once
#include "ModelPreview.h"

namespace ysm {

class PreviewDepthRenderer {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    PreviewDepthRenderer();
    ~PreviewDepthRenderer();
    void clearFrame();

    TextureImage render(PreviewMesh const& mesh, unsigned side);

    TextureImage render(PreviewMesh const& mesh, unsigned width, unsigned height);
};
}
