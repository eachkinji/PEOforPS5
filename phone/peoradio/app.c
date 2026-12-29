/* Radio settings are separate from the VCPD scanner audio switch. */
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#include "phone.h"
#include "app_gen.h"
#include "files.h"

static PeoRadioSettings cfg;
static PeoRadioStatus current;
static int visible, english, invalid, newer;
static double refresh_at, notice_until;
static const char *notice;

static const char *tr(const char *zh, const char *en) {
    return english ? en : zh;
}

static void notify(const char *text) {
    notice_until = phone_now() + 2.0;
    notice = text;
}

static void read_settings(void) {
    PeoRadioSettings next = {0};
    struct stat info;
    invalid = newer = 0;
    unsigned bytes = sizeof(next);
    if (!stat(PEO_RADIO_CONFIG, &info) &&
        (info.st_size == PEO_RADIO_V1_BYTES || info.st_size == PEO_RADIO_V2_BYTES))
        bytes = (unsigned)info.st_size;
    if (phone_read_file(PEO_RADIO_CONFIG, &next, bytes) && peo_radio_decode(&next, bytes)) {
        cfg = next;
        return;
    }
    if (stat(PEO_RADIO_CONFIG, &info) == 0) {
        invalid = 1;
        newer = next.magic == PEO_RADIO_MAGIC && next.version > PEO_RADIO_SETTINGS_VERSION;
    }
    peo_radio_defaults(&cfg);
}

static void read_status(void) {
    struct stat info;
    time_t now = time(NULL);
    if (now <= 0 || stat(PEO_RADIO_STATE, &info) || info.st_mtime > now || now - info.st_mtime >= 4 ||
        !phone_read_file(PEO_RADIO_STATE, &current, sizeof(current)) || !peo_radio_status_valid(&current))
        current = (PeoRadioStatus){0};
    english = radio_phone_english();
    refresh_at = phone_now() + 0.5;
}

static void draw(void) {
    static const char *const status[][2] = {
        {"PEO 未连接", "PEO offline"}, {"读取字幕库", "Loading subtitles"},
        {"等待音轨", "Waiting for audio"}, {"缺少字幕资源", "Resources missing"},
        {"字幕资源有误", "Invalid resources"}, {"字幕显示中", "Showing subtitles"},
        {"字幕预览中", "Previewing subtitles"}, {"已连接车载电台", "Car radio tuned"},
        {"候选字幕", "Possible match"}, {"音乐已匹配", "Song matched"},
        {"音轨源未就绪", "Audio source unavailable"}, {"音轨采样超时", "Audio sample delayed"}
    };
    static const char *const langs[][2] = {
        {"中文", "Chinese"}, {"双语", "Bilingual"}, {"原文", "Original"}
    };
    static const char *const sizes[][2] = {
        {"小", "Small"}, {"中", "Medium"}, {"大", "Large"}
    };
    _Static_assert(sizeof(status)/sizeof(status[0]) == PEO_RADIO_SLOW + 1, "Review status labels");
    char hold[32], count[80];
    snprintf(hold, sizeof(hold), tr("%u 秒", "%u s"), cfg.hold_ms / 1000U);
    snprintf(count, sizeof(count), tr("已识别 %u 条", "%u matches"), current.hits);
    const char *detail = count;
    if (notice && phone_now() < notice_until) detail = notice;
    else if (newer) detail = tr("设置版本较新，请更新应用", "Update Radio to edit these settings");
    else if (invalid) detail = tr("设置有误，修改后恢复保存", "Invalid settings. Edit to restore.");
    else if (!current.status) detail = tr("连接后应用设置", "Settings apply when connected");
    else if (current.serial != cfg.serial) detail = tr("等待应用设置", "Waiting for settings to apply");
    else if (current.status == PEO_RADIO_PREVIEW)
        detail = tr("预览不计入识别次数", "Previews do not count as matches");
    else if (current.status == PEO_RADIO_MISSING || current.status == PEO_RADIO_ERROR)
        detail = tr("可预览字幕样式", "Style preview available");
    else if (current.status == PEO_RADIO_CANDIDATE)
        detail = tr("候选不计入识别次数", "Candidates do not count as matches");
    else if (current.status == PEO_RADIO_NO_AUDIO || current.status == PEO_RADIO_SLOW)
        detail = tr("正在重试，可预览字幕", "Retrying. Preview available.");
    else if (!(cfg.music | cfg.radio | cfg.police)) detail = tr("全部频道已关闭", "All channels off");
    phone_int(INT_LANGUAGE, english ? 2 : 0);
    phone_int(INT_POLICE, cfg.police);
    phone_int(INT_RADIO, cfg.radio);
    phone_int(INT_MUSIC, cfg.music);
    phone_text(TXT_STATUS, status[current.status][english]);
    phone_text(TXT_STATS, detail);
    phone_text(TXT_REVIEW, langs[cfg.language][english]);
    phone_text(TXT_SIZE, sizes[cfg.size][english]);
    phone_text(TXT_HOLD, hold);
    static const char *const positions[][2] = {
        {"右侧", "Right"}, {"左侧", "Left"}, {"顶部", "Top"}, {"底部", "Bottom"}
    };
    phone_text(TXT_POSITION, positions[cfg.music_position][english]);
    static const char *const programs[][2] = {
        {"右侧", "Right"}, {"顶部", "Top"}, {"字幕下方", "Below subtitles"}
    };
    phone_text(TXT_PROGRAM, programs[cfg.radio_position][english]);
    phone_text(TXT_CARD, cfg.card_mode == PEO_CARD_OFF ? tr("关闭", "Off") :
               cfg.card_mode == PEO_CARD_COMPACT ? tr("简洁", "Compact") : tr("详细", "Detailed"));
}

static uint32_t next_serial(uint32_t n) { return n == UINT32_MAX ? 1 : n + 1; }

static void change(int event) {
    int key = event & ~PHONE_EV_LEFT;
    int step = PHONE_EV_IS_LEFT(event) ? -1 : 1;
    if (key < 0 || key >= APP_NEVENTS || (phone_repeat() && key != EV_HOLD)) return;
    read_settings();
    read_status();
    if (newer) return;
    PeoRadioSettings next = cfg;
    switch (key) {
        case EV_POLICE: next.police ^= 1; break;
        case EV_RADIO: next.radio ^= 1; break;
        case EV_MUSIC: next.music ^= 1; break;
        case EV_POSITION: next.music_position = ((int)next.music_position + step + 4) % 4; break;
        case EV_PROGRAM: next.radio_position = ((int)next.radio_position + step + 3) % 3; break;
        case EV_CARD: next.card_mode = ((int)next.card_mode + step + 3) % 3; break;
        case EV_SUBTITLE: next.language = ((int)next.language + step + 3) % 3; break;
        case EV_SIZE: next.size = ((int)next.size + step + 3) % 3; break;
        case EV_HOLD:
            next.hold_ms = 1000U * (1 + ((int)next.hold_ms / 1000 - 1 + step + 15) % 15);
            break;
        case EV_PREVIEW:
            if (!current.status) {
                notify(tr("请先启动 PEO 再预览", "Start PEO to preview subtitles"));
                return;
            }
            next.preview = next_serial(next.preview);
            break;
        default: return;
    }
    next.serial = next_serial(next.serial);
    if (!peo_radio_valid(&next) || !phone_replace(PEO_RADIO_CONFIG, &next, sizeof(next))) {
        notify(tr("保存失败，请重试", "Save failed. Try again."));
        return;
    }
    cfg = next;
    invalid = 0;
    if (key == EV_PREVIEW) notify(tr("已请求预览，请收起手机", "Preview requested. Close phone."));
    else notify(tr("设置已保存", "Settings saved"));
}

void app_init(void) {
    visible = 0;
    notice = NULL;
    read_settings();
    read_status();
    draw();
}

void app_event(int event) {
    if (event == PHONE_EV_HIDDEN || event == PHONE_EV_GAME) {
        visible = 0;
        notice = NULL;
        return;
    }
    if (phone_shown() != 1) return;
    if (event == PHONE_EV_SHOWN) {
        visible = 1;
        read_settings();
        read_status();
    } else if (visible) change(event);
    draw();
}

void app_tick(double now) {
    if (!visible || phone_shown() != 1 || now < refresh_at) return;
    read_status();
    draw();
}
