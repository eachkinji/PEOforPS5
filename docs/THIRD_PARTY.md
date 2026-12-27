# PEOforPS5 · 致谢与第三方来源

## 致敬原作 PoliceEcologyOptimize

感谢 **Frost_Flash**（GitHub [Frost-Flash](https://github.com/Frost-Flash)）创作并公开 [PoliceEcologyOptimize（PEO）](https://github.com/Frost-Flash/PoliceEcologyOptimize)。让路人能为目击的案件报警，让警察也会追捕、拘留和押送 NPC，这些设计给了 PS5 版起点。**PC 玩家请前往[原作发布页](https://github.com/Frost-Flash/PoliceEcologyOptimize/releases)。**

PEOforPS5 由本项目独立维护。我们参考了 [PC 版 v1.54 的设计与代码](https://github.com/Frost-Flash/PoliceEcologyOptimize/tree/02688f70cbed0a85a4c4c6108350e76741e70732)，包括目击报案、追捕调度、警员响应、拘捕押送和手机报警五个模块。手机应用 `phone/vcpd911/icon.png` 直接沿用了原作的 [callVCPD 图标](https://github.com/Frost-Flash/PoliceEcologyOptimize/blob/02688f70cbed0a85a4c4c6108350e76741e70732/src/callVCPD/callVCPD_icon.png)。

仓库首页的 [PEO for PS5 字标](assets/peo-for-ps5.svg) 参考了 Frost_Flash 的 [原版标志](https://github.com/Frost-Flash/PoliceEcologyOptimize/blob/02688f70cbed0a85a4c4c6108350e76741e70732/png/PEO_LOGO.png)。我们用矢量路径重新绘制了红蓝渐变字形、白色描边和中英文标题，加入了「for PS5」平台标识。

原作版权声明为 **Copyright (c) 2026 FrostFlash**，仓库保留 [MIT 许可全文](FrostFlash-LICENSE.txt)。

## 手机框架与构建工具

- 感谢 hadobedo 的 [FruitBasket v0.3.7](https://github.com/hadobedo/FruitBasket/releases/tag/v0.3.7)。四款手机应用链接了该版本 SDK 的 `client.c` 与 `kwrap.c`。可查阅[构建所用的完整源码](https://github.com/hadobedo/FruitBasket/tree/460c8191f0eec90470b9a1b6a05c26ee4dd3b672)和仓库中的 [GNU GPL v3 许可全文](FruitBasket-LICENSE.txt)。请从上方作者发布页单独下载 `FruitBasket.elf`。
- PS5 构建使用 [ps5-payload-dev/sdk v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50)。所需依赖与构建步骤见[构建与测试指南](build_and_test_guide.md)。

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
