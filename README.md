# YsmBedrock

[English](#english) · [简体中文](#简体中文)

> [!IMPORTANT]
> 导入模组前，请先在对应的 Minecraft 实例中安装 **LeviLamina 客户端版**。  
> Install **LeviLamina Client** in your Minecraft instance before importing the mod.

![YsmBedrock gameplay screenshot / YsmBedrock 实机截图](docs/images/gameplay.webp)

## English

YsmBedrock is an unofficial Windows client port of [Yes Steve Model](https://github.com/YesSteveModel/YesSteveModel) for Minecraft Bedrock Edition. Wear custom YSM models, switch textures, and play custom animations and emotes.

### Requirements

- Windows x64 and Minecraft Bedrock Edition **1.26.60.05**.
- LeviLauncher installs **0.29.53** with LeviLamina Client **26.60.10 or newer**. In-game testing used **26.60.13**. [Get LeviLamina Client](https://github.com/LiteLDev/LeviLamina/releases/tag/v26.60.13)

### Features

- Import supported `.ysm` files, model ZIP archives, and model folders. The public installers include Wine Fox and Magical Wine Fox.
- Preview and equip models, switch textures, manage favorites, and adjust model settings. Play custom actions from the emote wheel.
- Sync models and appearances in friend rooms with the host's permission. Use the same YsmBedrock version on both sides.
- The English and Chinese interfaces follow Minecraft's language. The interface falls back to English for other game languages. Model text uses author-provided translations where available, with built-in translations for common model and emote labels. Some custom labels may still appear in their original language.
- The menu supports four themes (Midnight, Light, Forest, and Violet), sharper icons and text, cached UI layouts, and asynchronous model previews with adjustable quality and a frame-rate limit up to 60 FPS.

### Installation and usage

Version **0.29.47** improves performance with complex models and maps YSM arms to supported add-ons that use the player skin. It also fixes Elaina's low-resolution texture in 初浔计划 and imports models such as Firefly that redefine an animation controller in a later file. [0.29.47 release notes (Chinese)](docs/0.29.47.md)

1. Install LeviLamina Client in the matching Minecraft instance, then exit the game before importing the mod.
2. In your launcher's **Mod Management → LeviLamina → Import Mod**, select the matching file. Published packages are available on the [releases page](https://github.com/XiaViolet/YsmBedrock/releases).

   | Launcher | Package |
   | --- | --- |
   | LeviLauncher | `YsmBedrock-0.29.53.mcmod` |
   | BedrockBoot | `YsmBedrock-0.29.53-BedrockBoot.zip` |

3. Enter a world, press `Alt+Y` to open the model library, and select **Equip Model** after choosing a model.
4. Press `Z` to open the emote wheel.

In 0.29.49, **Local Settings → Controls & Compatibility** lets you rebind both shortcuts and shows which TaCZ interface is available. TaCZ 1.2.0-beta.1 provides native third-person arm poses. Playing a model’s authored aim, fire and reload clips also requires a TaCZ build with the v1 animation interface and a model containing the corresponding clips.

TaCZ also uses `Z` for weapon customization by default. If both menus open, rebind the YSM wheel or TaCZ’s customization key. With 0.29.49 on both clients, YSM sends the shooter's v1 fire and reload state through the room. Observers play the matching clips for the equipped gun. Joining a room during a reload skips the old one-shot.

For each pose or action, the adapter first looks for the model’s clip for that gun, then its weapon category. Recoil and reload use a separate one-shot channel so later keyframes can play after a shot. Models can override this channel with `player.fire`. [Java YSM’s TaCZ adapter](https://github.com/YesSteveModel/YesSteveModel/blob/3ec7068136f9a6a07d0eb227d69b20b8bcc00d85/src/main/java/com/elfmcys/ysm/client/compat/tacz/TacCompatInner.java)

### Build

Install [xmake](https://xmake.io/), Visual Studio 2022 Build Tools with C++ and the Windows SDK, and LLVM (`clang-cl`). Run this command from the project root in an x64 developer terminal.

```powershell
.\tools\build.ps1
```

The script builds the mod DLL and `ysm-inspect.exe`. To generate launcher archives, run [`tools/package.ps1`](tools/package.ps1) separately with the legacy v3 reader `YsmLegacyV3.dll` and both bundled model archives in place.

For the native equipment test on LeviLamina Client 26.60.13, run `.\tools\build.ps1 -EquipmentBackend native`. Use `compare` on an isolated instance to record paired grip and arm poses in `mods/YsmBedrock/equipment-ab.csv`. The comparison adds timing overhead. Use the native and legacy builds for frame-rate measurements.

Development packages use the build date in the filename and launcher description. The manifest retains the last approved release version. Use `-Release` only after the maintainer chooses the release number.

### Credits and documentation

Launcher icon from the original [Yes Steve Model project on Modrinth](https://modrinth.com/mod/yes-steve-model).

XiaViolet maintains the Bedrock port. OpenAI Codex wrote most of the original port code. [RadiantByte](https://github.com/RadiantByte) contributed the new localization and UI work in [PR #1](https://github.com/XiaViolet/YsmBedrock/pull/1).

- [Feature guide](docs/项目功能手册.md) · [Friend-room synchronization](docs/0.29.19-房间模型同步.md) · [Server relay setup](docs/联机使用.md)
- [Source](src/) · [Regression tests](tests/) · [Build and maintenance](docs/维护框架.md)
- [Third-party notices](THIRD_PARTY_NOTICES.md) · [Licenses](licenses/) · [Wine Fox credits](licenses/wine-fox-source.json) · [Magical Wine Fox credits](licenses/magical-wine-fox-source.json)
- [Previous releases](https://github.com/XiaViolet/YsmBedrock/releases) · [Report an issue](https://github.com/XiaViolet/YsmBedrock/issues)

When reporting an issue, include your Minecraft, LeviLamina, and YsmBedrock versions and the steps to reproduce it.

---

## 简体中文

YsmBedrock 是 [Yes Steve Model](https://github.com/YesSteveModel/YesSteveModel) 面向 Minecraft 基岩版 Windows 客户端的非官方移植。可以穿戴自定义 YSM 模型、切换贴图，并播放自定义动画和动作。

### 环境要求

- Windows x64 和 Minecraft 基岩版 **1.26.60.05**。
- LeviLauncher 安装 **0.29.53** 要求 LeviLamina 客户端 **26.60.10 或更高版本**。实机复验使用 **26.60.13**。[获取 LeviLamina 客户端](https://github.com/LiteLDev/LeviLamina/releases/tag/v26.60.13)

### 主要功能

- 导入受支持的 `.ysm`、模型 ZIP 或模型文件夹。公开安装包内置酒狐和魔法酒狐。
- 预览和穿戴模型、切换贴图、管理收藏并调整模型设置。通过动作转盘播放自定义动作。
- 获得房主许可后，可以在好友房间同步模型和外观。联机双方请使用同一版 YsmBedrock。
- 中英文界面跟随 Minecraft 的语言设置。其他游戏语言下，界面默认使用英文。模型文本优先采用作者提供的翻译，常见的模型和动作标签有内置译文。部分自定义标签可能仍显示原文。
- 菜单支持四套主题（深蓝、浅色、森林和紫罗兰）、更清晰的图标和文字、界面布局缓存，以及可调画质、最高可设为 60 FPS 的异步模型预览。

### 安装与使用

**0.29.47** 优化了复杂模型的运行性能，并支持把 YSM 手臂映射到使用玩家皮肤的附加包。本版还修复了《初浔计划》中伊蕾娜的贴图失真，以及流萤等模型因动画控制器重名而导入失败的问题。[0.29.47 更新说明](docs/0.29.47.md)

1. 在对应的 Minecraft 实例中安装 LeviLamina 客户端版，退出游戏后再导入模组。
2. 在启动器的「模组管理 → LeviLamina → 导入模组」选择对应文件。已发布的安装包可在[发布页](https://github.com/XiaViolet/YsmBedrock/releases)获取。

   | 启动器 | 安装包 |
   | --- | --- |
   | LeviLauncher | `YsmBedrock-0.29.53.mcmod` |
   | BedrockBoot | `YsmBedrock-0.29.53-BedrockBoot.zip` |

3. 进入世界后按 `Alt+Y` 打开模型库，选中模型后点「穿戴此模型」。
4. 按 `Z` 打开动作转盘。

0.29.49 可以在「本地设置 → 按键与兼容」里修改这两个快捷键，并查看 TaCZ 的接口状态。TaCZ 1.2.0-beta.1 提供第三人称原生手臂姿态。要播放模型作者制作的瞄准、开火和换弹动作，还需要提供 v1 动作接口的 TaCZ，以及包含对应动作的模型。

TaCZ 的枪械改装默认也用 `Z`。如果两个菜单一起打开，可以给 YSM 转盘或 TaCZ 改装换一个按键。双方使用 0.29.49 时，YSM 会把射手本机 v1 接口读到的开火和换弹状态通过房间同步。旁观者按射手当前装备的枪播放对应动作。换弹途中进房会跳过这次已经开始的动作。

每次选择姿势或动作时，适配层先找模型为这把枪制作的动画，再找同类枪械的通用动画。后坐和换弹在独立通道播放，射击冷却结束后仍能播到末尾。模型作者可以用 `player.fire` 自定义这个通道。[Java YSM 的 TaCZ 适配源码](https://github.com/YesSteveModel/YesSteveModel/blob/3ec7068136f9a6a07d0eb227d69b20b8bcc00d85/src/main/java/com/elfmcys/ysm/client/compat/tacz/TacCompatInner.java)

### 从源码构建

安装 [xmake](https://xmake.io/)、含 C++ 和 Windows SDK 的 Visual Studio 2022 Build Tools，以及 LLVM（`clang-cl`）。在 x64 开发者终端进入项目根目录并运行以下命令。

```powershell
.\tools\build.ps1
```

该脚本会构建模组 DLL 和 `ysm-inspect.exe`。生成启动器安装包时，准备好旧版 v3 读取库 `YsmLegacyV3.dll` 和两个内置模型压缩包，再单独运行 [`tools/package.ps1`](tools/package.ps1)。

测试 LeviLamina Client 26.60.13 的原生装备接口可运行 `.\tools\build.ps1 -EquipmentBackend native`。在隔离实例中用 `compare` 构建可记录逐次配对的枪械挂点和手臂姿态，输出到 `mods/YsmBedrock/equipment-ab.csv`。逐次计时有额外开销，整帧对照使用 `native` 和 `legacy` 两种构建。

开发包的文件名和启动器描述使用构建日期，清单沿用最近一次确定的正式版本号。维护者决定发布版本号后，再用 `-Release` 生成按版本号命名的发布包。

### 署名与文档

启动器图标来自 [Modrinth 上的 Yes Steve Model 原项目](https://modrinth.com/mod/yes-steve-model)。

基岩版移植由 XiaViolet 维护，原始移植代码主要由 OpenAI Codex 编写。[RadiantByte](https://github.com/RadiantByte) 在 [PR #1](https://github.com/XiaViolet/YsmBedrock/pull/1) 中贡献了本地化和界面改进。

- [功能手册](docs/项目功能手册.md) · [好友房间同步](docs/0.29.19-房间模型同步.md) · [服务器中继配置](docs/联机使用.md)
- [源码](src/) · [回归测试](tests/) · [构建与维护](docs/维护框架.md)
- [第三方声明](THIRD_PARTY_NOTICES.md) · [许可文件](licenses/) · [酒狐署名](licenses/wine-fox-source.json) · [魔法酒狐署名](licenses/magical-wine-fox-source.json)
- [历史版本](https://github.com/XiaViolet/YsmBedrock/releases) · [提交问题](https://github.com/XiaViolet/YsmBedrock/issues)

反馈问题时，请附上 Minecraft、LeviLamina 和 YsmBedrock 的版本，以及复现步骤。

### 0.29.49

Alice’s bow and trident impacts now show the dark core inside the glowing rim. Blocking a hit with a shield triggers the model’s shield reaction.

临战爱丽丝的弓箭和三叉戟命中后能看到光环内的暗色核心。用盾牌成功挡住攻击时，会播放模型的「盾击」动作。

### 0.29.48
LeviMC auto-install requires LeviLamina Client 26.60.10 or newer. This is an installation rule, not a guarantee for untested game or loader versions. Game binaries are unchanged from 0.29.47; runtime testing was on Minecraft 1.26.60.05 with LeviLamina Client 26.60.12.
LeviMC 官网自动安装要求 LeviLamina Client 26.60.10 或更高。此规则不代表未来版本均已实测。游戏二进制与 0.29.47 相同；实机测试基线是基岩版 1.26.60.05、LeviLamina Client 26.60.12。
