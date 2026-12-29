/* Agency and outfit are resident-owned preferences. Paging and browsing
 * here never sign the player in or change patrol/SWAT responsibilities. */
#pragma once

static const char *agency_code(void) {
    return peo_duty_agency_code(duty_view.agency);
}

static const char *uniform_name(void) {
    if (duty_view.uniform == 2) return local_text("便衣 · 保留原装", "Keep own clothes");
    if (duty_view.uniform == 1)
        return duty_view.agency ? local_text("水警制服", "Marine patrol") : local_text("摩巡制服", "Motor patrol");
    return local_text("标准巡逻制服", "Patrol uniform");
}

static const char *dress_status(void) {
    switch (duty_view.dress) {
        case 1: return local_text("正在换装", "Changing uniform");
        case 2: return local_text("已换装", "Uniform applied");
        case 3: return local_text("换装失败 · 保留原装", "Failed · Own clothes kept");
        case 4: return local_text("正在恢复原有服装", "Restoring clothes");
        case 5: return local_text("服装还原待重试", "Restore pending retry");
        default: return local_text("保留原装", "Own clothes");
    }
}

static int same_setup(void) {
    return duty_view.agency == get(PH_DUTY_AGENCY) && duty_view.uniform == get(PH_DUTY_UNIFORM);
}

static void draw_setup(void) {
    static const char *const agencies[][2] = {
        {"罪城警察局", "Vice City Police Department"},
        {"伦纳德县警署", "Leonard County Sheriff's Office"},
        {"凯利县警署", "Kelly County Sheriff's Office"}
    };
    int en = phone_english();
    char line[128];
    snprintf(line, sizeof line, "%s · %s", duty_view.active ? local_text("执勤中", "On duty") :
             local_text("上岗设置", "Shift setup"), role_name());
    phone_text(TXT_REVIEW, line);
    phone_text(TXT_CRIME, (unsigned)duty_view.agency < 3 ? agencies[duty_view.agency][en] : "—");
    phone_text(TXT_WAVES, duty_view.active || duty_view.dress ? dress_status() :
               local_text("仅在上岗时应用，警种单独选择", "Applied at sign-in · Role is separate"));
    const char *format = duty_view.active ? "%s    %s" : "%s    ‹  %s  ›";
    snprintf(line, sizeof line, format, local_text("执法单位", "Agency"), agency_code());
    phone_text(TXT_MODE, line);
    phone_text(TXT_RADIO, duty_view.agency ?
               local_text("县警署可选标准巡逻制服、水警制服或便衣", "Sheriff · Patrol, marine or own clothes") :
               local_text("罪城警局可选标准巡逻制服、摩巡制服或便衣", "VCPD · Patrol, motor or own clothes"));
    snprintf(line, sizeof line, format, local_text("制服", "Uniform"), uniform_name());
    phone_text(TXT_GUARD, line);
    phone_text(TXT_STATS, duty_view.active ? local_text("结束执勤后可更换单位和制服", "End shift to change agency or uniform") :
               duty_view.dress >= 4 ? local_text("原装恢复后可再次上岗", "Wait for restoration before signing in") :
               local_text("左右切换或按 × 选择，返回执勤页上岗", "Use ← / → or × to choose. Sign in on Duty."));
    phone_text(TXT_STARS, local_text("返回执勤", "Back to duty"));
}

static void setup_event(int key, int delta) {
    if (key != EV_DUTY_AGENCY && key != EV_DUTY_UNIFORM) return;
    if (duty_view.active) {
        message(local_text("请先结束执勤", "End shift first"));
        return;
    }
    if (!same_setup() || duty_view.shift_key < 3 || !(duty_view.shift_key & 1)) {
        duty_changed();
        return;
    }
    step(key == EV_DUTY_AGENCY ? PH_DUTY_AGENCY : PH_DUTY_UNIFORM, delta, 0, 2);
}
