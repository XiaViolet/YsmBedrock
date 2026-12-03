#include "BoneVisual.h"
#include <algorithm>
#include <cmath>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace ysm {
bool collapsedSkinMatrix(std::span<float const, 16> matrix) {
#if defined(_M_X64) || defined(__SSE2__)
    // A collapsed affine transform may carry signed zeros. OR the three
    // basis columns, then discard only the sign bit from each lane.
    auto column = [&](unsigned i) { return _mm_castps_si128(_mm_loadu_ps(matrix.data() + i)); };
    auto basis = _mm_or_si128(_mm_or_si128(column(0), column(4)), column(8));
    auto zero = _mm_cmpeq_epi32(_mm_slli_epi32(basis, 1), _mm_setzero_si128());
    if (_mm_movemask_ps(_mm_castsi128_ps(zero)) != 15) return false;
    auto magnitude = _mm_and_si128(column(12), _mm_set1_epi32(0x7fffffff));
    auto finite = _mm_cmpgt_epi32(_mm_set1_epi32(0x7f800000), magnitude);
    return (_mm_movemask_ps(_mm_castsi128_ps(finite)) & 7) == 7 && matrix[15] == 1;
#else
    return matrix[15] == 1
        && std::all_of(matrix.begin(), matrix.begin() + 12, [](float value) { return value == 0; })
        && std::all_of(matrix.begin() + 12, matrix.begin() + 15, [](float value) { return std::isfinite(value); });
#endif
}
std::vector<BoneVisualPass> planBoneVisualPasses(std::span<BoneVisual const> visuals) {
    std::vector<BoneVisualPass> result;
    for (std::size_t i = 0; i < visuals.size(); ++i) {
        auto const& visual = visuals[i];
        if (visual.alpha == 0) continue;
        auto found = std::find_if(result.begin(), result.end(), [&](auto const& pass) { return pass.visual == visual; });
        if (found == result.end()) result.push_back({visual, {i}});
        else found->bones.push_back(i);
    }
    return result;
}
std::optional<BoneVisual> uniformBoneVisual(std::span<BoneVisual const> visuals) {
    if (!visuals.empty() && std::all_of(visuals.begin() + 1, visuals.end(), [&](auto const& v) { return v == visuals.front(); }))
        return visuals.front();
    return std::nullopt;
}
BoneDrawPlan planBoneDraws(std::span<BoneVisual const> visuals) {
    if (auto uniform = uniformBoneVisual(visuals)) return {uniform, {}};
    return {std::nullopt, planBoneVisualPasses(visuals)};
}
}
