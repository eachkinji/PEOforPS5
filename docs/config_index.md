# PEOforPS5 配置索引

[返回首页](../README.md) · [手机应用与按键](fruitbasket.md) · [默认配置](../config/peo.ini)

## 如何修改

1. 退出游戏并备份 `/data/peo/peo.ini`。新装可直接使用默认值，升级时保留现有文件。
2. 按下方目录找到对应的节，例如 `[GangHit]`。在该节内修改已有键值，缺少的键可按默认配置补入。不同节可能有同名设置，例如警方和帮派各有一个 `max_reinforce_waves`。
3. 保存文件，下次启动 PEO 时生效。手机和网页中调整的大部分选项只影响当次运行，电台偏好另存。

本表依照 v1.44.0 源码版默认配置列出 8 节共 143 项。范围包含两端，标注“小数”的值可含小数点。开关用 `0` 表示关闭、`1` 表示开启。`_ms` 表示毫秒，`_sec` 表示秒。执法单位和制服可在手柄或手机执勤页选择，保留到本次模组退出。

[Global（7）](#global) · [callVCPD（16）](#callvcpd) · [GangHit（8）](#ganghit) · [NpcCrimeReport（37）](#npccrimereport) · [PoliceAiFix（21）](#policeaifix) · [PursuitDispatch（32）](#pursuitdispatch) · [ArrestNPC（19）](#arrestnpc) · [Callouts（3）](#callouts) · [跨项规则](#跨项规则)

## Global

任务保护与网页控制台。网页默认关闭，启用前请阅读[访问设置](#跨项规则)。

| INI 键 | 默认 | 范围 | 用途 |
| --- | --- | --- | --- |
| `mission_guard_enabled` | 1 | 0 / 1 | 任务、切人、过场保护 |
| `mission_resume_delay_ms` | 2000 | 0–86400000 | 恢复前的等待时间 |
| `debug_log` | 1 | 0 / 1 | 开启调试记录 |
| `web_ui_enabled` | 0 | 0 / 1 | 启用网页控制台 |
| `web_ui_port` | 6191 | 1024–65535 | 网页监听端口 |
| `web_ui_bind` | 127.0.0.1 | 回环或私网 IPv4 | 网页监听地址 |
| `web_ui_token` | 空 | 空或 16–64 字符 | 控制台访问令牌，留空时禁用网页 |

## callVCPD

设置手机模式、报警等级、警情类型与警方增援。切换手机模式的方法见[首次使用和升级](fruitbasket.md#首次使用和升级)。

保留 `enabled=1`，长按 **方向键 →** 半秒即可打开[独立执勤菜单](fruitbasket.md#执勤快捷键)。关闭手机应用或切换手机模式后，手柄仍可签到、接警、使用无线电和请求[快速增援](fruitbasket.md#快速增援)。

| 手柄菜单 | 生效方式 |
| --- | --- |
| 人员与配车 → 配车 | 签到时确定本班次的领车选项。上岗后在「警车与搭档」申请车辆。 |
| 执勤设置 → 巡逻 HUD | 「精简」在待命时收起顶部详情，收到派单或处理案件时自动展开。仅当前会话生效。 |
| 警车设备 → [测速与读牌](fruitbasket.md#车载电脑与雷达) | 上岗后在警车驾驶位开启。下班时清除雷达开关、目标锁定和本班次人员核查记录。 |

以上选项都在手柄菜单操作，无需修改 INI。

| INI 键 | 默认 | 范围 | 用途 |
| --- | --- | --- | --- |
| `ui_mode` | 1 | 1–3 | 1 常规，2 快捷直报，3 快捷选星 |
| `startup_delay_ms` | 0 | 0–60000 | 快捷入口启动等待 |
| `close_block_grace_ms` | 220 | 0–5000 | 关闭快捷菜单后的按键保护 |
| `block_controls` | 1 | 0 / 1 | 快捷操作占用相关按键 |
| `scanner_radio_mode` | 0 | 0–2，兼容 −1 | 电台 0 自动，1 常开，2 关闭 |
| `enabled` | 1 | 0 / 1 | VCPD 总开关，包含手柄执勤 |
| `phone_app_enabled` | 1 | 0 / 1 | 手机应用及自动安装开关。手柄执勤独立可用 |
| `fruitbasket_enabled` | 1 | 0 / 1 | 1 启用四款 FruitBasket 应用，0 独立界面 |
| `initial_level` | 2 | 1–5 | 初始警情等级 |
| `dispatch_mode` | 1 | 0 / 1 | 1 地点调查，0 玩家通缉 |
| `blue_circle_scanner_audio` | 1 | 0 / 1 | 自动模式在 NPC 被通缉、执勤派单、在办案件和现场警情期间开启游戏原生电台。选择「关闭」后仍保留 HUD 和文字报文 |
| `fake_call_enabled` | 1 | 0 / 1 | 允许指名举报 |
| `max_reinforce_waves` | 255 | 0–10 或 255 | 单案增援轮数。255 不限，0 关闭增援，1–10 按指定轮数封顶。升级时见[跨项规则](#跨项规则) |
| `crime_index` | 1 | 0–119 | 报警事由索引 |
| `gamepad_shortcuts` | 0 | 0 / 1 | 兼容旧快捷配置，模式 1 下切到 3 |
| `anchor_z_offset` | -8.0 | -100–-1（小数） | 地点锚点垂直偏移 |

## GangHit

调整每波人数、据点和车辆，帮派编号见[选择帮派](fruitbasket.md#选择帮派)，武装编号见[队伍武装](fruitbasket.md#队伍武装)。

| INI 键 | 默认 | 范围 | 用途 |
| --- | --- | --- | --- |
| `enabled` | 1 | 0 / 1 | 帮派功能开关 |
| `wave_size` | 3 | 1–12 | 普通和占点订单的每波人数 |
| `max_reinforce_waves` | 5 | 0–10 | 首波之外的增援次数 |
| `hold_radius` | 20 | 5–30 | 占点半径（米） |
| `weapon_tier` | 9 | 0–9 | 队伍配装预设，9 按帮派 |
| `vehicle_style` | 0 | 0–3 | 0 默认，1 面包车，2 摩托，3 轿车或 SUV |
| `faction` | 0 | 0–8 | 0 随机，1–8 指定帮派 |
| `air_support` | 0 | 0 / 1 | 允许特定帮派尝试空中支援 |

## NpcCrimeReport

设置目击报警、同帮派共犯、搜索圈与星级提示。详见[小地图和警方目击](fruitbasket.md#小地图和警方目击)。

| INI 键 | 默认 | 范围 | 用途 |
| --- | --- | --- | --- |
| `attach_description` | 1 | 0 / 1 | 报案附带外貌描述 |
| `one_blue_circle_at_a_time` | 0 | 0 / 1 | 限制间接报案并发 |
| `skip_if_cop_within` | 7.0 | 0–200（小数） | 近处警员已接敌时短暂让行的半径 |
| `report_armed_combat` | 0 | 0 / 1 | 允许仅凭持枪交战识别警情 |
| `stars_carjack` | 2 | 1–5 | 劫车起始星级 |
| `witness_require_los` | 1 | 0 / 1 | 路人核对区域与高差。非枪声事件中超过 10 米的旁观者须面向现场，受害人本人除外 |
| `max_tracked_criminals` | 16 | 1–24 | 路人证词同时跟踪的嫌犯人数上限 |
| `allow_report_when_player_wanted` | 1 | 0 / 1 | 玩家被通缉时仍允许路人报案 |
| `notify_mode` | 1 | 0 / 1 | 路人报警提示 |
| `notify_show_detail` | 0 | 0 / 1 | 提示包含详情 |
| `fallback_delay_ms` | 4000 | 0–18000 | 同一证人连续安全时长，玩家遭近战袭击时最多 1000 毫秒 |
| `report_cooldown_ms` | 30000 | 0–3600000 | 同一目标重复报案冷却 |
| `notify_cooldown_ms` | 5000 | 0–3600000 | 报案提示冷却 |
| `melee_max_target_dist` | 6.0 | 1–50（小数） | 近战目标识别距离 |
| `enabled` | 1 | 0 / 1 | 犯罪扫描与搜索显示总开关 |
| `enable_fallback_report` | 1 | 0 / 1 | 启用路人证词 |
| `report_shooting` | 1 | 0 / 1 | 开枪识别 |
| `report_melee` | 1 | 0 / 1 | 近战识别 |
| `report_carjack` | 1 | 0 / 1 | 劫车识别 |
| `report_hit_and_run` | 1 | 0 / 1 | 肇事逃逸取证及碰撞警员、警车的识别。直接受理还需警察 AI 及直接目击开关 |
| `report_gang_members` | 1 | 0 / 1 | 订单队员参与犯罪识别，并启用同帮派共犯关联 |
| `group_radius` | 40.0 | 0–100（小数） | 已核实同帮派成员的共犯半径（米），不限订单。0 关闭，默认 40 米，原成员超过 1.5 倍半径持续 5 秒后拆场 |
| `player_cordon_shield` | 0 | 0 / 1 | 玩家防驱逐保护，默认关闭。执勤时针对正在攻击的可见主案另行判断 |
| `post_circle_cooldown_ms` | 15000 | 0–86400000 | 单案限制下消圈后的冷却 |
| `stars_shooting` | 3 | 1–5 | 枪击起始星级 |
| `stars_melee` | 1 | 1–5 | 徒手近战起始星级 |
| `wanted_map_blip_enabled` | 1 | 0 / 1 | 嫌犯搜索圈与星级显示 |
| `wanted_map_blip_radius` | 22.5 | 0–1000（小数） | 全星级淡蓝核心圈半径，0 回退到 22.5 米，显示上限 30 米。另用作地点警戒半径（3–60 米有效） |
| `wanted_map_blip_live` | 0 | 0 / 1 | 保留旧键。两种取值均只在报案或警方目击时更新位置，每圈每秒最多移动 2 次 |
| `wanted_map_blip_flash_ms` | 350 | 1–86400000 | 保留旧键，固定淡蓝圈不闪烁 |
| `wanted_map_blip_lost_grace_ms` | 1500 | 0–86400000 | HUD 失视和快照暂时缺失的宽限时间 |
| `cop_spot_assist` | 1 | 0 / 1 | 启用近处警员目击辅助 |
| `cop_spot_radius` | 25.0 | 0–1000（小数） | 警员目击辅助半径 |
| `witness_radius` | 45.0 | 0–1000（小数） | 一般事件取证半径 |
| `gun_witness_radius` | 70.0 | 0–1000（小数） | 枪击取证半径 |
| `melee_confirm_ms` | 800 | 0–86400000 | 近战未检测到伤害时的确认期 |
| `tick_ms` | 100 | 1–86400000 | 犯罪扫描间隔 |

## PoliceAiFix

控制警员直接目击、近战响应与交火时的行为。

| INI 键 | 默认 | 范围 | 用途 |
| --- | --- | --- | --- |
| `fix_npc_melee_player` | 1 | 0 / 1 | 警员介入 NPC 对玩家近战 |
| `melee_ignore_when_player_wanted` | 1 | 0 / 1 | 玩家通缉时跳过此近战修正 |
| `melee_react_radius` | 30.0 | 0–500（小数） | 近战响应半径 |
| `melee_witness_on_foot_only` | 0 | 0 / 1 | 近战目击仅限步行警员 |
| `reissue_cooldown_ms` | 1200 | 250–60000 | 警员任务重发间隔。重复地点指令另设下限，移动目标 2 秒，原地 6.5 秒 |
| `enabled` | 1 | 0 / 1 | 警察 AI 开关 |
| `fix_blue_circle_shooters` | 1 | 0 / 1 | 识别涉案枪手 |
| `only_in_blue_circle` | 1 | 0 / 1 | 限制枪手响应的案件条件，占点有例外 |
| `fix_cop_direct_witness` | 1 | 0 / 1 | 警员亲见介入，含 35 米内徒步亮枪 |
| `cop_attack_npc_create_blue_circle` | 1 | 0 / 1 | 识别警员与 NPC 的特定交战 |
| `combat_mode` | 0 | 0 / 1 | 1 优先指定目标，0 按情形选择 |
| `override_combat_info` | 1 | 0 / 1 | 覆盖接敌战斗参数 |
| `cop_attack_melee_stars` | 1 | 1–5 | 警员识别近战的基础星级 |
| `cop_attack_gun_stars` | 3 | 1–5 | 警员识别亮枪或枪击的基础星级 |
| `max_engaged_cops` | 16 | 0–16 | 受管接敌警员数 |
| `hideout_cop_conflict` | 1 | 0 / 1 | 允许敌对据点成员被目击亮枪后还击，不单独立案 |
| `react_radius` | 85.0 | 0–1000（小数） | 威胁响应半径 |
| `disengage_radius` | 130.0 | 0–1000（小数） | 脱离接敌半径 |
| `melee_witness_radius` | 25.0 | 0–1000（小数） | 警员近战目击半径 |
| `cop_gun_witness_radius` | 55.0 | 0–1000（小数） | 警员枪击目击半径 |
| `threat_memory_ms` | 15000 | 0–86400000 | 威胁记忆时长 |

## PursuitDispatch

`response_mode` 设为 1–4 时，普通追捕由游戏控制。计时升星、驾驶逃逸指令重发、空闲巡逻车拦停和警车配额仅在模式 0 生效。模式 4 可在同案警车停滞 3 秒后尝试恢复行驶。另会在追捕缺乏进展时请求增援，须开启追捕与动态增援，并满足最低星级、请求上限和冷却条件。手动呼援、地点警戒和押送分别处理。

| INI 键 | 默认 | 范围 | 用途 |
| --- | --- | --- | --- |
| `response_mode` | 4 | 0–4 | 0 兼容调度，1 仅上报，2 加首次启用原案调度，3 加真实目击，4 加无进展时有限补援 |
| `manual_dispatch_enabled` | 0 | 0 / 1 | 兼容调度允许周期主动请求派警 |
| `star_1_to_2_sec` | 45 | 0–3600 | 一星升二星的有效追捕秒数 |
| `star_2_to_3_sec` | 100 | 0–3600 | 二星升三星的有效追捕秒数 |
| `star_3_to_4_sec` | 120 | 0–3600 | 三星升四星的有效追捕秒数 |
| `star_4_to_5_sec` | 150 | 0–3600 | 四星升五星的有效追捕秒数 |
| `max_dispatch_requests` | 0 | 0–1000 | 追捕侧请求上限，0 不加此限制 |
| `escape_reissue_ms` | 0 | 0–10000 | 低速卡滞重发阈值，0 关闭此项 |
| `escape_speed` | 0.0 | 0–200（小数） | 逃逸驾驶速度，0 使用内部默认 |
| `dispatch_initial` | 1 | 0 / 1 | 接手追捕时检查派警 |
| `dispatch_on_tier` | 1 | 0 / 1 | 升档时检查派警 |
| `freeroam_idle_cop_recruit` | 1 | 0 / 1 | 自由漫游调入空闲警员，含前方巡逻车拦停 |
| `freeroam_stale_order_reassign` | 1 | 0 / 1 | 模式 4 允许在同案警车停滞 3 秒后尝试恢复，须开启追捕和警察 AI |
| `patrol_quota_boost_enabled` | 1 | 0 / 1 | 按星级检查巡逻配额 |
| `patrol_quota_1star` | 4 | 0–32 | 一星巡逻配额 |
| `patrol_quota_2star` | 6 | 0–32 | 二星巡逻配额 |
| `patrol_quota_3star` | 8 | 0–32 | 三星巡逻配额 |
| `patrol_quota_4star` | 10 | 0–32 | 四星巡逻配额 |
| `patrol_quota_5star` | 12 | 0–32 | 五星巡逻配额 |
| `enabled` | 1 | 0 / 1 | 追捕功能开关 |
| `last_seen_search` | 1 | 0 / 1 | 仅影响兼容调度的失视补援与活动判断。所有模式都只记录报案或最后目击点 |
| `dynamic_backup` | 1 | 0 / 1 | 按现场警力控制增援及押送预留 |
| `require_fleeing` | 1 | 0 / 1 | 移动之外还要逃跑标志或达到速度 |
| `min_stars` | 1 | 1–5 | 追捕最低星级 |
| `escape_task_enabled` | 1 | 0 / 1 | 维护逃逸驾驶任务 |
| `tick_ms` | 250 | 1–86400000 | 追捕更新间隔 |
| `star3_after_ms` | 60000 | 1–86400000 | 兼容旧累计阈值，升三星 |
| `star4_after_ms` | 180000 | 1–86400000 | 兼容旧累计阈值，升四星 |
| `star5_after_ms` | 300000 | 1–86400000 | 兼容旧累计阈值，升五星 |
| `dispatch_interval_min_sec` | 5 | 1–3600 | 周期检查最小间隔 |
| `dispatch_interval_max_sec` | 30 | 1–3600 | 周期检查最大间隔 |
| `flee_speed_min` | 1.5 | 0–300（小数） | 满足逃逸判断的速度阈值 |

## ArrestNPC

控制抓捕与上铐后的车辆押送。详见[警员逮捕路人](fruitbasket.md#警员逮捕路人)。

| INI 键 | 默认 | 范围 | 用途 |
| --- | --- | --- | --- |
| `unblock_suspect_for_grapple` | 1 | 0 / 1 | 抓握时放开嫌犯的事件限制 |
| `native_arrest_hand_to_escort` | 1 | 0 / 1 | 原生逮捕后衔接押送 |
| `native_arrest_pair_wait_ms` | 2200 | 250–20000 | 等待原生配对时限 |
| `native_arrest_anim_cap_ms` | 6000 | 500–30000 | 原生抓捕或已配对时，补铐前的最短连续接触时间 |
| `native_arrest_start_dist` | 1.55 | 1–3（小数） | 原生逮捕起始距离 |
| `depart_drive_speed` | 14.0 | 1–60（小数） | 押送车离场速度 |
| `backup_spawn_distance` | 65.0 | 10–300（小数） | 接应请求后查找车辆的半径 |
| `backup_drive_speed` | 15.0 | 1–60（小数） | 接应车辆驶向接车点的速度 |
| `enabled` | 1 | 0 / 1 | NPC 拘捕开关 |
| `max_concurrent_arrests` | 2 | 1–4 | 并发会话上限 |
| `ignore_when_player_wanted` | 1 | 0 / 1 | 玩家被通缉时停止拘捕并结束现有会话 |
| `patch_arrest_is_local_player` | 1 | 0 / 1 | 启用原生拘捕适配 |
| `native_nonlethal_force` | 1 | 0 / 1 | 启用非致命处置许可 |
| `call_backup_vehicle` | 1 | 0 / 1 | 允许请求押送车辆 |
| `cop_detect_radius` | 3.5 | 0–1000（小数） | 近处警员配对半径参数 |
| `search_cruiser_radius` | 55.0 | 0–1000（小数） | 常规找车半径 |
| `native_nonlethal_radius` | 80.0 | 0–1000（小数） | 非致命处置范围 |
| `standoff_confirm_ms` | 2500 | 0–86400000 | 对峙确认时长 |
| `arrest_timeout_ms` | 14000 | 500–3600000 | 抓捕阶段超时，另有押送时限 |

## Callouts

[随机警情](fruitbasket.md#随机警情)默认开放四类。自由漫游时需要 `[NpcCrimeReport]` 和 `[PoliceAiFix]` 两节的 `enabled=1`。生成器独立于玩家是否上岗、是否接案。手柄和手机上的分类开关在本次运行中生效。关闭某类会停止该类随机现场。全部关闭后，自然犯罪的目击、报案和原有追捕仍按各自配置运行。

| INI 键 | 默认 | 范围 | 用途 |
| --- | --- | --- | --- |
| `families` | 15 | 0–15 | 车辆 1、行人 2、事故 4、交火 8。所需类别相加，例如 3 只开车辆和行人，0 关闭全部 |
| `min_quiet_sec` | 75 | 15–3600 | 普通随机现场启动后，下一次尝试的最短间隔（秒） |
| `max_quiet_sec` | 150 | 15–3600 | 普通随机现场启动后，下一次尝试的最长间隔（秒） |

两项时间颠倒时一起恢复为 75 和 150 秒。使用默认设置时，首次普通尝试约在 75–150 秒后。缺少合适的地点、人车或可用名额时会等待或重试。加入已有车辆追捕另行判断。

这些秒数只控制随机现场的安排。执勤派单取决于已发现的线索、现有案件、警种和接警状态，接警倒计时为 20 秒。「请求派单」不会创建犯罪。`families=0` 时，空闲巡警还可能收到普通巡逻任务。

## 跨项规则

- **升级与增援**　PEO 在加载部分早期默认配置时会将警方增援上限从 3 或 10 调到 255，原文件保持不变。若希望固定为 10 轮，请在 `[callVCPD]` 设置 `max_reinforce_waves=10`，并确保配置中含有 `[Callouts]` 节，不需要随机警情时可设 `families=0`。也可以临时在 VCPD 中调整。帮派同名设置独立。
- 警方的 `255` 仅放开单案增援轮数。`[PursuitDispatch] max_dispatch_requests=0` 表示追捕不另设请求次数限制。动态增援、同案车辆核实、派警间隔、按需押送仍生效。
- 车队人数、增援上限和占点范围以正式受理订单时的配置为准。绑架固定三人一波。占点半径允许整数 5–30 米，手机按 5 米步长循环。占点订单的全部守军合计降至每波人数的一半或以下时，按订单剩余波数派整波补员。设置 0 轮仅派首波。
- **网页访问**　网页控制台默认关闭。启用时须设置有效的监听地址和 16–64 位令牌。令牌仅接受英文字母、数字、下划线与连字符。请只在设备上设置，勿公开分享。网页使用 HTTP，请限于可信的隔离网络。
- 电台的旧值 `-1` 映射到关闭。手动改变 INI 里的电台模式或自动联动开关后，旧偏好让位给新配置。
- 追捕任一有效的逐档秒数优先于旧累计阈值。只提供旧阈值且与旧默认值不同才保留累计模式。逐档秒数为 0 时停用该档自动计时升星。
- 解析完成会核对旧追捕阈值的递增关系、派警最小与最大间隔、对峙确认与抓捕超时、响应与脱离半径。关系不合法时相应字段组回到默认值。
