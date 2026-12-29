# 从源码构建 PEOforPS5

只想在 PS5 上使用模组，请看[下载、安装与启动](../README.md#开始使用)。以下步骤适用于 Linux 和 WSL。

v1.50.2 的[打包清单](../tools/phone_bundle.py)包含五款手机应用。主程序与各应用的职责见[主库架构与 Radio 迁移](../ARCHITECTURE.md)。

## 准备环境

- 安装 Make、Clang 18、LLD 18、LLVM 18、Python 3、NumPy 和 Pillow。Radio 的音轨读取和输出判断使用 Clang 的 C++17 模式编译，PS5 端无需额外的 C++ 运行库。
- 安装 [ps5-payload-sdk v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50)，下文以 `/opt/ps5-payload-sdk` 为例。
- 将 [FruitBasket v0.3.7 源码](https://github.com/hadobedo/FruitBasket/tree/460c8191f0eec90470b9a1b6a05c26ee4dd3b672) 放到 `../FruitBasket`，或按实际位置修改下方变量。构建五款内置应用需要其中的 SDK。

## 编译

在仓库根目录执行以下命令。

```sh
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
export FRUITBASKET_DIR="$PWD/../FruitBasket"
export LLVM_CONFIG=/usr/bin/llvm-config-18
export PATH="/usr/lib/llvm-18/bin:$PS5_PAYLOAD_SDK/bin:$PATH"
export HOST_CC=clang-18

make RES_CC=clang-18 RES_LD=ld.lld-18 syntax-check loader-check all test phone-check
python3 tools/package_phone.py
```

打包后得到 **`build/PEOforPS5_v1.50.2.elf`**。其中包含驻留模块、手柄执勤界面、字幕服务和五款手机应用。执勤菜单独立于手机运行。手机应用仍需 [FruitBasket 框架](https://github.com/hadobedo/FruitBasket/releases/tag/v0.3.7)。[Radio 字幕库](fruitbasket.md#radio)是可复用的本地数据文件，未打进 ELF。无需另行编译或加载上游字幕 ELF。

Windows 用户也可以先在 WSL 中准备上述依赖，然后在 PowerShell 运行 `.\build_wsl.ps1`。可使用 `-SdkPath` 和 `-FruitBasketPath` 指定 WSL 中的路径。

### 驻留模块大小检查

打包时会自动检查驻留模块能否装入 2 MiB 空间。也可以单独运行 `python3 tools/resident_budget.py build/peo_resident.elf`。检查包含零初始化区和 16 KiB 页面对齐。v1.45.1 的驻留模块在磁盘上只有 2,003,608 字节，加载时却需要 2,392,064 字节，超出 288 KiB，因此启动时报「内嵌驻留模块头解析失败」。v1.45.2 改为按需展开字幕字形页。构建超限时会直接报告超出的字节数并停止打包。

### HUD 资源包验证

安装 Python 的 `pyelftools` 后运行 `python3 tools/verify_hud_packs.py build/PEOforPS5_v1.50.2.elf`。检查五包共 36 页的图片和字形是否仅保留在主程序中、基础字形及扩展字形索引是否仍在驻留模块中。缺少此依赖时仍可构建。

首次启动时，查看 `/data/peo/loader.log` 中的 `[HUD]` 记录。在空目录中应安装 5 个包，同版再次启动应复用 5 个。从资源完整的 v1.47.0 升级时应更新两份字形包，复用其余三个。依次检查扫描界面、执勤菜单、记录仪时钟及徽章，再在 Radio 打开双语预览。首次切页可能需要短暂等待。运行中缺页或损坏时使用主程序内置副本，下一次启动时重新核对文件。

### v1.50.2 警情回归

- 运行 `python3 tools/run_tests.py law radio ui`。`tests/law/report_gap_cases.h` 覆盖连发时换证人、失去样本、直报与证词竞争、未受理后解除冷却。`tests/law/crime_reports_test.c` 模拟 16 人在同一轮开枪，每 60 毫秒处理一轮，核对按序提交和超时撤销。
- 路人证词的 `max_tracked_criminals` 新默认值为 16。旧配置沿用文件中的显式数值。日志中的 `stage=capacity` 表示路人取证名额已满，`[CrimeReports] full` 表示直报队列已满，`[CrimeReports] expired` 表示排队的直接证据已过期，`stage=unconfirmed_release` 表示无回执首报的冷却已解除。
- `tests/ui/hud_gfx_test.c` 通过实际绘制入口反复切换绘制余量，检查执勤菜单的当前选项、记录仪全屏滤镜及警频主句能否持续提交。另测布局后换队列、提交为空后同帧重试和成功提交后去重。实机上分别保持菜单、记录仪和警频界面至少 30 秒，按[日志字段](fruitbasket.md#radio)对比请求和提交次数。

`tests/ui/radio_roles.h` 在三种身份和七种状态的组合下检查无描边圆角底、状态标签与灯光范围。`tests/ui/radio_ownership.h` 覆盖两分钟追捕、暂停恢复、匿名结案播报、多案隔离与玩家通缉。`tests/ui/radio_facts.h` 覆盖分开记录观察者、监控与追踪器、双人着装变化、支援指令和高密度警情。`tests/radio/music_hud_test.c` 检查节目与歌曲的分区、字幕避让和多字号播放。

在 PS5 上分别验证本人通缉、自由旁听和本人执勤。观察标题的状态图标、文字与红蓝警灯。本人通缉沿用游戏原生星级。并行两案时，主卡每 4.2 秒只轮换本案嫌犯。单人被捕后，其他在逃人员的资料与已确认支援应继续显示。旁观镜头不能移动蓝圈。检查警车失视后是否驶向最后目击点，重新目击后是否续追。

- 本人被通缉时核对侧边红蓝灯，确认 Radio 主卡不重复显示星星。解除通缉后确认灯光及主卡退出。
- 保持自由状态观察两起案号不同的 NPC 警情。确认收讯扫光、其他案件的星级分布、切案后的案号与人数。关闭地图蓝圈时再次检查。
- 执勤中接手案件，确认顶边左蓝右红，整段交替和六灯分组双闪各持续 2 秒，至少观察两个完整循环。分组时每侧靠外的两灯先闪，再由靠内的两灯补闪。确认执勤只亮顶边和两个上圆角，卡内余光居中向下渐隐，中央无白闪。支援信息展开与收起时，左右竖边、底角和底边都不亮灯。切换到本人通缉时检查两侧内层光晕从中间向上下渐隐，无矩形截断。超过四人时检查自动翻页、星级和已控制人数，降至四人后检查原编号。确认两方身份前只显示行动状态。口述衣着不能自动分配给某个人。
- 同时显示电台或音乐与警情时，检查主卡圆角和顶灯边距。字幕、临时支援通知、其他案件条及标签应保持直角。
- 对照 <code>resident.log</code>，观察至少 35 分钟且超过 31 起新案。记录 <code>prepare_wait</code>、<code>prepare_no_c40</code>、<code>prepare_no_c4a</code>、<code>prepare_neither</code>、<code>prepare_unavailable</code> 和实际绑定回执。仅有提交记录不能证明已经立案。
- 按 <code>[World] started</code> 和 <code>active</code> 区分生成尝试和实际现场，另列加入已有追捕的事件。测试车辆、行人、事故和交火类别时应记录地点与时段。检查同一武装现场附近的冷却，不把原生随机犯罪算作生成器事件。

### Radio 字幕验证

在仓库根目录运行以下离线测试。合成样本覆盖警频、电台、音乐的匹配与时间线，HUD 测试覆盖字号、双语排版、5 页基础和 25 页扩展字形的逐像素校验、异步切页和字形页不可用时的显示。

```sh
python3 tools/run_tests.py assets web radio ui entry law scene
python3 -m unittest tools.test_radio_assets tools.test_phone_bundle tools.test_resident_budget
```

**用本地字幕库回放。** 将下方路径替换为上游 v1.0.3 简体库的实际文件路径。测试使用 CRC32 为 `F2D7515B` 的库，其他版本可能缺少测试指定的记录。

```sh
make radio-replay RADIO_DB="/path/to/subs.raw.bin"
```

[回放测试](../tests/radio/dispatch_replay.cpp)将合成的音轨和输出状态交给匹配逻辑，用真实字幕库查找结果。已覆盖附近无警员时的独立调度、警员与空中支援、静音过滤、重复音轨去重，以及警频与电台节目或音乐同屏。该测试不连接 PS5，无法测出实机采样耗时或识别率。

**检查升级。** 若保有旧版 ELF，安装 Python 的 `pyelftools` 后运行 `python3 tools/test_phone.py --previous-kit build/PEOforPS5_v1.47.0.elf`，核对五款应用更新后是否保留设置和停用状态。将文件名改为 `PEOforPS5_v1.44.0.elf` 可另测四款应用升级到五款。原四款应用继续使用 v14 手机通信格式。Radio 单独读写 `/data/peo/radio.cfg`，从 `/data/peo/radio.v1.state` 读取服务状态。

字幕服务在后台校验 G6SB v1，按需读取数据，页缓存为 64 KiB。字幕复用 PEO HUD，常规构建直接使用 `src/resident/hud_radio_font.h`。如需重新生成字形页，将[上游字体目录](https://github.com/Likely7/Veyra-NRVideo/tree/main/qml/Veyra/overlay/fonts)中的 <code>SourceHanSansSC-Medium.otf</code> 和 <code>RobotoCondensed-Medium.ttf</code> 放到 <code>build/veyra-fonts/</code>，依次运行 <code>python3 tools/gen_duty_font.py</code> 与 <code>python3 tools/gen_radio_font.py</code>。常规构建无需下载字体。使用 `tools/check_radio_assets.py` 检查上游完整资源目录时需保留其中的 `font.otf`，PEO 运行时不读取这个字体文件。

**PS5 验收。** 按 [Radio 操作说明](fruitbasket.md#radio)执行，记录每次实际听到的播音和对应字幕。以下各项仍待实机验证。

| 场景 | 核对项目 |
| --- | --- |
| 有库和缺库时分别触发 8 秒预览并收起手机 | 左上警情卡、左侧警频、右侧媒体三区字形、残影、与执勤界面及镜头的遮挡，反复预览时的内存峰值 |
| 附近没有警员时听中央调度，再分别听地面警员和空中支援 | 对照 `/data/peo/radio.log` 每个角色的 `gate`、`ambiguous` 与现场声音，分别记录命中、漏报和误报。预览和歧义结果单列 |
| 在车内播放节目、切换到音乐、关闭电台 | 字幕与进度是否同步，切台后旧字幕是否清除，警频是否能与媒体同屏。台名只作提示 |
| 持续播放及多路声音重叠 | 长句独立横向滚动，检查刷新和换序是否丢进度。记录 `source`、`scan_ms`、超时次数和字幕延迟。区分读取未就绪、读取超时和正常读取但未匹配 |

### 手柄执勤与 HUD

常规构建使用源码中的 `src/resident/duty_font_dds.h`。若修改菜单、警情或无线电文案并引入新字形，用 [Noto Sans SC 可变字体](https://github.com/google/fonts/tree/main/ofl/notosanssc) 重新生成点阵图集，再构建 ELF。

```sh
python3 tools/gen_duty_font.py --font /path/to/NotoSansSC-VF.ttf
```

`python3 tools/run_tests.py ui entry dispatch fleet document radar vcpd` 检查输入、绘制、派单、车组、核查卡、雷达和调度逻辑。`make phone-check` 覆盖关闭手机后的手柄执勤与案件联动。离线测试无法确认实机手柄映射、屏幕可读性、车辆寻路或 AI 行为。请在 PS5 上按[操作手册](fruitbasket.md#执勤快捷键)复核以下场景。

| 场景 | 预期结果 |
| --- | --- |
| 保持 `[callVCPD]` 的 `enabled=1`，关闭手机应用，长按方向键 → 半秒 | 可标记警局、切换单位、制服、警种和配车。右侧二维示意图随选择更新。预览期间不换装、切镜头或生成车辆。 |
| 分别用自动和指定车型签到，再主动领车 | 上岗后顶部显示游戏时间和执勤状态，主菜单按组高亮。签到不刷车。自动配车跟随警种，指定配车按所选车型申请。若 Stanier G2 为民用变体，改试 Riot。 |
| 步行和驾车时打开菜单，按住方向键滚动，松开后确认和返回 | 不应误触上下车、武器轮盘、手机或冲刺。油门、刹车和转向仍可用。切换主角或断开手柄后不执行遗留操作。 |
| 在派单倒计时内长按 →，分别测试 × 接受、↓ 后 × 拒绝及超时 | 自动打开派单页。更换案号或超时后，旧按键不能操作新派单。 |
| 在菜单内按 □ 暂停接警、回报状态、恢复接警并浏览警情指南 | 核对侧栏报文与本班次无线电记录。没有额外合成语音。指南只显示说明。切换语言后检查缺字、截断和遮挡。 |
| 在菜单内按 △ 测试六类增援和撤回 | 追捕需有可见的逃车司机。本人驾车停稳后可试道路封控。救护车和拖车检查到场情况。撤回额外车组时保留案件调度。 |

### 车载电脑与核查

按[车载电脑与雷达操作](fruitbasket.md#车载电脑与雷达)验证手柄输入、核查记录和雷达表现。

| 场景 | 预期结果 |
| --- | --- |
| 乘客位、普通车辆和警车驾驶位分别打开车载电脑 | 只有执勤时在警车驾驶位停稳才能打开。踩住刹车时可进入。左右切栏目，上下选条目，案号和派单与主菜单一致。 |
| 分别重新按 L2、R2，或起步、换车、下车 | 车载电脑自动关闭，油门和刹车照常可用，旧按键不会误接警。 |
| 开启测速与读牌，先锁前车再让前车离开，解锁后测试后车 | 只在执勤的警车驾驶位显示读数。失联时不改锁其他车辆。未查牌时不显示失窃或过期结论，雷达不触发开单或立案。 |
| 依次检查证件、车牌、酒测和搜查结果，切换主案 | 屏幕固定位置的卡片只显示当前主案已核查的项目。未核查项保持待查。NPC 头顶没有身份标签。 |
| 同一人多次核查，再核查另外 6 人，随后下班重新签到 | 同一人只更新一条记录。车载电脑保留本班次最近 6 人，旧记录不能执行执法操作。下班后核查记录清空，职业进度仍保留。 |

### 随机警情与派单

运行 `python3 tools/run_tests.py dispatch law ui entry` 检查案件与界面联动。以下场景**待实机验证**。除最后一项外，保持[四类随机警情](config_index.md#callouts)开启，选有行人和车流的街区自由漫游。

| PS5 操作 | 预期结果 |
| --- | --- |
| 未上岗时观察街头事件，再上岗并暂停接警 | 两种状态下附近事件仍可发展，路人和警员仍能目击报案。玩家不会收到新派单。 |
| 恢复接警，在没有可接案件时选「请求派单」 | 显示「当前无可用警情」。请求不会在地图上创建新现场。 |
| 分别试拒绝、等待派单超时、接警后退出关注或下岗 | 同一现场的人车不会因这些操作立即消失。已立案的追捕可继续。 |
| 两起事件并存时切换主案 | HUD、盘查对象和增援目标随主案切换。另一案的星级和目击记录独立。 |
| 遇到抢包或交易 | 可在 32 米内观察双方，也可直接拦停嫌疑人查证。接警本身不加星。 |
| 观察事故车辆疏散或交火平息 | 满足清场条件后，现场可自行结束。核对仍在追捕或押送的个人案件。 |
| 关闭四类随机警情，再观察自然发生的犯罪 | 目击、报案和警方追捕仍按原有配置运行。空闲巡警仍可能接到普通巡逻任务。 |

遇到异常时记录操作、主案案号和时间。在 `[World]` 日志中按现场编号 `no` 查看过程。`started` 表示开始准备，`active` 表示现场已生效，`observed` 或 `reported` 表示发现线索或关联已有案件。`participation` 记录接拒情况，`resolved` 表示现场结束，`retired` 的 `reason` 说明移除原因。现场编号与个人案号分开记录。[查看处置方式](fruitbasket.md#随机警情)

### 执勤换装与警员反应

运行 `python3 tools/run_tests.py uniform spawn fleet identity law` 可验证服装分区、角色和服装槽复用、换装中断、搭档单位、执勤保护及案件归属。模拟测试不能确认 PS5 上的实际着装或 AI 行为。

在单独的测试存档中检查以下场景。每轮先下班确认原装，再切换主角。

| 场景 | 预期结果 |
| --- | --- |
| Jason 与 Lucia 分别试穿三家单位的标准制服和专服 | 脸、头发、体型保持原样，衣物完整。下班后原服装及饰品恢复。 |
| 选择便衣并跨辖区巡逻 | 角色衣物不变。警徽、派单提示和搭档仍对应所选单位。 |
| 附近没有同款警员，换装过程中立即下班 | 不应遗留临时警员，也不会在下班后突然换装。 |
| 在警员面前持枪巡逻，随后接手已有案件 | 检查警员的警戒、瞄准和交火反应，记录执勤页案号、人员及星级是否与接案前一致。 |
| 同一现场有两名嫌疑人 | 执勤保护只作用于本班次的主角。两名嫌疑人仍各自立案和调度。 |
| 徒步进入交火区、开枪、切换主案、下岗 | 在岗时不因临时星级退出。下岗后恢复普通玩家规则。 |
| 在警局大厅和路边分别领取警车 | 查看方位、距离和 `[Garage]` 日志，确认空车交付、取消和归还。 |

若提示「换装失败」，先检查 `[Uniform]` 记录以及所选主角、单位、服装和场景。若提示「服装还原待重试」，先保持原主角在自由漫游中，避免覆盖存档。

### 原生调度电台

运行 `python3 tools/run_tests.py vcpd` 检查派单、主案、巡逻任务、报案和模式切换。关闭手机后再用手柄接警，核对自动模式下电台是否开启。原生音频由游戏调度，文字派单可能没有对应语音。

实机检查「常开」「关闭」「自动」三种状态和偏好恢复。关闭时保留文字报文。

## 常用命令

| 命令 | 用途 |
| --- | --- |
| `make test` | 运行离线单元测试 |
| `make radio-replay RADIO_DB="/path/to/subs.raw.bin"` | 使用本地简体库回放合成音轨，验证可听状态、匹配和字幕时间线 |
| `make phone-check` | 检查主程序内置的五款应用和操作流程 |
| `make phone-preview` | 生成手机页面的本地预览 |
| `make phone` | 单独编译五款手机应用 |

构建参数可对照 [GitHub Actions 工作流](../.github/workflows/build-ps5.yml)。依赖和素材的来源见[第三方说明](THIRD_PARTY.md)。
