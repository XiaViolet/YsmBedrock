#pragma once

#include "PreviewTypes.h"
#include "ui/UiTypes.h"
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>

namespace ysm::ui {

inline constexpr float javaPreviewBoxX = 5.f;
inline constexpr float javaPreviewBoxY = 29.f;
inline constexpr float javaPreviewBoxWidth = 125.f;
inline constexpr float javaPreviewBoxHeight = 171.f;

inline constexpr float javaPreviewFill = .79f;

inline constexpr float javaPreviewCenterY = .50f;

inline constexpr float javaPreviewMaxFill = .95f;

inline void applyJavaPreviewFraming(PreviewMesh& mesh, float zoom = 1.f) {
    if (mesh.vertices.empty()) return;
    float const scale = std::isfinite(zoom) && zoom > 0.f ? zoom : 1.f;
    float const current = previewFrameFill * scale;
    float const target = std::min(javaPreviewFill * scale, javaPreviewMaxFill);
    if (!(current > 0.f)) return;
    float const k = target / current;
    float const shift = javaPreviewCenterY - .5f;
    for (auto& vertex : mesh.vertices) {
        vertex.x = .5f + (vertex.x - .5f) * k;
        vertex.y = .5f + (vertex.y - .5f) * k + shift;
    }
}

inline constexpr double javaLibraryPixelsPerBlock = 70.0;
inline constexpr double javaLibraryStandingHeightBlocks = 1.8;
inline constexpr double javaLibraryModelUnitsPerBlock = 16.0;
inline constexpr double javaLibraryModelLiftBlocks = .01;

inline PreviewCamera javaLibraryPreviewCamera(UiRect const& box, float pointerX, float pointerY,
    PreviewCamera const& manual) {
    constexpr PreviewCamera defaultCamera{};
    PreviewCamera camera{manual.yaw - defaultCamera.yaw, defaultCamera.pitch - manual.pitch,
        manual.zoom, manual.panX, manual.panY};
    if (pointerX >= 0.f && pointerY >= 0.f && std::isfinite(pointerX) && std::isfinite(pointerY)) {
        constexpr float mouseDivisor = 40.f, bodyFactor = 20.f, headFactor = 40.f;
        float const yaw = std::atan((box.x + box.w / 2.f - pointerX) / mouseDivisor);
        float const pitch = std::atan((box.y + box.h / 2.f - pointerY) / mouseDivisor);
        camera.yaw -= yaw * bodyFactor;
        camera.pitch += pitch * bodyFactor;
        camera.headYaw = -yaw * (headFactor - bodyFactor);
        camera.headPitch = pitch * bodyFactor;
    }
    return camera;
}

inline glm::dvec2 javaLibraryProject(PreviewCamera const& view, glm::dvec3 const& point) {
    double const scale = javaLibraryPixelsPerBlock * view.zoom;
    return {.5 + view.panX + point.x * scale / (javaLibraryModelUnitsPerBlock * javaPreviewBoxWidth),
            .5 + (view.panY * javaPreviewBoxWidth + scale * (.5 * javaLibraryStandingHeightBlocks
                + point.y / javaLibraryModelUnitsPerBlock)) / javaPreviewBoxHeight};
}

inline UiRect javaPreviewRect(float panelX, float panelY) {
    return {panelX + javaPreviewBoxX, panelY + javaPreviewBoxY, javaPreviewBoxWidth, javaPreviewBoxHeight};
}
}
