<h1 align="center">
  <img src="docs/assets/peo-for-ps5.svg" width="100%" alt="PEOforPS5 · Police Ecology Optimize · 警察生态优化">
</h1>

<p align="center">
  <a href="https://github.com/eachkinji/PEOforPS5/releases/download/v1.37.0/PEOforPS5_v1.37.0.elf"><strong>下载已发布版</strong></a>　·　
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

**PEOforPS5** 是《GTA VI》PS5 版的警察生态优化模组。路人会目击报案，警员会追捕 NPC。你可以从警员、警车和直升机的镜头跟进现场。当前源码还支持上岗接警，参与追捕和拘捕。

> **向 [Frost_Flash](https://github.com/Frost-Flash) 的 [PoliceEcologyOptimize（PEO）](https://github.com/Frost-Flash/PoliceEcologyOptimize) 致敬。** 感谢原作者公开设计和代码。PS5 版参考了原作的目击报案、追捕调度、警员响应、拘捕押送和手机报警机制，也沿用了 VCPD 图标。
>
> 本项目独立维护 PS5 版。[PC 原版下载](https://github.com/Frost-Flash/PoliceEcologyOptimize/releases) · [完整致谢](docs/THIRD_PARTY.md)

## 开始使用

适用版本为 PS5 固件 `13.60` 和 GTA VI `PPSA38500` · `01.002.001`。

**已发布版为 v1.37.0**。下方下载链接提供这个版本。要体验手柄执勤、随机警情和 Radio 字幕，请从[当前源码构建 v1.50.2](docs/build_and_test_guide.md)。新版尚待 PS5 实机验证。

1. **下载**　[PEOforPS5_v1.37.0.elf](https://github.com/eachkinji/PEOforPS5/releases/download/v1.37.0/PEOforPS5_v1.37.0.elf) 和 [FruitBasket.elf（作者官方发布页）](https://github.com/hadobedo/FruitBasket/releases/tag/v0.3.7)。
2. **安装**　退出游戏，把两个 ELF 放进 PS5 的 Payload Manager 目录，如 `/data/payloads/`。升级时保留 `peo.ini` 和已有的 `duty.career`。
3. **启动**　确认 ps5debug-NG 已运行 → 启动 FruitBasket → 看到 `FruitBasket is ready` 后启动 PEO → 进入 GTA VI。

已发布版随 PEO 自动安装四款手机应用。源码版自 v1.45.0 起在同一个 PEO ELF 中内置第五款应用 Radio。启动后约 10–15 秒可在 FruitBasket 的 **Installed** 列表查看。手机首页放不下时按 **L1 / R1** 翻页。[升级与设置](docs/fruitbasket.md#首次使用和升级)

请先保存进度、备份旧版和配置，其他游戏版本请勿直接加载。镜头遮挡、目标回收和与其他插件共存仍需实机验证。

## 五款手机应用

<table>
  <tr>
    <td align="center" width="20%"><a href="docs/fruitbasket.md#vcpd警务平台"><img src="phone/vcpd911/icon.png" width="74" alt="VCPD"><br><strong>VCPD</strong></a></td>
    <td align="center" width="20%"><a href="docs/fruitbasket.md#滴滴打人"><img src="phone/didihit/icon.png" width="74" alt="滴滴打人"><br><strong>滴滴打人</strong></a></td>
    <td align="center" width="20%"><a href="docs/fruitbasket.md#fpv"><img src="phone/peofpv/icon.png" width="74" alt="FPV"><br><strong>FPV 无人机</strong></a></td>
    <td align="center" width="20%"><a href="docs/fruitbasket.md#查看执法记录仪"><img src="phone/peobodycam/icon.png" width="74" alt="记录仪"><br><strong>执法记录仪</strong></a></td>
    <td align="center" width="20%"><a href="docs/fruitbasket.md#radio"><img src="phone/peoradio/icon.png" width="74" alt="Radio"><br><strong>Radio</strong></a></td>
  </tr>
  <tr>
    <td valign="top">上报警情、调整派警设置。源码版还可报到执勤、拘捕和押送嫌犯。</td>
    <td valign="top">选择帮派和车辆，派出小队，设置据点增援波数和人数。</td>
    <td valign="top">从空中观察街区，手动控制无人机的飞行与视角。</td>
    <td valign="top">切换警员、警车和警用直升机，查看时间与所属单位。</td>
    <td valign="top">源码版可设置警频、电台和音乐字幕，预览语言与字号。</td>
  </tr>
</table>

**Radio 字幕**　v1.50.2 读取游戏正在播放的音轨，检查声音输出后，从本机字幕库匹配警频、电台节目和音乐。调度中心播音无需附近有警员。可复用原有字幕库，无需另装字幕 ELF。在 [Radio](docs/fruitbasket.md#radio) 选择「预览字幕」，即使缺库也能用 8 秒示例检查画面。当前已通过[离线回放测试](docs/build_and_test_guide.md#radio-字幕验证)，PS5 上的读取耗时和识别率尚待验证。

**第一次报案**　在自由漫游中长按 **↑** 打开「AI爽窥」，对准路人，按住 **R1** 约 0.9 秒。看到「已选中」后，按 **×** 举报。

**同时发生多起警情时**　每名嫌疑人单独立案，地图上的淡蓝核心圈跟随最后目击位置，NPC 星级由 Radio 按案汇总，玩家星级保留原生显示。只有核实为同帮派的成员才会被关联为共犯。默认模式能尝试恢复停滞的同案警车。兼容模式可由巡逻车尝试短时拦停，尚未验证原生 NPC 路障接口。[追捕设置](docs/config_index.md#pursuitdispatch) · [拘捕与押送设置](docs/config_index.md#arrestnpc)

## 手柄执勤、车载电脑与随机警情

自由漫游时，附近的街区可以同时发生多起事件。即使你没有上岗，NPC 也会行动，路人和警员仍能目击报案。上岗后，调度中心从已发现的现场和已有个人案件中派单。拒绝、超时或下岗后，现场仍按游戏进程发展。

收起手机，长按 **方向键 →** 半秒打开执勤菜单。用 **↑ / ↓** 移动高亮项，**← / →** 调整选项，**×** 确认。上岗后，顶部 HUD 显示执勤状态，无线电侧栏显示调度报文。手柄和手机 VCPD 共用同一班次和案件。关闭手机应用后，手柄仍可独立使用。

1. **报到**　标记最近警局，选择单位、制服、警种和配车，右侧会更新二维示意图。到任一警局 30 米内选「签到上岗」。需要领车时，打开「警车与搭档 → 执勤警车」。
2. **接警**　收到派单后，20 秒内长按 **→** 直达派单页，按 **×** 接警或 **↓ 再 ×** 拒绝。短按 **○** 返回，长按 **○** 关闭菜单。
3. **调度**　在菜单内按 **□** 打开无线电，可暂停或恢复接警、请求派单、查阅报文。「警情指南」仅供浏览。按 **△** 请求巡警、特警、车辆追捕、道路封控、救护车或拖车。[查看出动条件](docs/fruitbasket.md#快速增援)
4. **处置**　在「现场处置」拦停、查证、开罚或放行。核查结果显示在固定屏幕卡片上，NPC 头顶不显示身份标签。正式立案后可上铐、押送和移交。
5. **车巡**　在警车驾驶位停稳，打开「车载电脑」查阅案件、本班次核查记录或请求增援。在「测速与读牌」可开关前后雷达、锁定目标。测速和模拟号牌仅供参考。[车载电脑与雷达操作](docs/fruitbasket.md#车载电脑与雷达)

执勤期间主角享有通缉保护，嫌疑人的案件独立处理。调度电台只播放游戏原声。若之前关过电台，可在「无线电 → 调度电台」选「自动」。

手柄按键、HUD、换装和各类支援仍需 PS5 实机验证。首次试用建议另存单人存档，确认下班还原成功后再存档或切换角色。[执勤与换装指南](docs/fruitbasket.md#警员执勤)

| 随机警情 | 数量 | 现场举例 |
| --- | ---: | --- |
| 车辆 | 17 | 酒驾、失窃车、逆行、追车增援 |
| 行人 | 8 | 商店盗窃、扰乱秩序、持械人员 |
| 事故 | 2 | 双车事故、路口连环事故 |
| 多人交火 | 12 | 银行警报、帮派交火、巡逻队遇袭 |

39 种警情共用现有的目击、个人案件和警方调度。抢包或交易可观察经过，也可拦停嫌疑人查证。接警本身不会给人加星。事故车辆驶离、交火平息后，现场可自行结束，个人案件仍独立处理。证件和检测结果由模组模拟。[查看现场处理方式](docs/fruitbasket.md#随机警情) · [PS5 验收场景](docs/build_and_test_guide.md#随机警情与派单)

感谢 Fritix8477 和 [Leonida Dispatch](https://github.com/Fritix8477/leonida-dispatch/tree/v1.1.12-fr.3.41) 的贡献者提供执勤和无线电流程参考。感谢 [LPDFR](https://github.com/LPDFRMOD/LPDFR) 团队在警务菜单、上岗选择、车载电脑与雷达界面上的设计启发。[手柄快捷键](docs/fruitbasket.md#执勤快捷键) · [警情分类与开关](docs/config_index.md#callouts) · [来源说明](docs/THIRD_PARTY.md)

## 三路执法记录仪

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
