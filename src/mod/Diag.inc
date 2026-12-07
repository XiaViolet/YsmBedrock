#include "mod/ModCore.h"
#include "mod/RenderSupport.h"

namespace ysm {

std::filesystem::path Mod::animationDiagnostics() const {
    return debugOverlay ? paths::diagnostics(self->getModDir()) / "animation-status.json" : std::filesystem::path{};
}

void Mod::status(std::string const& stage) {
    reports.write("runtime-status.json", Json{{"stage", stage}});
}

void Mod::geometryStatus(ClientSkin const& skin, SerializedSkinRef const& serialized) {
    if (!debugOverlay) return;
    Json report = {{"initialized", skin.mInitialized}, {"loading", skin.mIsLoadingGeometry},
        {"valid_texture", skin.mSkinInfoData->mValid},
        {"full_id", serialized.mSkinImpl->mObject.mFullId}};
    report["loaded_geometry"] = Json::array();
    if (auto group = skin.mClientSkinGeometryGroup) {
        for (auto const& [name, info] : *group->mGeometries) {
            if (!info || !info->mPtr) continue;
            auto const& geometry = *info->mPtr;
            std::size_t boxes = 0, meshParts = 0, meshFaces = 0;
            for (auto const& [bone, node] : *geometry.mNodes) {
                boxes += node.mBoxes->size();
                auto faces = node.mMesh->mTris->size() + node.mMesh->mQuads->size();
                if (faces) { ++meshParts; meshFaces += faces; }
            }
            report["loaded_geometry"].push_back(Json{{"name", name.getString()},
                {"bones", geometry.mNodes->size()}, {"boxes", boxes},
                {"mesh_parts", meshParts}, {"mesh_faces", meshFaces},
                {"texture_dimensions", {geometry.mTextureDimensions->x, geometry.mTextureDimensions->y}}});
        }
    }
    reports.write("render-diagnostics.json", report);
}

}
