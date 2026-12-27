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
    {"最后目击", "Last seen"}, {"拘捕或押送中", "In custody"}
};
static const char *const duty_support_text[][2] = {
    {"尚未确认支援", "No confirmed backup"}, {"已请求支援", "Backup requested"},
    {"支援警力正在接近", "Backup en route"}, {"支援警力已到场", "Backup on scene"},
    {"支援警力失联", "Backup contact lost"}, {"已请求首次派警", "Initial dispatch requested"}
};
