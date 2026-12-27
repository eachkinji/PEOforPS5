/*
 * PS5 GTA VI (PPSA38500 01.002.001) 全量 120 种引擎犯罪事由目录
 * 由运行态内存 CrimeDescriptorManager (VA 0x0E0EC718, 120 条) 实测导出生成。
 */
#pragma once
#include <stdint.h>

#define PEO_CRIME_CATALOG_COUNT 120U
#define PEO_CRIME_CAT_COUNT     6U

typedef struct PeoCrimeEntry {
    uint32_t    hash;
    uint8_t     default_stars;
    uint8_t     cat_id;
    const char *cat_name;
    const char *cn_name;
} PeoCrimeEntry;

static const uint16_t g_peo_crime_cat_starts[PEO_CRIME_CAT_COUNT] = {
    0, 29, 54, 82, 92, 116
};

static const PeoCrimeEntry g_peo_crimes[PEO_CRIME_CATALOG_COUNT] = {
    { 0xE28ECE7EU, 4U, 0U, "暴力与命案", "谋杀平民" }, /* #000 orig=106 CRIME_MURDER */
    { 0x123B539FU, 2U, 0U, "暴力与命案", "谋杀未遂/枪击" }, /* #001 orig=009 CRIME_ATTEMPTED_MURDER */
    { 0x7797FCE7U, 3U, 0U, "暴力与命案", "杀害警员" }, /* #002 orig=063 CRIME_MURDER_LAW */
    { 0x201B821EU, 1U, 0U, "暴力与命案", "持枪袭警" }, /* #003 orig=014 CRIME_ATTEMPTED_MURDER_LAW */
    { 0x5098CC5AU, 1U, 0U, "暴力与命案", "徒手殴打" }, /* #004 orig=035 CRIME_UNARMED_ASSAULT */
    { 0x1D8A80B3U, 1U, 0U, "暴力与命案", "徒手袭警" }, /* #005 orig=012 CRIME_UNARMED_ASSAULT_LAW */
    { 0x0BADC882U, 2U, 0U, "暴力与命案", "暴力袭击" }, /* #006 orig=005 CRIME_ASSAULT */
    { 0xD7466D7CU, 1U, 0U, "暴力与命案", "武装袭警" }, /* #007 orig=102 CRIME_ASSAULT_LAW */
    { 0x29F4C455U, 1U, 0U, "暴力与命案", "蓄意伤人" }, /* #008 orig=018 CRIME_BATTERY */
    { 0x5C282EB0U, 1U, 0U, "暴力与命案", "殴打执法人员" }, /* #009 orig=046 CRIME_BATTERY_LAW */
    { 0x5F3D82F6U, 4U, 0U, "暴力与命案", "徒手致死" }, /* #010 orig=047 CRIME_MURDER_UNARMED */
    { 0xF5ABD6C9U, 4U, 0U, "暴力与命案", "谋杀玩家" }, /* #011 orig=113 CRIME_MURDER_PLAYER */
    { 0x98F908DBU, 1U, 0U, "暴力与命案", "绑架平民" }, /* #012 orig=076 CRIME_KIDNAPPING */
    { 0xFD72A7EAU, 3U, 0U, "暴力与命案", "绑架警员" }, /* #013 orig=117 CRIME_KIDNAPPING_LAW */
    { 0x4E5F23F2U, 2U, 0U, "暴力与命案", "侮辱尸体" }, /* #014 orig=032 CRIME_ASSAULT_CORPSE */
    { 0xF293CE3CU, 2U, 0U, "暴力与命案", "侮辱警员尸体" }, /* #015 orig=111 CRIME_ASSAULT_CORPSE_LAW */
    { 0x45DB39D8U, 4U, 0U, "暴力与命案", "驾车碾压致死" }, /* #016 orig=025 CRIME_TRAMPLE */
    { 0xF00F266BU, 3U, 0U, "暴力与命案", "碾压警员致死" }, /* #017 orig=109 CRIME_TRAMPLE_LAW */
    { 0x75970C15U, 4U, 0U, "暴力与命案", "碾压玩家" }, /* #018 orig=062 CRIME_TRAMPLE_PLAYER */
    { 0x48F59A66U, 2U, 0U, "暴力与命案", "杀害动物" }, /* #019 orig=026 CRIME_MURDER_ANIMAL */
    { 0x092D32F0U, 2U, 0U, "暴力与命案", "杀害警犬" }, /* #020 orig=004 CRIME_MURDER_ANIMAL_LAW */
    { 0x18DA55EEU, 1U, 0U, "暴力与命案", "伤害动物" }, /* #021 orig=011 CRIME_ASSAULT_ANIMAL */
    { 0x4DAB7B04U, 1U, 0U, "暴力与命案", "伤害警犬" }, /* #022 orig=031 CRIME_ASSAULT_ANIMAL_LAW */
    { 0x9569C546U, 1U, 0U, "暴力与命案", "宰杀牲畜" }, /* #023 orig=074 CRIME_MURDER_LIVESTOCK */
    { 0xCCE1CCBDU, 1U, 0U, "暴力与命案", "伤害牲畜" }, /* #024 orig=099 CRIME_ASSAULT_LIVESTOCK */
    { 0x505154C9U, 4U, 0U, "暴力与命案", "特殊命案1" }, /* #025 orig=034 RAW_505154C9 */
    { 0x4CCB3269U, 3U, 0U, "暴力与命案", "重度伤人1" }, /* #026 orig=030 RAW_4CCB3269 */
    { 0xB7968BD6U, 1U, 0U, "暴力与命案", "重度伤人2" }, /* #027 orig=090 RAW_B7968BD6 */
    { 0xFD8C38CBU, 3U, 0U, "暴力与命案", "特殊致死案1" }, /* #028 orig=118 RAW_FD8C38CB */
    { 0x6A1ADE3DU, 3U, 1U, "抢劫与盗窃", "银行抢劫" }, /* #029 orig=054 CRIME_BANK_ROBBERY */
    { 0xA753E60CU, 2U, 1U, "抢劫与盗窃", "金库劫案" }, /* #030 orig=083 CRIME_VAULT_ROBBERY */
    { 0x4CB4C3DBU, 3U, 1U, "抢劫与盗窃", "重度抢劫" }, /* #031 orig=029 CRIME_ROBBERY_MAJOR */
    { 0xDDE4BEBEU, 3U, 1U, "抢劫与盗窃", "恶性抢劫" }, /* #032 orig=103 CRIME_ROBBERY_SERIOUS */
    { 0xA3BEDE4CU, 1U, 1U, "抢劫与盗窃", "一般抢劫" }, /* #033 orig=081 CRIME_ROBBERY */
    { 0x6F6C4746U, 1U, 1U, "抢劫与盗窃", "轻度抢劫" }, /* #034 orig=057 CRIME_ROBBERY_MINOR */
    { 0x554BB8DDU, 2U, 1U, "抢劫与盗窃", "抢劫提款机" }, /* #035 orig=038 CRIME_ATM_ROBBERY */
    { 0xAE4DED47U, 1U, 1U, "抢劫与盗窃", "劫掠运钞车" }, /* #036 orig=085 CRIME_VAN_ROBBERY */
    { 0x647D2A5AU, 2U, 1U, "抢劫与盗窃", "劫掠列车" }, /* #037 orig=049 CRIME_TRAIN_ROBBERY */
    { 0xA54C77E0U, 1U, 1U, "抢劫与盗窃", "入室盗窃" }, /* #038 orig=082 CRIME_BURGLARY */
    { 0xC2667F70U, 1U, 1U, "抢劫与盗窃", "盗窃警务场所" }, /* #039 orig=095 CRIME_BURGLARY_LAW */
    { 0xF9557B47U, 1U, 1U, "抢劫与盗窃", "砸车盗窃" }, /* #040 orig=114 CRIME_BURGLARY_VEHICLE */
    { 0x653A1010U, 1U, 1U, "抢劫与盗窃", "撬盗警车财物" }, /* #041 orig=050 CRIME_BURGLARY_VEHICLE_LAW */
    { 0x940FC72EU, 1U, 1U, "抢劫与盗窃", "商店行窃" }, /* #042 orig=072 CRIME_SHOPLIFTING */
    { 0x72ADE410U, 2U, 1U, "抢劫与盗窃", "盗窃财物" }, /* #043 orig=060 CRIME_THEFT */
    { 0x55AD2BEBU, 2U, 1U, "抢劫与盗窃", "趁火打劫" }, /* #044 orig=039 CRIME_LOOTING */
    { 0x9A949C79U, 1U, 1U, "抢劫与盗窃", "持有赃物" }, /* #045 orig=077 CRIME_STOLEN_GOODS */
    { 0x041969B0U, 1U, 1U, "抢劫与盗窃", "持有警用赃物" }, /* #046 orig=000 CRIME_STOLEN_GOODS_LAW */
    { 0x971EA5AFU, 2U, 1U, "抢劫与盗窃", "盗墓掘坟" }, /* #047 orig=075 CRIME_GRAVE_ROBBERY */
    { 0x85BA08FDU, 1U, 1U, "抢劫与盗窃", "盗窃牲畜" }, /* #048 orig=070 CRIME_THEFT_LIVESTOCK */
    { 0x05317B40U, 3U, 1U, "抢劫与盗窃", "特殊抢劫案1" }, /* #049 orig=001 RAW_05317B40 */
    { 0x7202687AU, 1U, 1U, "抢劫与盗窃", "特殊抢劫案2" }, /* #050 orig=059 RAW_7202687A */
    { 0xCBF6855BU, 1U, 1U, "抢劫与盗窃", "特殊抢劫案3" }, /* #051 orig=097 RAW_CBF6855B */
    { 0x41C74F50U, 3U, 1U, "抢劫与盗窃", "特大劫案1" }, /* #052 orig=023 RAW_41C74F50 */
    { 0xE5E2FCECU, 3U, 1U, "抢劫与盗窃", "特大劫案2" }, /* #053 orig=107 RAW_E5E2FCEC */
    { 0x6B981F4CU, 1U, 2U, "载具与交通", "当街劫车" }, /* #054 orig=055 CRIME_JACK_VEHICLE */
    { 0x43A9ECA1U, 1U, 2U, "载具与交通", "盗窃汽车" }, /* #055 orig=024 CRIME_THEFT_VEHICLE */
    { 0x9F0E42E6U, 1U, 2U, "载具与交通", "劫夺警车" }, /* #056 orig=078 CRIME_JACK_VEHICLE_LAW */
    { 0x73520003U, 1U, 2U, "载具与交通", "盗窃警车" }, /* #057 orig=061 CRIME_THEFT_VEHICLE_LAW */
    { 0x54A85DDCU, 1U, 2U, "载具与交通", "炸毁载具" }, /* #058 orig=036 CRIME_VEHICLE_DESTRUCTION */
    { 0xF9E7ECE4U, 1U, 2U, "载具与交通", "打砸车辆" }, /* #059 orig=115 CRIME_VANDALISM_VEHICLE */
    { 0x265DE988U, 2U, 2U, "载具与交通", "打砸警车" }, /* #060 orig=017 CRIME_VANDALISM_VEHICLE_LAW */
    { 0x3938A291U, 1U, 2U, "载具与交通", "纵火烧车" }, /* #061 orig=020 CRIME_ARSON_VEHICLE */
    { 0x10EE4A27U, 1U, 2U, "载具与交通", "焚毁警车" }, /* #062 orig=008 CRIME_ARSON_VEHICLE_LAW */
    { 0xFF0A3CC4U, 1U, 2U, "载具与交通", "肇事逃逸" }, /* #063 orig=119 CRIME_HIT_AND_RUN */
    { 0x064814AFU, 1U, 2U, "载具与交通", "撞警逃逸" }, /* #064 orig=002 CRIME_HIT_AND_RUN_LAW */
    { 0x586B9B5FU, 1U, 2U, "载具与交通", "单车肇事逃逸" }, /* #065 orig=043 CRIME_HIT_AND_RUN_BICYCLE */
    { 0xAC89C840U, 1U, 2U, "载具与交通", "危险驾驶" }, /* #066 orig=084 CRIME_DANGEROUS_DRIVING */
    { 0x2422389DU, 1U, 2U, "载具与交通", "抢夺单车" }, /* #067 orig=016 CRIME_JACK_BICYCLE */
    { 0x23716F61U, 1U, 2U, "载具与交通", "盗窃单车" }, /* #068 orig=015 CRIME_THEFT_BICYCLE */
    { 0xD6725BC7U, 1U, 2U, "载具与交通", "劫持船只" }, /* #069 orig=101 CRIME_JACK_BOAT */
    { 0x8B968119U, 1U, 2U, "载具与交通", "盗窃船只" }, /* #070 orig=071 CRIME_THEFT_BOAT */
    { 0x8197CBB4U, 1U, 2U, "载具与交通", "劫持警艇" }, /* #071 orig=066 CRIME_JACK_BOAT_LAW */
    { 0xBC32212CU, 1U, 2U, "载具与交通", "盗窃警艇" }, /* #072 orig=092 CRIME_THEFT_BOAT_LAW */
    { 0x6DFB4083U, 1U, 2U, "载具与交通", "劫持飞机" }, /* #073 orig=056 CRIME_JACK_PLANE */
    { 0x54B15062U, 1U, 2U, "载具与交通", "盗窃飞机" }, /* #074 orig=037 CRIME_THEFT_PLANE */
    { 0x56F0BBE4U, 1U, 2U, "载具与交通", "劫持警用航空器" }, /* #075 orig=041 CRIME_JACK_PLANE_LAW */
    { 0x58FF5FD1U, 1U, 2U, "载具与交通", "盗窃警用航空器" }, /* #076 orig=044 CRIME_THEFT_PLANE_LAW */
    { 0x82F7E4A2U, 1U, 2U, "载具与交通", "抢夺坐骑" }, /* #077 orig=067 CRIME_JACK_HORSE */
    { 0xBE3A5838U, 1U, 2U, "载具与交通", "盗窃坐骑" }, /* #078 orig=094 CRIME_THEFT_HORSE */
    { 0x6146892DU, 1U, 2U, "载具与交通", "特殊盗车案1" }, /* #079 orig=048 RAW_6146892D */
    { 0xB21F26E1U, 1U, 2U, "载具与交通", "特殊盗车案2" }, /* #080 orig=088 RAW_B21F26E1 */
    { 0x0E7C5C6EU, 1U, 2U, "载具与交通", "破坏载具案1" }, /* #081 orig=007 RAW_0E7C5C6E */
    { 0x3EBA7A37U, 2U, 3U, "枪爆与纵火", "制造爆炸" }, /* #082 orig=022 CRIME_EXPLOSION */
    { 0xD149A561U, 2U, 3U, "枪爆与纵火", "特大爆炸" }, /* #083 orig=100 CRIME_MAJOR_EXPLOSION */
    { 0x0D5074FAU, 2U, 3U, "枪爆与纵火", "爆炸武器袭击" }, /* #084 orig=006 CRIME_WEAPON_EXPLOSION */
    { 0x68134DC7U, 1U, 3U, "枪爆与纵火", "蓄意纵火" }, /* #085 orig=052 CRIME_ARSON */
    { 0xA029482BU, 2U, 3U, "枪爆与纵火", "纵火袭击警方" }, /* #086 orig=079 CRIME_ARSON_LAW */
    { 0xF212D635U, 2U, 3U, "枪爆与纵火", "纵火伤人" }, /* #087 orig=110 CRIME_ARSON_PED */
    { 0xE1AA75E6U, 1U, 3U, "枪爆与纵火", "纵火焚警" }, /* #088 orig=105 CRIME_ARSON_PED_LAW */
    { 0x3A088B44U, 1U, 3U, "枪爆与纵火", "非法持枪" }, /* #089 orig=021 CRIME_WEAPON_POSSESSION */
    { 0x80FDC759U, 1U, 3U, "枪爆与纵火", "破坏公私财物" }, /* #090 orig=065 CRIME_VANDALISM */
    { 0x6F89DCE7U, 2U, 3U, "枪爆与纵火", "特殊爆破案1" }, /* #091 orig=058 RAW_6F89DCE7 */
    { 0xDF577BA5U, 2U, 4U, "治安与妨碍", "暴力拒捕" }, /* #092 orig=104 CRIME_RESIST_ARREST */
    { 0x4A2F4E5AU, 2U, 4U, "治安与妨碍", "拒不配合执法" }, /* #093 orig=028 CRIME_FAILURE_TO_COMPLY */
    { 0x12C1D589U, 1U, 4U, "治安与妨碍", "越狱潜逃" }, /* #094 orig=010 CRIME_JAIL_BREAK */
    { 0xAEDE8E35U, 2U, 4U, "治安与妨碍", "非法侵入" }, /* #095 orig=086 CRIME_TRESPASSING */
    { 0x55C70507U, 2U, 4U, "治安与妨碍", "闯入禁区" }, /* #096 orig=040 CRIME_INTRUSION */
    { 0x941C985AU, 1U, 4U, "治安与妨碍", "威胁他人" }, /* #097 orig=073 CRIME_THREATEN */
    { 0x7F908566U, 1U, 4U, "治安与妨碍", "威胁警员" }, /* #098 orig=064 CRIME_THREATEN_LAW */
    { 0x8319FBABU, 1U, 4U, "治安与妨碍", "恐吓勒索" }, /* #099 orig=068 CRIME_INTIMIDATION */
    { 0xC9D0F8F3U, 2U, 4U, "治安与妨碍", "帮派寻衅滋事" }, /* #100 orig=096 CRIME_GANG_DISTURBANCE */
    { 0x5011F613U, 2U, 4U, "治安与妨碍", "扰乱公共秩序" }, /* #101 orig=033 CRIME_DISTURBANCE */
    { 0x58488776U, 1U, 4U, "治安与妨碍", "骚扰路人" }, /* #102 orig=042 CRIME_HASSLE */
    { 0x07DD87F6U, 2U, 4U, "治安与妨碍", "挑衅滋扰警员" }, /* #103 orig=003 CRIME_HASSLE_LAW */
    { 0x6629D2F4U, 1U, 4U, "治安与妨碍", "非法滞留徘徊" }, /* #104 orig=051 CRIME_LOITERING */
    { 0xAF074F6DU, 2U, 4U, "治安与妨碍", "从犯窝藏" }, /* #105 orig=087 CRIME_ACCOMPLICE */
    { 0xF4757C90U, 1U, 4U, "治安与妨碍", "一般重罪" }, /* #106 orig=112 CRIME_FELONY */
    { 0xA2FF1145U, 2U, 4U, "治安与妨碍", "作弊欺诈" }, /* #107 orig=080 CRIME_CHEATING */
    { 0xBD6A0AA3U, 2U, 4U, "治安与妨碍", "防卫过当" }, /* #108 orig=093 CRIME_SELF_DEFENCE */
    { 0x5C172FE7U, 2U, 4U, "治安与妨碍", "禁区闯入案1" }, /* #109 orig=045 RAW_5C172FE7 */
    { 0xBA4373BDU, 2U, 4U, "治安与妨碍", "禁区闯入案2" }, /* #110 orig=091 RAW_BA4373BD */
    { 0xED68B0D1U, 2U, 4U, "治安与妨碍", "禁区闯入案3" }, /* #111 orig=108 RAW_ED68B0D1 */
    { 0x49ECBCAFU, 1U, 4U, "治安与妨碍", "威胁恐吓案1" }, /* #112 orig=027 RAW_49ECBCAF */
    { 0x68427CE7U, 1U, 4U, "治安与妨碍", "公共滋事案1" }, /* #113 orig=053 RAW_68427CE7 */
    { 0x84F4AFC3U, 1U, 4U, "治安与妨碍", "特殊妨碍案1" }, /* #114 orig=069 RAW_84F4AFC3 */
    { 0xFCFF7762U, 1U, 4U, "治安与妨碍", "交通违章案1" }, /* #115 orig=116 RAW_FCFF7762 */
    { 0x1E2936DFU, 1U, 5U, "其他警情", "引擎警情1" }, /* #116 orig=013 RAW_1E2936DF */
    { 0x2B3988C7U, 1U, 5U, "其他警情", "引擎警情2" }, /* #117 orig=019 RAW_2B3988C7 */
    { 0xB684DA33U, 1U, 5U, "其他警情", "引擎警情3" }, /* #118 orig=089 RAW_B684DA33 */
    { 0xCC996387U, 2U, 5U, "其他警情", "引擎警情4" }, /* #119 orig=098 RAW_CC996387 */
};

static inline uint32_t peo_crime_hash_by_idx(uint16_t idx) {
    if (idx >= PEO_CRIME_CATALOG_COUNT) idx = 0;
    return g_peo_crimes[idx].hash;
}

static inline const PeoCrimeEntry *peo_crime_entry(uint16_t idx) {
    if (idx >= PEO_CRIME_CATALOG_COUNT) idx = 0;
    return &g_peo_crimes[idx];
}

static inline uint16_t peo_crime_next_category(uint16_t idx) {
    if (idx >= PEO_CRIME_CATALOG_COUNT) return 0;
    uint8_t cid = g_peo_crimes[idx].cat_id;
    uint8_t next_cid = (uint8_t)((cid + 1U) % PEO_CRIME_CAT_COUNT);
    return g_peo_crime_cat_starts[next_cid];
}
