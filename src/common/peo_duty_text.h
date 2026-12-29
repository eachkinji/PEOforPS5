/* Both the VCPD app and the in-world duty notices use the same labels. */
#pragma once
static const char *const duty_kind_text[][2] = {
    {"其他警情", "Incident"}, {"徒手袭击", "Assault"}, {"持械袭击", "Armed assault"},
    {"枪击", "Shooting"}, {"劫车", "Carjacking"}, {"肇事逃逸", "Hit and run"}, {"袭警", "Officer attacked"}
};
static const char *const duty_bearing_text[][2] = {
    {"北", "N"}, {"东北", "NE"}, {"东", "E"}, {"东南", "SE"},
    {"南", "S"}, {"西南", "SW"}, {"西", "W"}, {"西北", "NW"}
};
static const char *const duty_state_text[][2] = {
    {"案号确认中", "Pending case ID"}, {"目击中", "In sight"},
    {"最后目击", "Last seen"}, {"拘捕或押送中", "In custody"}, {"待核查", "Inquiry"}
};
static const char *const duty_support_text[][2] = {
    {"尚未确认支援", "No confirmed backup"}, {"已请求支援", "Backup requested"},
    {"支援警力正在接近", "Backup en route"}, {"支援警力已到场", "Backup on scene"},
    {"支援警力失联", "Backup contact lost"}, {"已请求首次派警", "Initial dispatch requested"}
};

/* IDs match the resident station table. */
static inline const char *peo_duty_station_name(int id, int english) {
    static const char *const names[][2] = {
        {"未定位", "Unavailable"}, {"基伦托警局", "Key Lento PD"},
        {"南风海岸警卫站", "Southwind CG"}, {"沃森湾警局", "Watson Bay PD"},
        {"马里亚纳县警署", "Mariana SO"}, {"哈姆雷特警局", "Hamlet PD"},
        {"罪城警局", "Vice City PD"}, {"罪城海滩警局", "Vice Beach PD"},
        {"维斯戴尔警局", "Vice Dale PD"}, {"卡普里警局", "Capri PD"},
        {"盖尔霍恩港警局", "Port Gellhorn PD"}, {"安布罗西亚警局", "Ambrosia PD"},
        {"伦纳德县警署", "Leonard SO"}, {"州公路巡警站", "Leonida HP"}
    };
    return names[(unsigned)id < sizeof(names)/sizeof(names[0]) ? id : 0][!!english];
}
