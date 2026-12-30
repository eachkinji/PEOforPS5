/*
 * PS5 GTA VI (PPSA38500 v01.002.001) 偏移与内存布局定义
 * 所有非零 RVA 均已从本地 reference/eboot.bin 反汇编实测验证。
 */
#pragma once
#include <stdint.h>

/* ==================== 固定基址与驻留隔离槽位 ==================== */
#ifndef PS5_EBOOT_BASE
#define PS5_EBOOT_BASE              0x00400000ULL
#endif
#define PS5_VA(rva)                 (PS5_EBOOT_BASE + (uint64_t)(rva))

/* 与 LeonidaLoader v0.6 (0x9200000000 / 0x9200400000 / 0x4000) 彻底隔离 */
#define PEO_CTRL_PAGE_VA            0x9300000000ULL
#define PEO_CTRL_PAGE_SIZE          0x00010000U   /* 64 KB 共享控制页 */
#define PEO_RESIDENT_BASE_VA        0x9300400000ULL
#define PEO_RESIDENT_MAX_SIZE       0x00200000U   /* 2 MB 上限 */
#define PEO_TRAMPOLINE_HINT_VA      0x00020000ULL /* 低地址跳板页，rel32 可达 */
#define PEO_TRAMPOLINE_PAGE_SIZE    0x00004000U

/* ==================== Script Hook 挂载点（需有效脚本回调） ==================== */
/* 挂载在 ENTITY::DOES_ENTITY_EXIST (0x06B5D230) 内部 call 0x1050 处，避开 Leonida 的 0x06C7C1FB */
#define PS5_RVA_SCRIPT_HOOK_SITE    0x06B5D259U
#define PS5_VA_SCRIPT_HOOK_SITE     PS5_VA(PS5_RVA_SCRIPT_HOOK_SITE)
/* 原始 5 字节：E8 F2 3D 4A F9 (call 0x1050) */
#define PS5_SCRIPT_HOOK_ORIG_B0     0xE8U
#define PS5_SCRIPT_HOOK_ORIG_B1     0xF2U
#define PS5_SCRIPT_HOOK_ORIG_B2     0x3DU
#define PS5_SCRIPT_HOOK_ORIG_B3     0x4AU
#define PS5_SCRIPT_HOOK_ORIG_B4     0xF9U

#define PS5_RVA_NATIVE_LOCK         0x0E6B6F10U
#define PS5_RVA_NATIVE_LOCK_FN      0x00001050U
#define PS5_RVA_NATIVE_UNLOCK_FN    0x00001000U

/* ==================== 已验证核心全局指针与对象池 RVA ==================== */
#define PS5_RVA_MISSION_FLAG        0x0CC5CEC0U /* uint8_t */
#define PS5_RVA_GAME_TIME_MS        0x0D836A88U /* uint32_t */
#define PS5_RVA_LOCAL_PLAYER_PED    0x0DCDBCB0U /* CEntity* */

#define PS5_RVA_ECS_COMP_STRIDE     0x0DCECE4CU /* uint32_t */
#define PS5_RVA_ECS_INDEX_TABLE     0x0DCECE58U /* uint16_t* */
#define PS5_RVA_ECS_POOL_TABLE      0x0DCECE68U /* struct { void* base; uint64_t stride; }* */
#define PS5_RVA_ECS_MANAGER         0x0D79FF48U /* void* */

#define PS5_RVA_PED_POOL            0x0DCECE80U /* PoolMeta* */
#define PS5_RVA_LAW_INCIDENT_POOL   0x0CD74880U /* PoolMeta* */
#define PS5_RVA_TASK_POOL           0x0D827100U /* PoolMeta* */
#define PS5_RVA_VEH_SPATIAL_MGR     0x0D7B2188U /* void* */
#define PS5_RVA_BLIP_POOL           0x0E769488U /* PoolMeta* */
#define PS5_RVA_ENTITY_POOL_TBL     0x0E799500U /* PoolMeta*[] 按句柄 pool_type 索引的全局实体池表 (VA 0x0EB99500) */
#define PS5_RVA_SCR_THREAD_ARR      0x0D83C898U /* scrThread** 全局脚本线程数组 */
#define PS5_RVA_SCR_THREAD_CNT      0x0D83C8A0U /* int32_t 全局脚本线程数量 */
#define PS5_RVA_FN_GET_CUR_THREAD   0x028D14D0U /* void* (*)(void) 获取当前 scrThread */
#define PS5_RVA_FN_SCR_REMOVE_RES   0x02551640U /* uint8_t (*)(void* thr, int type, int32_t handle, int, int) */
#define PS5_RVA_SCANNER_MODE        0x0C58431CU /* int32_t 2D警察无线电模式 (0=默认仅玩家, 2=全局2D播报) */
#define PS5_RVA_SCANNER_ENABLED     0x0C584321U /* uint8_t 警察无线电总使能位 */
#define PS5_RVA_CRIME_DESC_MGR      0x0DCEC718U /* void* */
#define PS5_RVA_HUD_TEXT_MGR        0x0C31FCE0U /* void* HUD Objective 文本管理对象 (VA 0x0C71FCE0) */
#define PS5_RVA_HUD_OBJ_TEXT_SET    0x0327A5C0U /* 原生底部 Objective 文本设置 (VA 0x0367A5C0) */
#define PS5_RVA_HUD_OBJ_CLEAR       0x06D62180U /* 原生底部 Objective 文本清除 (VA 0x07162180) */
#define PS5_RVA_HUD_OBJ_NATIVE      0x06D62260U /* 原生底部 Objective 文本显示 (VA 0x07162260) */
#define PS5_RVA_HUD_UI_READY_FLAG   0x0AFA9500U /* uint8_t 前端 HUD 已就绪进入画面标志 (VA 0x0B3A9500) */
#define PS5_RVA_HUD_FRONTEND_MGR    0x0AFB1B18U /* void* 前端 HUD 管理器 (VA 0x0B3B1B18) */
#define PS5_RVA_HUD_SHOW_HELP_TEXT  0x05312040U /* 原生左上角 Help Text 提示框 (VA 0x05712040) */
#define PS5_RVA_VEH_POOL            0x0D827180U /* CVehicle 池指针 (VA 0x0DC27180) */
#define PS5_RVA_FN_PED_QUEUE        0x06C78C90U /* 行人创建队列 (VA 0x07078C90) */
#define PS5_RVA_FN_VEH_QUEUE        0x06DDD370U /* 车辆创建队列 (VA 0x071DD370) */
#define PS5_RVA_WEP_COLLECTION_TBL  0x0C31EE78U /* 运行时武器集合表指针 (VA 0x0C71EE78) */
#define PS5_RVA_WEP_COLLECTION_CNT  0x0C31EE80U /* 运行时武器集合表条目数 (VA 0x0C71EE80) */
#define PS5_VA_WEP_ENTRY_VTABLE     0x0A72FA80ULL /* 武器集合项虚表校验值 */
#define PS5_RVA_INV_INVALID_GUID    0x0D796260U /* uint32_t 背包无效物品句柄 (VA 0x0DB96260) */
#define PS5_RVA_FN_FIND_WEP_INFO    0x01AD7BE0U /* void* (*)(uint32_t weapon_hash) 查 CWeaponInfo */

/* ==================== 已验证 RAGE 9 手柄输入哈希 (PAD::IS_CONTROL_*) ==================== */
#define PS5_INPUT_FRONTEND_UP       0x6319DB71U /* 十字键上 */
#define PS5_INPUT_FRONTEND_DOWN     0x05CA7C52U /* 十字键下 */
#define PS5_INPUT_FRONTEND_LEFT     0xA65EBAB4U /* 十字键左 */
#define PS5_INPUT_FRONTEND_RIGHT    0xDEB34313U /* 十字键右 */
#define PS5_INPUT_FRONTEND_ACCEPT   0xC7B5340AU /* X 确认键 */
#define PS5_INPUT_FRONTEND_CANCEL   0x156F7119U /* O 返回键 */
#define PS5_INPUT_FRONTEND_X        0x6DB8C62FU /* 方块快捷直达键 */

/* ==================== 已验证 PS5 3D 手机 Scaleform GFx 引擎接口 ==================== */
/* 挂钩原厂 GFx OnAcquire 函数入口（不改写 0x0A6CAFF0 虚表槽，与 LeonidaLoader 共存需实机验证） */
#define PS5_RVA_GFX_ON_ACQUIRE      0x01753B30U /* VA 0x01B53B30, 原6字节 55 48 89 E5 41 57 */
#define PS5_VA_GFX_ON_ACQUIRE       PS5_VA(PS5_RVA_GFX_ON_ACQUIRE)
#define PS5_RVA_GFX_ON_ACQ_VTBL     0x0A2CAFF0U /* VA 0x0A6CAFF0: GFx OnAcquire 虚表槽 */
#define PS5_VA_GFX_ON_ACQ_VTBL      PS5_VA(PS5_RVA_GFX_ON_ACQ_VTBL)
#define PS5_GFX_ACQ_ORIG_B0         0x55U
#define PS5_GFX_ACQ_ORIG_B1         0x48U
#define PS5_GFX_ACQ_ORIG_B2         0x89U
#define PS5_GFX_ACQ_ORIG_B3         0xE5U
#define PS5_GFX_ACQ_ORIG_B4         0x41U
#define PS5_GFX_ACQ_ORIG_B5         0x57U

#define PS5_RVA_GFX_GET_VAR         0x08DDF110U /* VA 0x091DF110: GetVariable(iface, out, name, 0, 0, 0) */
#define PS5_RVA_GFX_GET_MEMBER      0x01D49810U /* VA 0x02149810: GetMember(iface, obj, name, out, 0, 0) */
#define PS5_RVA_GFX_SET_MEMBER      0x01D4C170U /* VA 0x0214C170: SetMember(iface, obj, name, val, 0, 0) */
#define PS5_RVA_GFX_CREATE_OBJ      0x01D4F9B0U /* VA 0x0214F9B0: CreateObject(iface, out, cls, 0, 0, 0) */
#define PS5_RVA_GFX_OBJ_RELEASE     0x01D513D0U /* VA 0x021513D0: ObjectRelease(GfxVal*, data) 安全摘链 */
#define PS5_RVA_GFX_INVOKE          0x01D516D0U /* VA 0x021516D0: Invoke(iface, obj, ret, method, args, n) */

#define PS5_RVA_UI_APP_MGR          0x0E76F518U /* VA 0x0EB6F518: UIApp 管理器（cellphone=0xC44A10D7） */
#define PS5_UIAPP_HASH_CELLPHONE    0xC44A10D7U
#define PS5_UIAPP_HASH_CELL_CAMERA  0x85F484DEU /* AI爽窥 (cellphone_camera)，实机前台 st==2 */

/* 原生物理手柄输入数组 ioPad g_pads[4]（读取无需挂钩）。 */
#define PS5_RVA_IO_PADS             0x0E063630U /* 4 槽，步长 0x5C0，+0x28=connected，+0x30=m_Buttons */
#define PS5_IO_PAD_STRIDE           0x05C0U
#define PS5_IO_PAD_COUNT            4U
#define PS5_IO_PAD_OFF_CONNECTED    0x0028U
#define PS5_IO_PAD_OFF_BUTTONS      0x0030U
#define PS5_IO_PAD_BTN_L2           0x0001U
#define PS5_IO_PAD_BTN_R2           0x0002U
#define PS5_IO_PAD_BTN_L1           0x0004U
#define PS5_IO_PAD_BTN_R1           0x0008U
#define PS5_IO_PAD_BTN_TRIANGLE     0x0010U
#define PS5_IO_PAD_BTN_CIRCLE       0x0020U
#define PS5_IO_PAD_BTN_CROSS        0x0040U
#define PS5_IO_PAD_BTN_SQUARE       0x0080U
#define PS5_RVA_PAD_READ_STATE_GOT  0x0A3EA780U /* VA 0x0A7EA780: scePadReadState GOT 8字节指针槽 */
#define PS5_VA_PAD_READ_STATE_GOT   PS5_VA(PS5_RVA_PAD_READ_STATE_GOT)
#define PS5_GFX_VT_CONTAINER_A      0x0A7E1258ULL
#define PS5_GFX_VT_CONTAINER_B      0x0A7E1AD8ULL
#define PS5_LEO_CTRL_MAGIC_VA       0x9200000000ULL
#define PS5_LEO_CTRL_MAGIC_VAL      0x324C4E454D534242ULL /* "BBSMENL2" */

/* ==================== 已验证内部引擎函数 RVA (System V AMD64 ABI) ==================== */
#define PS5_RVA_FN_RESOLVE          0x006CCC70U /* void* (*)(const EntityRef*) */
#define PS5_RVA_FN_BUILD_REF        0x008962F0U /* void  (*)(void* entity, EntityRef* out, int type) */
#define PS5_RVA_FN_IS_LOCAL_PLAYER  0x0008DBA0U /* uint8_t (*)(uint32_t slot) [ECS 0x33] */
#define PS5_RVA_FN_GET_LAW_COMP     0x000226D0U /* void* (*)(uint32_t slot)   [ECS 0x12] */
#define PS5_RVA_FN_GET_CUFF_COMP    0x0008DB50U /* void* (*)(uint32_t slot)   [ECS 0x20] */
#define PS5_RVA_FN_GET_INV_COMP     0x01ADFF60U /* void* (*)(uint32_t slot)   [ECS 0x26] */
#define PS5_RVA_FN_GET_RAGDOLL_COMP 0x00175EF0U /* void* (*)(uint32_t slot)   [ECS 0x38] */
#define PS5_RVA_FN_GET_PED_VEH_EXT  0x00011560U /* void* (*)(uint32_t slot)   [ECS 0x47] */
#define PS5_RVA_FN_ADD_WEAPON       0x03914BF0U /* 同步入库: (out_id*, cinv+0x190, req*, cb*) */
#define PS5_RVA_FN_GET_C4A          0x01637050U /* void* (*)(uint32_t slot)   [ECS 0x4A] */
#define PS5_RVA_FN_HAS_C4A          0x005E0CC0U /* uint8_t (*)(uint32_t slot) [ECS 0x4A] */
#define PS5_RVA_FN_ATTACH_C4A       0x02762DA0U /* void* (*)(void* ecsMgr, void* ped) */
#define PS5_RVA_FN_GET_C40          0x000788D0U /* void* (*)(uint32_t slot)   [ECS 0x40] */
#define PS5_RVA_FN_HAS_C40          0x01656E30U /* uint8_t (*)(uint32_t slot) [ECS 0x40] */
#define PS5_RVA_FN_ATTACH_COMP      0x01FDCDE0U /* 通用组件附着 (comp=0x20040 -> C40) */
#define PS5_RVA_FN_RAISE_WANTED     0x053ACD60U /* void  (*)(void* ped, int stars, int, int, int) */
#define PS5_RVA_FN_CLEAR_WANTED     0x053ADC80U /* void  (*)(void* c4a, int flag) */
#define PS5_RVA_FN_REPORT_CRIME     0x05381F20U /* void  (*)(void* ccrime, int flag) */
#define PS5_RVA_FN_REPORT_SETUP     0x02AE5DF0U
#define PS5_RVA_FN_CRIME_DESC_HASH  0x02AE4ED0U
#define PS5_RVA_FN_CAPTURE_PED_DESC 0x0155EB30U
#define PS5_RVA_FN_THRESHOLD        0x03DC8E10U /* int   (*)(int stars) */
#define PS5_RVA_FN_GIVE_PED_TASK    0x030584D0U
#define PS5_RVA_FN_VEH_SPATIAL_QRY  0x003831B0U /* int   (*)(void* mgr, void** out, int max, int flags) */

/* ==================== 已验证 Gallery 自定义 2D 纹理与 TxdStore (对齐 owntex.asm) ==================== */
#define PS5_RVA_GALLERY_MGR         0x0C0710B0U /* VA 0x0C4710B0: Gallery 管理器指针 */
#define PS5_RVA_GALLERY_COMPANION   0x0C31ECC0U /* VA 0x0C71ECC0: Gallery 生命周期哨兵指针 */
#define PS5_RVA_TXD_BUCKETS         0x0E792440U /* VA 0x0EB92440: uint32_t TxdStore 桶数 */
#define PS5_RVA_TXD_HEADS           0x0E792438U /* VA 0x0EB92438: int32_t* TxdStore 桶头数组 */
#define PS5_RVA_TXD_NODES           0x0E792428U /* VA 0x0EB92428: TxdNode* TxdStore 节点数组 */
#define PS5_RVA_TXD_CAPACITY        0x0E792430U /* VA 0x0EB92430: uint32_t TxdStore 容量 */
#define PS5_RVA_FN_GALLERY_HASH2    0x008D8240U /* VA 0x00CD8240: uint64_t (*)(int ns, const char *name) */
#define PS5_RVA_FN_STR_INIT         0x003B60D0U /* VA 0x007B60D0: void (*)(void *str, const char *s, size_t n) */
#define PS5_RVA_FN_STR_CLEAR        0x003B1C20U /* VA 0x007B1C20: void (*)(void *str) */
#define PS5_RVA_FN_STR_ASSIGN       0x003B6320U /* VA 0x007B6320: void (*)(void *str, const char *s) */
#define PS5_RVA_FN_GALLERY_SUBMIT   0x066F2560U /* VA 0x06AF2560: int32_t (*)(void *mgr, int32_t *out_idx, void *req) */

/* ==================== 已验证原版语音引擎接口 (PS5 01.002.001 反汇编实证) ==================== */
#define PS5_RVA_AUDIO_META_MGR      0x0DCF41C0U /* VA 0x0E0F41C0: void* 音频元数据管理器 */
#define PS5_RVA_GLOBAL_AUD_ENT      0x0C3FCD48U /* VA 0x0C7FCD48: 全局静态无 Ped 语音实体 */
#define PS5_RVA_FN_SPEECH_REQ_INIT  0x003B58D0U /* VA 0x007B58D0: void (*)(void *req_0x1E0) */
#define PS5_RVA_FN_AUDIO_META_LKP   0x00A224E0U /* VA 0x00E224E0: void* (*)(void *mgr, uint32_t hash, int type) */
#define PS5_RVA_FN_SPEECH_PARAMS    0x036CD8D0U /* VA 0x03ACD8D0: void (*)(void *req, void *params_obj) */
#define PS5_RVA_FN_AUD_PLAY_SPEECH  0x06B0F4A0U /* VA 0x06F0F4A0: int32_t (*)(void *aud_ent, void *req) */
#define PS5_RVA_FN_SPEECH_REQ_FREE  0x003A4CA0U /* VA 0x007A4CA0: void (*)(void *ptr) */
#define PS5_RVA_FN_PED_GET_AUD_COMP 0x01ABCAB0U /* VA 0x01EBCAB0: void* (*)(void *ped, int comp_idx=8) */
#define PS5_RVA_FN_AUD_GET_SPEECH   0x01147700U /* VA 0x01547700: void* (*)(void *aud_ent, int flag=1) */

/* ==================== 已验证原版动态通缉音乐引擎接口 (PS5 01.002.001 反汇编实证) ==================== */
#define PS5_RVA_MUSIC_MGR           0x0DCEC6C8U /* VA 0x0E0EC6C8: void* audInteractiveMusicManager* */
#define PS5_RVA_FN_AUDIO_RESOLVE_REF 0x01132540U /* VA 0x01532540: uint32_t (*)(uint32_t packed_ref) */
#define PS5_RVA_FN_MUSIC_TRIGGER_EVT 0x02D6BC90U /* VA 0x0316BC90: uint8_t (*)(void *evt_mgr, const uint32_t *ref, const void *ctx) */
#define PS5_RVA_FN_MUSIC_CTX_INIT   0x00161A70U /* VA 0x00561A70: void (*)(uint32_t *out_script_id) */
#define PS5_RVA_NAT_AUDIO_IS_MUSIC  0x06ACBE20U /* VA 0x06ECBE20: AUDIO::AUDIO_IS_MUSIC_PLAYING (0xB01105C17BA003C5) */
#define PS5_RVA_NAT_AUDIO_TRIG_MUSIC 0x06ACEFF0U /* VA 0x06ECEFF0: AUDIO::_TRIGGER_MUSIC_EVENT_WITH_HASH (0x4B2BD70BFA29E6A0) */
#define PS5_RVA_NAT_AUDIO_CANCEL_MUSIC 0x06ACE850U /* VA 0x06ECE850: AUDIO::_0x07A9CA3BC0D587C8 取消已准备音乐事件 */

#define OFF_MUSIC_MGR_EVENTS        0x0130U /* audInteractiveMusicManager::m_EventQueue */
#define OFF_MUSIC_MGR_WANTED_SCORE  0x01B0U /* m_WantedMusic(+0x160).m_ScoreData(+0x50) 区域动态通缉配乐表 */
#define OFF_MUSIC_MGR_WANTED_STATE  0x0208U /* m_WantedMusic(+0x160).m_State(+0xA8) 原生玩家通缉音乐状态 */
#define OFF_WANTED_SCORE_START      0x0020U /* 首次进入通缉配乐前的初始化事件引用 */
#define OFF_WANTED_SCORE_STOP       0x0024U /* state 2: 停止/摆脱通缉配乐 */
#define OFF_WANTED_SCORE_SEARCH     0x0028U /* state 5: 警情调查/低烈度搜寻 */
#define OFF_WANTED_SCORE_STAR1      0x002CU /* state 6: 1 星通缉追捕 */
#define OFF_WANTED_SCORE_STAR2      0x0030U /* state 7: 2 星通缉追捕 */
#define OFF_WANTED_SCORE_STAR3      0x0034U /* state 8: 3 星通缉追捕 */
#define OFF_WANTED_SCORE_STAR4      0x0038U /* state 9: 4 星通缉追捕 */
#define OFF_WANTED_SCORE_STAR5      0x003CU /* state 10: 5 星通缉追捕 */

/* ==================== 已验证代码补丁点（CTaskArrestPed 3 处） ==================== */
/* 原指令均为 call 0x0008DBA0 (IsLocalPlayer)，重定向为 call 0x005E0CC0 (HasC4A) */
#define PS5_RVA_ARREST_PATCH_1      0x079CC8A6U
#define PS5_RVA_ARREST_PATCH_2      0x079CDA94U
#define PS5_RVA_ARREST_PATCH_3      0x079CE359U

/* ==================== 已验证非致命威胁升级双钩子点 ==================== */
/* CIncident::RaiseThreatState(void* inc, int new_state) 入口，原 6 字节: 39 B7 58 B2 00 00 */
#define PS5_RVA_RAISE_THREAT_HOOK   0x0295BF30U /* VA 0x02D5BF30 */
#define PS5_VA_RAISE_THREAT_HOOK    PS5_VA(PS5_RVA_RAISE_THREAT_HOOK)
#define PS5_THREAT_INC_ORIG_B0      0x39U
#define PS5_THREAT_INC_ORIG_B1      0xB7U
#define PS5_THREAT_INC_ORIG_B2      0x58U
#define PS5_THREAT_INC_ORIG_B3      0xB2U
#define PS5_THREAT_INC_ORIG_B4      0x00U
#define PS5_THREAT_INC_ORIG_B5      0x00U

/* C4A::RaiseThreatState(void* c4a, int new_state, void* a3, int flag) 入口，原 6 字节: 55 48 89 E5 41 57 */
#define PS5_RVA_C4A_THREAT_HOOK     0x027659F0U /* VA 0x02B659F0 */
#define PS5_VA_C4A_THREAT_HOOK      PS5_VA(PS5_RVA_C4A_THREAT_HOOK)
#define PS5_THREAT_C4A_ORIG_B0      0x55U
#define PS5_THREAT_C4A_ORIG_B1      0x48U
#define PS5_THREAT_C4A_ORIG_B2      0x89U
#define PS5_THREAT_C4A_ORIG_B3      0xE5U
#define PS5_THREAT_C4A_ORIG_B4      0x41U
#define PS5_THREAT_C4A_ORIG_B5      0x57U

/* ==================== 待补进阶可选 Hook 点（0 表示跳过，不盲打补丁） ==================== */
#define PS5_RVA_OPT_LAWORDER_TICK   0x00000000U /* 【待补：LawOrderComponent::Tick】 */
#define PS5_RVA_OPT_ENQUEUE_THREAT  0x00000000U /* 【待补：EnqueuePedThreat】 */
#define PS5_RVA_OPT_RAISE_THREAT    PS5_RVA_RAISE_THREAT_HOOK
#define PS5_RVA_OPT_WITNESS_FEED    0x00000000U /* 【待补：WITNESS-FEED IsLocalPlayer 重定向】 */
#define PS5_RVA_OPT_SCANNER_MODE    0x00000000U /* 【待补：2D 调度电台内部模式位】 */

/* ==================== 已验证结构体字段偏移 ==================== */
#define OFF_ENTITY_MODEL_INFO       0x0020U
#define OFF_ENTITY_TYPE_BYTE        0x0030U /* 3=Ped, 2=Vehicle */
#define OFF_ENTITY_SLOT             0x009CU /* uint32_t */
#define OFF_ENTITY_ATTACH_KEY       0x00C0U /* uint16_t */

#define OFF_MODELINFO_KEY           0x0060U /* uint64_t */
#define OFF_MODELINFO_VEH_CLASS     0x03DAU /* dword & 0x1F; 18=Emergency/Police */
#define OFF_LAWCOMP_FLAGS           0x003CU /* bit0 = isCop */

#define OFF_C4A_OWNER_PED           0x0008U /* uint64_t 宿主 Ped 指针（低 4 位掩码清零） */
#define OFF_C4A_FLAGS               0x0010U /* bit5(0x20)=CannotBeArrestedByLaw, bit3(0x08)=arrest */
#define OFF_C4A_INCIDENT_HANDLE     0x56C0U /* uint32_t (0x1FFFF=none) */
#define OFF_C4A_ARREST_COP          0x5D20U /* uint32_t */
#define OFF_C4A_LETHAL_SENT         0x5DA8U /* uint8_t 已下发 0x23b 致命开火事件标志 */
#define OFF_C4A_WANTED_SCORE        0x5EF8U /* int32_t (PS5 比 Xbox 小 0x30) */
#define OFF_C4A_WANTED_LEVEL        0x5EFCU /* int32_t (PS5 比 Xbox 小 0x30) */
#define OFF_C4A_THREAT_STATE        0x5F54U /* int32_t Ped 级威胁状态 (0..2=非致命, 3=致命开火) */
#define OFF_C4A_JURISDICTION        0xC750U /* uint32_t */
#define OFF_C4A_NPC_ATTACH_FLAG     0xC7B4U /* uint8_t bit1(0x02) */

#define OFF_INCIDENT_TARGET_HANDLE  0x2A78U /* uint32_t 主通缉目标实体句柄 */
#define OFF_INCIDENT_FLAGS_QWORD    0xB230U /* uint64_t bit 0x200000ULL=授权致命开火 */
#define OFF_INCIDENT_FLAGS          0xB234U /* uint8_t bit1(0x02)=cleared/inactive */
#define OFF_INCIDENT_THREAT_STATE   0xB258U /* int32_t 0..2=非致命(警告/电击/抓捕), 3=致命开火 */

#define OFF_POOL_DATA               0x0000U /* void* */
#define OFF_POOL_STRIDE             0x0008U /* uint32_t */
#define OFF_POOL_COUNT              0x000CU /* uint32_t */
#define OFF_POOL_FLAGS_ARR          0x0020U /* uint32_t* */
#define OFF_POOL_ACTIVE_MASK        0x0028U /* uint32_t */

/* ==================== 已验证精灵队列、Blip 跨线程与应急配置表 RVA ==================== */
#define PS5_RVA_SPRITE_QUEUE           0x0C342EE0U /* VA 0x0C742EE0: 脚本精灵双缓冲队列，步长 0x7D08，计数 +0x7D00 */
#define PS5_RVA_SPRITE_WRITE_IDX       0x0E6B6FE8U /* VA 0x0EAB6FE8: int32_t 当前写缓冲索引 */
#define PS5_RVA_GFX_RENDER_TARGET      0x0C342E20U /* VA 0x0C742E20: int32_t 渲染目标 */
#define PS5_RVA_GFX_ALIGN_XY           0x0C342E24U /* VA 0x0C742E24: 2 字节对齐模式 */
#define PS5_RVA_GFX_DRAW_ORDER         0x0A96CC40U /* VA 0x0AD6CC40: uint32_t 当前绘制层级 */

#define PS5_RVA_FN_BLIP_SET_STYLE      0x021F90B0U /* VA 0x025F90B0: void (*)(void *blip_obj, uint32_t style) */
#define PS5_RVA_FN_BLIP_NOTIFY         0x03742D20U /* VA 0x03B42D20: void (*)(int32_t blip_handle) */
#define PS5_RVA_BLIP_RADIUS_TARGET_VTBL 0x0A3C65A8U /* VA 0x0A7C65A8: 半径 Blip target 虚表 */

#define PS5_RVA_DISPATCH_CFG_MGR       0x0C687170U /* VA 0x0CA87170: 应急响应配置管理器指针 */

/* ==================== 拘捕擒抱组件、动画黑板与双人动画原生接口 RVA ==================== */
#define PS5_RVA_FN_GET_GRAPPLE_COMP    0x001421A0U /* ECS 0x2a 擒抱允许组件，+0x638 bit2 启用双人抓握 */
#define PS5_RVA_FN_GET_BB_COMP         0x000145D0U /* ECS 0x0c 动画黑板组件，+0x40 为黑板对象 */
#define PS5_RVA_FN_BB_SET_BOOL         0x005E59D0U /* void (*)(void *bb, uint64_t key, const uint8_t *val, uint16_t prio) */
#define PS5_RVA_FN_BB_CLEAR_KEY        0x01ECEC70U /* void (*)(void *bb, uint64_t key) */

#define OFF_GRAPPLE_COMP_FLAGS         0x0638U
#define OFF_BB_COMP_BLACKBOARD         0x0040U
#define PEO_ECS_COMP_GRAPPLE_ID        0x2002AU
#define PEO_BB_KEY_HANDCUFFED          0xB009AA47U
#define PEO_BB_KEY_HANDS_UP_1          0x7066E9F8U
#define PEO_BB_KEY_HANDS_UP_2          0x3EE9B973U

#define PS5_RVA_NAT_PLAY_SCRIPTED_ANIM    0x06D3E140U /* TASK::PLAY_ENTITY_SCRIPTED_ANIM */
#define PS5_RVA_NAT_IS_PLAYING_ANIM       0x06B63630U /* ENTITY::IS_ENTITY_PLAYING_ANIM */
#define PS5_RVA_NAT_STOP_ANIM_TASK        0x06D1D1C0U /* TASK::STOP_ANIM_TASK */
#define PS5_RVA_NAT_GET_ANIM_TIME         0x06B6B990U /* ENTITY::GET_ENTITY_ANIM_CURRENT_TIME */
#define PS5_RVA_NAT_REQUEST_ANIM_DICT     0x06CD12E0U /* STREAMING::REQUEST_ANIM_DICT */
#define PS5_RVA_NAT_HAS_ANIM_DICT_LOADED  0x06CD1940U /* STREAMING::HAS_ANIM_DICT_LOADED */
#define PS5_RVA_NAT_REMOVE_ANIM_DICT      0x06CD0D30U /* STREAMING::REMOVE_ANIM_DICT */
#define PS5_RVA_NAT_ATTACH_ENTITY         0x06B63BB0U /* ENTITY::ATTACH_ENTITY_TO_ENTITY */
#define PS5_RVA_NAT_DETACH_ENTITY         0x06B5B310U /* ENTITY::DETACH_ENTITY */
#define PS5_RVA_NAT_IS_ENTITY_ATTACHED    0x06B5F230U /* ENTITY::IS_ENTITY_ATTACHED */
#define PS5_RVA_NAT_SET_NO_COLLISION      0x06B6D830U /* ENTITY::SET_ENTITY_NO_COLLISION_ENTITY */
#define PS5_RVA_NAT_SET_PED_CAN_RAGDOLL   0x06C3ED40U /* PED::SET_PED_CAN_RAGDOLL */
#define PS5_RVA_NAT_TASK_KNOCKED_OUT      0x06D21CF0U /* TASK::TASK_KNOCKED_OUT */
#define PS5_RVA_NAT_TASK_KO_SET_TUNING    0x06D4E4B0U /* TASK::_TASK_KNOCKED_OUT_SET_TUNING */

/* ==================== 真实警员接管、高空切换镜头、零通缉与追逐增强原生接口 RVA ==================== */
#define PS5_RVA_NAT_CHANGE_PLAYER_PED     0x06C7C7A0U /* PLAYER::CHANGE_PLAYER_PED (6 槽) */
#define PS5_RVA_NAT_IS_PLAYER_DEAD        0x06C7C320U /* PLAYER::IS_PLAYER_DEAD (1 槽) */
#define PS5_RVA_NAT_CLEAR_PED_WALK_STYLE  0x06C5BC40U /* PED::_CLEAR_PED_WALK_STYLE (2 槽) */
#define PS5_RVA_NAT_GET_PED_PERSONALITY   0x06C40A80U /* PED::_GET_PED_PERSONALITY (2 槽) */
#define PS5_RVA_NAT_SET_PED_PERSONALITY   0x06C41BF0U /* PED::_SET_PED_PERSONALITY (3 槽) */
#define PS5_RVA_NAT_GET_PED_CONFIG_FLAG   0x06C3D8F0U /* PED::GET_PED_CONFIG_FLAG (3 槽) */
#define PS5_RVA_NAT_GET_PED_BRAWLING_STYLE 0x06C44710U /* PED::_GET_PED_BRAWLING_STYLE (2 槽) */
#define PS5_RVA_NAT_SET_PED_BRAWLING_STYLE 0x06C45E90U /* PED::_SET_PED_BRAWLING_STYLE (3 槽) */
#define PS5_RVA_NAT_GET_PED_INTERACT_PERS 0x06C5E990U /* PED::_GET_PED_INTERACTION_PERSONALITY (2 槽) */
#define PS5_RVA_NAT_SET_PED_INTERACT_PERS 0x06C5F410U /* PED::_SET_PED_INTERACTION_PERSONALITY (3 槽) */

#define PS5_RVA_NAT_GET_ENTITY_HEALTH     0x06B5D3F0U /* ENTITY::GET_ENTITY_HEALTH (2 槽) */
#define PS5_RVA_NAT_SET_ENTITY_HEALTH     0x06B5E690U /* ENTITY::SET_ENTITY_HEALTH (7 槽) */
#define PS5_RVA_NAT_SET_ENTITY_MAX_HEALTH 0x06B68170U /* ENTITY::SET_ENTITY_MAX_HEALTH (3 槽) */
#define PS5_RVA_NAT_GET_PED_MAX_HEALTH    0x06C3C8E0U /* PED::GET_PED_MAX_HEALTH (2 槽) */
#define PS5_RVA_NAT_SET_PED_MAX_HEALTH    0x06C462E0U /* PED::SET_PED_MAX_HEALTH (3 槽) */
#define PS5_RVA_NAT_SET_PLAYER_HP_RECHARGE 0x06C86C00U /* PLAYER::SET_PLAYER_HEALTH_RECHARGE_MULTIPLIER (2 槽) */
#define PS5_RVA_NAT_SET_PED_HP_RECHARGE   0x06C5D210U /* PED::_SET_HEALTH_RECHARGE_MULTIPLIER (3 槽) */
#define PS5_RVA_NAT_SET_AI_PLAYER_DEFENSE 0x06C86B00U /* PLAYER::_SET_AI_PLAYER_DEFENSE_MODIFIER_AGAINST_AI (2 槽) */
#define PS5_RVA_NAT_SET_PLAYER_DEF_TYPE   0x06C87C20U /* PLAYER::_SET_PLAYER_DEFENSE_TYPE_MODIFIER (3 槽) */
#define PS5_RVA_NAT_SET_PED_TO_PLY_WEP_DMG 0x06C5E2C0U /* PED::SET_PED_TO_PLAYER_WEAPON_DAMAGE_MODIFIER (3 槽) */

#define PS5_RVA_NAT_SET_POLICE_IGNORE_PLY 0x06BBA9D0U /* PLAYER::SET_POLICE_IGNORE_PLAYER (3 槽: ped, bool) */
#define PS5_RVA_NAT_SET_MAX_WANTED_LEVEL  0x06BBBEA0U /* PLAYER::SET_MAX_WANTED_LEVEL (1 槽) */
#define PS5_RVA_NAT_SUPPRESS_CRIME_FRAME  0x06BBE1F0U /* PLAYER::SUPPRESS_CRIME_THIS_FRAME (6 槽) */
#define PS5_RVA_NAT_SET_VEH_INFL_WANTED   0x06DBEB60U /* VEHICLE::SET_VEHICLE_INFLUENCES_WANTED_LEVEL (3 槽) */

#define PS5_RVA_NAT_CAM_SET_ACTIVE_INTERP 0x06B1C910U /* CAM::SET_CAM_ACTIVE_WITH_INTERP (5 槽) */
#define PS5_RVA_NAT_CAM_IS_INTERPOLATING  0x06B1AE00U /* CAM::IS_CAM_INTERPOLATING (1 槽) */
#define PS5_RVA_NAT_CAM_POINT_AT_COORD    0x06B199F0U /* CAM::POINT_CAM_AT_COORD (3 槽) */
#define PS5_RVA_NAT_CAM_POINT_AT_ENTITY   0x06B19E00U /* CAM::POINT_CAM_AT_ENTITY (6 槽) */
#define PS5_RVA_NAT_CAM_GET_GAMEPLAY_FOV  0x06B1A470U /* CAM::GET_GAMEPLAY_CAM_FOV (0 槽) */
#define PS5_RVA_NAT_CAM_STOP_CATCH_UP     0x06B1ED50U /* CAM::STOP_RENDERING_SCRIPT_CAMS_USING_CATCH_UP (4 槽) */
#define PS5_RVA_NAT_SET_FOCUS_POS_VEL     0x06CD1AF0U /* STREAMING::SET_FOCUS_POS_AND_VEL (4 槽) */
#define PS5_RVA_NAT_SET_FOCUS_ENTITY      0x06CD1160U /* STREAMING::SET_FOCUS_ENTITY (2 槽) */

#define PS5_RVA_NAT_SET_CHASE_BEHAVIOR    0x06D46050U /* TASK::SET_TASK_VEHICLE_CHASE_BEHAVIOR_FLAG (4 槽) */
#define PS5_RVA_NAT_SET_CHASE_IDEAL_DIST  0x06D4DAF0U /* TASK::SET_TASK_VEHICLE_CHASE_IDEAL_PURSUIT_DISTANCE (3 槽) */
#define PS5_RVA_NAT_SET_DRIVE_CRUISE_SPD  0x06D34F40U /* TASK::SET_DRIVE_TASK_CRUISE_SPEED (3 槽) */
#define PS5_RVA_NAT_SET_DRIVE_STYLE       0x06D364C0U /* TASK::SET_DRIVE_TASK_DRIVING_STYLE (3 槽) */
#define PS5_RVA_NAT_VEH_MOD_TOP_SPEED     0x06DA3360U /* VEHICLE::MODIFY_VEHICLE_TOP_SPEED (3 槽) */
#define PS5_RVA_NAT_VEH_CHEAT_POWER       0x06DB8C00U /* VEHICLE::SET_VEHICLE_CHEAT_POWER_INCREASE (3 槽) */
#define PS5_RVA_NAT_VEH_GET_ENGINE_HP     0x06DA5580U /* VEHICLE::GET_VEHICLE_ENGINE_HEALTH (2 槽) */
#define PS5_RVA_NAT_TASK_FLEE_COORD       0x06D1E9F0U /* TASK::TASK_FLEE_COORD (6 槽) */
#define PS5_RVA_NAT_TASK_FLEE_PED         0x06D1C8C0U /* TASK::TASK_FLEE_PED (6 槽) */

/* ==================== 原生角色切换与安全屋 Blip 实时读取 (PPSA38500 01.002.001) ==================== */
#define PS5_RVA_NAT_START_PLAYER_SWITCH      0x06CD3FC0U /* 哈希 0xA88707D5ED8AB5BA，1 槽结构体指针 */
#define PS5_RVA_NAT_STOP_PLAYER_SWITCH       0x06CD24FAU /* 哈希 0xF96536DD12A0B022，0 槽 */
#define PS5_RVA_NAT_GET_PLAYER_SWITCH_STATE  0x06CD7340U /* 哈希 0xCED1E23992A1AA21，0 槽返回 int32 */
#define PS5_RVA_NAT_GET_BLIP_COORDS          0x06D147A0U /* HUD::GET_BLIP_COORDS，1 槽 handle 返回 Vector3 */
#define PS5_RVA_BLIP_POOL                    0x0E769488U /* 全局 Blip 池指针 */
#define PEO_BLIP_STYLE_SAFEHOUSE             0xFA79D23FU /* blip_style_safehouse */
