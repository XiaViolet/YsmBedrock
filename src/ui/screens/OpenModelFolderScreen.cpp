#include "YsmUi.h"
#include "ui/UiJava.h"

namespace ysm {
void YsmUi::buildOpenModelFolderPage(ui::Context& ctx) {
    namespace j = ui::java;
    j::panelBox(ctx, {250, 164, 420, 212});
    j::centeredText(ctx, {265, 178, 390, 12}, ctx.tr("模型文件夹", "Model folder"), j::textColor);
    j::text(ctx, {265, 209, 390, 12}, ctx.tr("将 .ysm 或 ZIP 模型放入此目录，然后重载模型库。",
            "Put .ysm or ZIP models in this folder, then reload the library."), j::textColor);
    UiRect pathBox{265, 233, 390, 64};
    auto const path = ctx.data.modelsFolder.empty() ? ctx.tr("模型库尚未就绪", "Model library is not ready") : ctx.data.modelsFolder;
    float y = pathBox.y;
    for (auto const& line : j::split(path, pathBox.w, 5)) {
        j::text(ctx, {pathBox.x, y, pathBox.w, 12}, line, j::muted);
        y += 12;
    }
    if (!ctx.data.message.empty()) j::text(ctx, {265, 291, 390, 12}, ctx.data.message, j::muted);
    if (ctx.builder.hovered(pathBox)) ctx.tooltip(pathBox, path);
    j::flatButton(ctx, {305, 304, 150, 20}, ctx.tr("重载模型库", "Reload library"), "reload");
    j::flatButton(ctx, {305, 330, 150, 20}, ctx.tr("打开文件夹", "Open folder"), "open_models_folder");
    j::flatButton(ctx, {465, 330, 150, 20}, ctx.tr("返回", "Return"), "back");
}
}
