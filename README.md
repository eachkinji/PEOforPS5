<h1 align="center">
  <img src="docs/assets/peo-for-ps5.svg" width="100%" alt="PEOforPS5 · Police Ecology Optimize · 警察生态优化">
</h1>

<p align="center">
  <a href="https://github.com/eachkinji/PEOforPS5/releases/download/v1.37.0/PEOforPS5_v1.37.0.elf"><strong>下载 PEOforPS5</strong></a>　·　
  <a href="https://github.com/hadobedo/FruitBasket/releases/tag/v0.3.7">FruitBasket 官方下载 ↗</a>　·　
  <a href="docs/fruitbasket.md">安装与按键</a>　·　
  <a href="https://github.com/eachkinji/PEOforPS5/releases/latest">最新发布</a>　·　
  <a href="https://github.com/Frost-Flash/PoliceEcologyOptimize"><strong>前往 PC 原版 ↗</strong></a>
</p>

<p align="center">
  <a href="https://github.com/eachkinji/PEOforPS5/releases/tag/v1.37.0"><img src="https://img.shields.io/badge/PS5-v1.37.0-227a80?style=flat-square" alt="PS5 v1.37.0"></a>
  <a href="https://github.com/hadobedo/FruitBasket/releases/tag/v0.3.7"><img src="https://img.shields.io/badge/FruitBasket-v0.3.7-55508c?style=flat-square" alt="FruitBasket v0.3.7"></a>
  <a href="https://github.com/eachkinji/PEOforPS5/actions/workflows/build-ps5.yml"><img src="https://github.com/eachkinji/PEOforPS5/actions/workflows/build-ps5.yml/badge.svg?branch=main" alt="构建与离线测试"></a>
</p>

**PEOforPS5** 是《GTA VI》PS5 版的警察生态优化模组。路人会目击报案，警员会追捕 NPC。你也可以上岗接警，或从警员、警车和直升机的镜头跟进现场。

> **向 [Frost_Flash](https://github.com/Frost-Flash) 的 [PoliceEcologyOptimize（PEO）](https://github.com/Frost-Flash/PoliceEcologyOptimize) 致敬。** 感谢原作者公开设计和代码。PS5 版参考了原作的目击报案、追捕调度、警员响应、拘捕押送和手机报警机制，也沿用了 VCPD 图标。
>
> 本项目独立维护 PS5 版。[PC 原版下载](https://github.com/Frost-Flash/PoliceEcologyOptimize/releases) · [完整致谢](docs/THIRD_PARTY.md)

## 开始使用

适用版本为 PS5 固件 `13.60` 和 GTA VI `PPSA38500` · `01.002.001`。

1. **下载**　[PEOforPS5_v1.37.0.elf](https://github.com/eachkinji/PEOforPS5/releases/download/v1.37.0/PEOforPS5_v1.37.0.elf) 和 [FruitBasket.elf（作者官方发布页）](https://github.com/hadobedo/FruitBasket/releases/tag/v0.3.7)。
2. **安装**　退出游戏，把两个 ELF 放进 PS5 的 Payload Manager 目录，如 `/data/payloads/`。升级时保留 `peo.ini`。
3. **启动**　确认 ps5debug-NG 已运行 → 启动 FruitBasket → 看到 `FruitBasket is ready` 后启动 PEO → 进入 GTA VI。

四款手机应用随 PEO 自动安装，约 10–15 秒后可在 FruitBasket 的 **Installed** 列表查看。手机首页放不下时按 **L1 / R1** 翻页。[升级与设置](docs/fruitbasket.md#首次使用和升级)

请先保存进度、备份旧版和配置，其他游戏版本请勿直接加载。镜头遮挡、目标回收和与其他插件共存仍需实机验证。

## 四款手机应用

<table>
  <tr>
    <td align="center" width="25%"><a href="docs/fruitbasket.md#vcpd警务平台"><img src="phone/vcpd911/icon.png" width="74" alt="VCPD"><br><strong>VCPD</strong></a></td>
    <td align="center" width="25%"><a href="docs/fruitbasket.md#滴滴打人"><img src="phone/didihit/icon.png" width="74" alt="滴滴打人"><br><strong>滴滴打人</strong></a></td>
    <td align="center" width="25%"><a href="docs/fruitbasket.md#fpv"><img src="phone/peofpv/icon.png" width="74" alt="FPV"><br><strong>FPV 无人机</strong></a></td>
    <td align="center" width="25%"><a href="docs/fruitbasket.md#查看执法记录仪"><img src="phone/peobodycam/icon.png" width="74" alt="记录仪"><br><strong>执法记录仪</strong></a></td>
  </tr>
  <tr>
    <td valign="top">上报警情，切换执勤状态，选择案件并请求支援。</td>
    <td valign="top">选择帮派和车辆，派出小队，设置据点增援波数和人数。</td>
    <td valign="top">从空中观察街区，手动控制无人机的飞行与视角。</td>
    <td valign="top">切换警员、警车和警用直升机，查看时间与所属单位。</td>
  </tr>
</table>

**第一次报案**　在自由漫游中长按 **↑** 打开「AI爽窥」，对准路人，按住 **R1** 约 0.9 秒。看到「已选中」后，按 **×** 举报。想亲自参与追捕，可从 **VCPD → 警员执勤 → 上岗** 进入[执勤模式](docs/fruitbasket.md#警员执勤)。

**同时发生多起警情时**　每名嫌疑人单独立案，地图上的淡蓝核心圈跟随最后目击位置，星级按人数汇总。只有核实为同帮派的成员才会被关联为共犯。失联搜索、围堵和路障主要由游戏原生调度决定。[追捕设置](docs/config_index.md#pursuitdispatch) · [拘捕与押送设置](docs/config_index.md#arrestnpc)

## v1.37.0 · 三路执法记录仪

步行且未通话时，打开手机中的「执法记录仪」，按 **×** 确认，提示出现后 **12 秒内按 ○ 收起手机**，松开扳机并让摇杆回中。

| 频道 | 机位与操作 |
| --- | --- |
| **BODY** · 警员 | 胸前正中、左胸、左肩、双眼四种机位。警员倒地或离开附近时保留当前镜头，实体消失后自动换人。 |
| **DASH** · 警车 | 从警车前挡风玻璃附近观察前方道路。 |
| **AIR** · 直升机 | 用右摇杆转向，**L2 / R2** 缩小或放大，支持 1–6 倍变焦。 |

**↑ / ↓** 切换频道类别　·　**← / →** 或 **L1 / R1** 切换同类目标　·　**○** 退出

三种画面共用游戏时间、单位警徽和滤镜设置。

## 文档与反馈

| 我想了解 | 从这里开始 |
| --- | --- |
| 调整警情、帮派和手机选项 | [配置索引](docs/config_index.md) · [默认配置](config/peo.ini) · [排查与回退](docs/fruitbasket.md#排查与回退) |
| 从源码构建 | [构建指南](docs/build_and_test_guide.md) · [源码](src/) · [手机应用](phone/) |
| 查阅署名与许可 | [第三方来源与 15 枚警徽](docs/THIRD_PARTY.md) · [原作 MIT 许可](docs/FrostFlash-LICENSE.txt) · [FruitBasket GPL v3](docs/FruitBasket-LICENSE.txt) |

欢迎在 [Issues](https://github.com/eachkinji/PEOforPS5/issues) 反馈。请说明固件、游戏版本、PEO 版本、复现步骤以及同时运行的插件。请勿公开令牌、主机地址和个人路径。
