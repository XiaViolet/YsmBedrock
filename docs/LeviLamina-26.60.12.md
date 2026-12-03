# LeviLamina 26.60.12 客户端适配

2026-12-02 开发包沿用 YsmBedrock 0.29.46 的清单版本，面向 Windows x64、Minecraft 1.26.60.05。当时的构建和开发包 lip 依赖锁定到 `26.60.12`（`411e1219`），上游客户端符号数据从 `26.60.5-client.18` 更新到 `26.60.5-client.20`。[正式版](https://github.com/LiteLDev/LeviLamina/releases/tag/v26.60.12) · [26.60.10 到 26.60.12 的全部变更](https://github.com/LiteLDev/LeviLamina/compare/v26.60.10...v26.60.12)

## 新接口的取舍

| 上游接口 | 与当前实现的关系及决定 |
| --- | --- |
| `mce::RenderMaterial::getMaterialType()` | 现可链接，返回可空的 `MaterialType`，客户端头文件未列出枚举成员。骨骼自发光取自作者数据，Arke 的叠加还要求特定基础材质、透明度和深度条件。沿用 `BoneVisual.h` 和 `NativeBoneVisual.cpp` 的判断。 |
| `Pass::tryResolveProgram`、帧缓冲及渲染上下文 | 查询程序需要目标 pass 和该次绘制的 flags。YSM 世界绘制沿用游戏提交的网格，菜单预览使用独立深度缓冲。两条路径均无需创建、绑定或销毁游戏当前的帧缓冲。 |
| `CopyTextureTransaction::apply`、`MaterialResourceManager::trim` | 前者处理原生纹理复制，后者清理材质管理器。现有 `NativeTextureUpload` 从模型包 RGBA 创建或更新纹理，并分别绑定法线和 MER/MERS。此次继续使用该上传路径。 |
| `ItemStack::fromDescriptor` | 把网络物品描述符和方块调色板转换为物品栈。装备和望远镜路径已有实际使用槽位、物品栈与视角，新增构造函数没有提供手部骨骼或位置。沿用[现有装备适配](LeviLamina-26.60.10.md)。 |
| `JumpPreventionUtility::getJumpPrevention` | 查询地形是否阻止跳跃。作者脚本所需的玩家运动状态继续从实体读取，避免把“允许跳跃”当成“正在跳跃”。 |
| `LevelChunkPacket`、`ResourcePackManager::removeIf`、`EditorFacet::navigateUri` | 分别服务于区块序列化、卸载资源包和编辑器导航。模型由现有房间协议传输，模型库直接读取作者包，菜单输入由当前客户端处理。本次上游差异未修改 `ll/api/network`、装备挂点或鼠标接口。 |

0.29.47 的目录自动安装和手动安装接受同一游戏版本上的 26.60.7 至 26.60.12；构建依赖固定为 26.60.12。升级后的验收可用 `tools/build.ps1 -Test` 和 `tests/run_release_package.ps1 -ArtifactDirectory <打包目录>` 复跑。

## 本次验证

- 使用 26.60.12 的客户端 SDK 和 client.20 构建了 Windows x64 游戏 DLL 与检查器，983 项自动回归通过。
- 用 LLVM 核对六个版本的 LeviLamina.dll（26.60.7 至 26.60.12），都导出了该模组 DLL 导入的 81 个加载器符号。模组从游戏运行时延迟导入的 156 个符号与已发布的 0.29.46 完全一致。
- BeDD 独立客户端使用 26.60.12 和 client.20，在已有平坦测试世界中启用 Arke 和 Photon v1.4。画面可见临战爱丽丝机甲和烟尘，Alt+Y 可打开模型库，Z 可打开动作转盘并显示纸娃娃。此次游戏内验证范围为单人，旧加载器各版本的符号核对不能替代逐版实机回归。
