# PEOforPS5 · 致谢与第三方来源

## 致敬原作 PoliceEcologyOptimize

感谢 **Frost_Flash**（GitHub [Frost-Flash](https://github.com/Frost-Flash)）创作并公开 [PoliceEcologyOptimize（PEO）](https://github.com/Frost-Flash/PoliceEcologyOptimize)。让路人能为目击的案件报警，让警察也会追捕、拘留和押送 NPC，这些设计给了 PS5 版起点。**PC 玩家请前往[原作发布页](https://github.com/Frost-Flash/PoliceEcologyOptimize/releases)。**

PEOforPS5 由本项目独立维护。我们参考了 [PC 版 v1.54 的设计与代码](https://github.com/Frost-Flash/PoliceEcologyOptimize/tree/02688f70cbed0a85a4c4c6108350e76741e70732)，包括目击报案、追捕调度、警员响应、拘捕押送和手机报警五个模块。手机应用 `phone/vcpd911/icon.png` 直接沿用了原作的 [callVCPD 图标](https://github.com/Frost-Flash/PoliceEcologyOptimize/blob/02688f70cbed0a85a4c4c6108350e76741e70732/src/callVCPD/callVCPD_icon.png)。

仓库首页的 [PEO for PS5 字标](assets/peo-for-ps5.svg) 参考了 Frost_Flash 的 [原版标志](https://github.com/Frost-Flash/PoliceEcologyOptimize/blob/02688f70cbed0a85a4c4c6108350e76741e70732/png/PEO_LOGO.png)。我们用矢量路径重新绘制了红蓝渐变字形、白色描边和中英文标题，加入了「for PS5」平台标识。

原作版权声明为 **Copyright (c) 2026 FrostFlash**，仓库保留 [MIT 许可全文](FrostFlash-LICENSE.txt)。

## 手机框架与构建工具

- 感谢 hadobedo 的 [FruitBasket v0.3.7](https://github.com/hadobedo/FruitBasket/releases/tag/v0.3.7)。五款手机应用链接了该版本 SDK 的 `client.c` 与 `kwrap.c`。可查阅[构建所用的完整源码](https://github.com/hadobedo/FruitBasket/tree/460c8191f0eec90470b9a1b6a05c26ee4dd3b672)和仓库中的 [GNU GPL v3 许可全文](FruitBasket-LICENSE.txt)。请从上方作者发布页单独下载 `FruitBasket.elf`。
- PS5 构建使用 [ps5-payload-dev/sdk v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50)。所需依赖与构建步骤见[构建与测试指南](build_and_test_guide.md)。

## 警员执勤

主角换装参考了 [GrandTheftMenu 的 PS5 衣柜](https://github.com/APOTHEKKER/GrandTheftMenu/blob/main/docs/FEATURES.md#L151-L181)和 [Leonida Dispatch 的制服分区与备份设计](https://github.com/Fritix8477/leonida-dispatch/blob/v1.1.12-fr.3.41/scripts/lib/leonida_dispatch/carriere/uniform.luau)。感谢 hadobedo 公开 [PedSwitcher 的分件换装与还原流程](https://github.com/hadobedo/PedSwitcher/blob/main/pedswap-app/core.c#L434-L615)和[服装分类](https://github.com/hadobedo/PedSwitcher/blob/main/pedswap-app/cats.h)。PEO 使用 FruitBasket 的 PS5 外观接口资料和原有角色生成队列，按班次维护主角的原装与试穿状态。PedSwitcher 采用 [GPL-3.0](https://github.com/hadobedo/PedSwitcher)，无需额外安装该应用。

感谢 Fritix8477 和 [Leonida Dispatch FR.3.41](https://github.com/Fritix8477/leonida-dispatch/tree/v1.1.12-fr.3.41) 的贡献者。警局报到、警种分工、限时接警、现场拘捕、车组与职业晋升参考了[原项目的模块说明](https://github.com/Fritix8477/leonida-dispatch/blob/v1.1.12-fr.3.41/GUIDE-DU-MOD.md)。13 个站点的位置依据[主脚本中的站点表](https://github.com/Fritix8477/leonida-dispatch/blob/v1.1.12-fr.3.41/scripts/leonida_dispatch.luau#L465-L481)整理。39 项警情分类、昼夜权重和场所条件参考[警情定义](https://github.com/Fritix8477/leonida-dispatch/blob/v1.1.12-fr.3.41/scripts/lib/leonida_dispatch/missions/calls.luau)。[场所数据表](https://github.com/Fritix8477/leonida-dispatch/blob/v1.1.12-fr.3.41/scripts/lib/leonida_dispatch/missions/places.luau)注明坐标来自 VISE。PS5 版在 `callout_places.h` 中保留 809 个点的类别和米制坐标，以此寻找可用街道和现场角色。

原项目采用 GPL-3.0。PS5 版以 C 实现，未打包 PC 启动器、脚本、插件或语音资源。

v1.44.0 源码版沿用上述警情分类。PEOforPS5 的[随机事件生成器](../src/resident/crime_generator.h)负责挑选时机与地点，[现场模块](../src/resident/mod_callouts.c)核对实际出现的人车和目击记录，[执勤调度](../src/resident/duty_dispatch.c)从已发现的现场和既有案件中安排工作。无线电里的 39 种警情说明仅供查阅。

### 执勤界面与字形

再次感谢 [Leonida Dispatch 的作者和贡献者](https://github.com/Fritix8477/leonida-dispatch/tree/v1.1.12-fr.3.41)。手柄执勤功能参考了原作的[执勤菜单、巡逻 HUD、调度报文和无线电](https://github.com/Fritix8477/leonida-dispatch/blob/v1.1.12-fr.3.41/GUIDE-DU-MOD.md#L207-L224)以及[快速增援菜单](https://github.com/Fritix8477/leonida-dispatch/blob/v1.1.12-fr.3.41/GUIDE-DU-MOD.md#L260)。我们用 PS5 的手柄输入和 HUD 绘制接口重新实现这些操作，接入 PEO 的现场处置、案件与调度模块。

感谢 [LPDFR（Leonida Police Department First Response）](https://github.com/LPDFRMOD/LPDFR) 团队。v1.44.0 的分组菜单、上岗时选择制服和配车、车载电脑与前后雷达参考了其[界面与交互设计](https://github.com/LPDFRMOD/LPDFR#what-you-can-do)。PEOforPS5 使用自己的案件数据和 PS5 绘制接口，独立实现了手柄操作、二维示意图和固定位置的核查卡。未复制 LPDFR 的代码、图像或音频资源，也无需安装 LPDFR。

v1.50.2 的警频和执勤字形来自 [Veyra 的字体目录](https://github.com/Likely7/Veyra-NRVideo/tree/main/qml/Veyra/overlay/fonts)。[生成工具](../tools/gen_duty_font.py)将下列字体栅格化为界面所需的点阵子集。ELF 只含这些字形，原始字体文件不随程序分发。

- Source Han Sans SC Medium，© 2014–2025 Adobe，保留字体名称 Source。[SIL Open Font License 1.1](licenses/SourceHanSansSC-OFL.txt)。原始文件 SHA-256 为 <code>1df61d31687d04fd2f928a3bb6ca6cd61f0e988cc267cf317f32406edbb49f70</code>。
- Roboto Condensed Medium，Copyright 2011 Google Inc. All Rights Reserved. [Apache License 2.0](licenses/RobotoCondensed-Apache-2.0.txt)。原始文件 SHA-256 为 <code>05c3af935b32be3ac46270d8e6a4c37b55fb4e8cc5407e5165afe46b85de70db</code>。
- 早期版本使用 [Noto Sans SC](https://github.com/google/fonts/tree/main/ofl/notosanssc)，见[版权声明与许可](licenses/NotoSansSC-OFL.txt)。

职业账户参考 [Leonida Dispatch 的初始资金和经验结算](https://github.com/Fritix8477/leonida-dispatch/blob/v1.1.12-fr.3.41/scripts/lib/leonida_dispatch/carriere/locker.luau#L18-L44)。购置装备选用 PS5 版已经支持的武器，定价参考[原作同类装备](https://github.com/Fritix8477/leonida-dispatch/blob/v1.1.12-fr.3.41/scripts/lib/leonida_dispatch/carriere/locker.luau#L542-L547)。

### 执勤电台

调度电台使用游戏原生音频。派单详情和处置回执由本项目以文字显示。发行包不附带语音库或游戏录音。

## Radio 字幕

PEO 的左上角警情卡参考了 Veyra-NRVideo 的[警频 HUD 交互说明](https://github.com/Likely7/Veyra-NRVideo/blob/main/docs/POLICE_HUD_UNIFIED_2026-12-06.md)和[警频界面](https://github.com/Likely7/Veyra-NRVideo/blob/main/qml/Veyra/overlay/PoliceChannelOverlay.qml)。显示、现场合案和支援状态使用 PEO 自身的 HUD 及案件数据实现，发行文件不包含 Qt 或 Veyra 的数据库。


感谢 bemfavivaEC807E52 公开 [gtavi-ps5-native-subs v1.0.3](https://github.com/bemfavivaEC807E52/gtavi-ps5-native-subs/tree/fc29ad8ff851813d2be588b9cb969448c4a18da8)。PEO v1.45.1 的音轨读取与输出判断改编自提交 `fc29ad8ff851813d2be588b9cb969448c4a18da8` 的 [rage_tracker.h](https://github.com/bemfavivaEC807E52/gtavi-ps5-native-subs/blob/fc29ad8ff851813d2be588b9cb969448c4a18da8/src/ps5/rage_tracker.h) 和 [rage_tracker.cpp](https://github.com/bemfavivaEC807E52/gtavi-ps5-native-subs/blob/fc29ad8ff851813d2be588b9cb969448c4a18da8/src/ps5/rage_tracker.cpp)。改编代码沿用 GPL-3.0-or-later，见仓库内的 [GNU GPL v3 许可全文](FruitBasket-LICENSE.txt)。

- [PEO 的音轨读取部分](../src/radio/rage_tracker.cpp)保留了 `RageReader`、`classify_media` 与 `is_audible_police`，通过[本机适配代码](../src/radio/radio_live.cpp)接入 PEO。[音轨选择逻辑](../src/radio/radio_tracker.cpp)改编自 `RageTracker::observe`，将选中的音轨交给 PEO 自己的[字幕时间线](../src/radio/radio_timeline.c)。
- PEO 依据 [G6SB v1 格式定义](https://github.com/bemfavivaEC807E52/gtavi-ps5-native-subs/blob/fc29ad8ff851813d2be588b9cb969448c4a18da8/src/common/subs_format.h)用 C11 实现[分页读取器](../src/radio/radio_db.c)，只读本机已有的兼容库。ELF 未打包上游字幕库、字体文件或独立字幕程序。
- 字幕通过 PEO HUD 绘制。[字形生成工具](../tools/gen_radio_font.py) 使用与执勤菜单相同的思源黑体生成扩展字形。警情图标由[遮罩生成工具](../tools/veyra_symbols.py)绘制。

### 电台名称与历史对照数据

- v1.45.1 的实时字幕仅用[车载索引](../src/radio/radio_catalog.h)显示台名。v1.45.0 的[索引生成器](../tools/gen_radio_catalog.py)使用本地对照表和 G6SB 元数据，标识来源包括 [vi-data 的电台目录](https://github.com/ragetools/vi-data/blob/83e3ab27f58fd6afef54bd1ba0d0a09052468b33/radio.json)及 GTAVI-LocalizationPlus-Translations 的[音乐](https://github.com/liusihang/GTAVI-LocalizationPlus-Translations/blob/f202392936c87b61f980f1346de8f85219060a0e/catalog/music/resource.json)和[节目](https://github.com/liusihang/GTAVI-LocalizationPlus-Translations/blob/f202392936c87b61f980f1346de8f85219060a0e/catalog/radio/resource.json)元数据。脚本命令名称参考 [Kerosene 电台资料](https://kerosene.gg/research/handbook/radio-and-audio/)。
- v1.45.0 的警员语境标识对照参考了 Likely7 的 Veyra-NRVideo [通缉样本](https://github.com/Likely7/Veyra-NRVideo/blob/293e2c229bda8621f5c5b45815e4d2a458f3934a/scripts/gamesub/tests/fixtures/police_wanted_metadata.json)和[关联样本](https://github.com/Likely7/Veyra-NRVideo/blob/293e2c229bda8621f5c5b45815e4d2a458f3934a/scripts/gamesub/tests/fixtures/police_relations_metadata.json)，以及 liusihang 的 GTAVI-LocalizationPlus-Translations [警频元数据](https://github.com/liusihang/GTAVI-LocalizationPlus-Translations/blob/f202392936c87b61f980f1346de8f85219060a0e/catalog/police_unified/coverage-20261211/radio-dispatch/cues.jsonl)。v1.45.1 的[离线调度测试](../tests/radio/dispatch_replay.cpp)使用 Veyra 元数据核对样本标识。实时匹配不依赖附近警员的语境。

## 模型数据与技术参考

- [Kerosene 人物表](https://kerosene.gg/research/database/peds/)与[车辆表](https://kerosene.gg/research/database/vehicles/)用于筛选警员、帮派成员及执法车辆。人物表还引用了 [DurtyFree 的数据](https://github.com/DurtyFree/gta-vi-data-dumps)。我们按模型名称整理了 101 个警员模型与下列 15 个单位的对应关系。
- 原生接口名称与参数参考 [Kerosene 的 Natives 表](https://kerosene.gg/research/database/natives/)。其中的 GTA VI NativeDB 数据由 [ScriptHook VI](https://github.com/modpapi/scripthook-vi) 贡献者按 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) 发布，经 ViceHook 和 Kerosene 整理。本项目选取相关条目并核对 PS5 版本映射。该许可仅适用于相应的数据库内容。
- 镜头定位参考 [VISE 的骨骼定位](https://github.com/letilav0/VISE/blob/main/scripts/lib/body_rig.luau)和 [Kerosene 的相机研究](https://kerosene.gg/research/world/camera-freecam-noclip/)。执勤和随机警情的设计对照了 [GrandTheftMenu](https://github.com/APOTHEKKER/GrandTheftMenu/releases/tag/v0.9.9) 与 [JusticeMod](https://github.com/goox-oss/JusticeMod/releases/tag/JusticeMod03) 的公开功能。

## 执法记录仪警徽

感谢 GTA Wiki 社区整理这些图样。表中链接指向每张图片的来源页，末列按来源清单记载上传者或作者，不能据此认定版权归属。制作记录仪图集时，我们裁去透明留白、等比缩小并压缩为 BC7 纹理。图样及游戏标识的权利归各自权利人所有，前述软件和数据库许可不涵盖这些图片。

| 缩写 | 执法单位 | GTA Wiki 图片页 | 上传者或作者 |
| --- | --- | --- | --- |
| VCPD | Vice City Police Department | [蓝金圆徽 · 游戏画面](https://gta.wiki/w/File:VCPD-GTAVI-Logo.png) | Monkeypolice188 |
| VBPD | Vice Beach Police Department | [银色警徽 · 游戏贴图](https://gta.wiki/w/File:ViceBeachPoliceDepartment-GTAVI-Badge.png) | Kamikatsu |
| HPD | Hamlet Police Department | [彩色警徽 · 游戏画面](https://gta.wiki/w/File:HamletPoliceDepartment-GTAVI-Logo.png) | TheSecretPower |
| BPD | Belville Police Department | [绿色圆徽 · 社区收录](https://gta.wiki/w/File:BelvillePoliceDepartment-GTAVI-Logo.png) | TheSecretPower |
| WSPD | Waning Sands Police Department | [金色圆徽 · 社区收录](https://gta.wiki/w/File:WSPD-GTAVI-Seal.png) | TheSecretPower |
| APD | Ambrosia Police Department | [盾形车身徽 · 游戏贴图](https://gta.wiki/w/File:AmbrosiaPoliceDepartment-GTAVI-LiveryLogo.png) | Kamikatsu |
| PGPD | Port Gellhorn Police Department | [银色鹰徽 · 游戏贴图](https://gta.wiki/w/File:PortGellhornPolice-GTAVI-Badge2.png) | Kamikatsu |
| CPD | Capri Police Department | [制服警徽 · 游戏贴图](https://gta.wiki/w/File:CapriPoliceDepartment-GTAVI-UniformBadge.png) | Kamikatsu |
| KLPD | Key Lento Police Department | [圆形局徽 · 游戏画面](https://gta.wiki/w/File:KeyLentoPoliceDepartment-GTAVI-Seal.png) | TheSecretPower |
| WBPD | Watson Bay Police Department | [盾形警徽 · 游戏贴图](https://gta.wiki/w/File:WatsonBayPoliceDepartment-GTAVI-Logo.png) | Kamikatsu |
| VDPD | Vice-Dale Police Department | [金色鹰徽 · 游戏画面](https://gta.wiki/w/File:VDPD-GTAVI-Logo.png) | Mr kai5476 |
| LCSO | Leonard County Sheriff's Office | [警长星徽 · 游戏贴图](https://gta.wiki/w/File:LeonardCountySheriff-GTAVI-Logo.png) | Kamikatsu |
| KCSO | Kelly County Sheriff's Office | [警长星徽 · 游戏贴图](https://gta.wiki/w/File:KellyCountySheriff-GTAVI-Logo.png) | Kamikatsu |
| MCSO | Mariana County Sheriff's Office | [警长星徽 · 游戏贴图](https://gta.wiki/w/File:MarianaCountySheriff-GTAVI-Logo.png) | Kamikatsu |
| LSO | Lummox County Sheriff's Office | [警长圆徽 · 游戏贴图](https://gta.wiki/w/File:LummoxCountySheriff-GTAVI-BillboardLogo.png) | Kamikatsu |
