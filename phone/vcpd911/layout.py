"""PEO • Vice City Police Department."""
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'ui'))
from peo_layout import (LEFT, MID, RIGHT, POLICE, DispatchUI, LP, bind_text,
                        label, panel, stack, ui)

view = DispatchUI(HERE, 'VCPD', 'APP_ICON_PHONE_SMALL',
                  '上岗执勤、接案、呼援，或上报警情、监听调度电台。在 AI爽窥 对准目标，按住 R1 分析后按叉键举报。',
                  # tab_hotkey builds the game's L1/R1 control. tab_keys alone
                  # only tells FruitBasket to forward its events to app.c.
                  POLICE, first='STARS', parents={2: 1}, tab_hotkey=2)
# The first three toggles also store language. Use visibility bindings
# instead of allocating another text slot for each of the fixed labels.
view.english = {
    'VCPD警务平台': 'VCPD Dispatch',
    '切换警情等级': 'Select response level',
    '上报警情': 'Report incident',
    '撤回上报': 'Withdraw report',
    '警员执勤': 'Police duty',
    '浏览警情': 'Browse cases',
    '接案或切换主案': 'Take or switch case',
    '请求支援': 'Request backup',
    '退出关注': 'Leave case',
    '退出关注后，警方继续办案。': 'Police keep working after you leave a case.',
    '随机犯罪': 'Random crime',
    '警务设置': 'Settings',
    '长按↑开 AI爽窥，按住 R1 分析后按叉键举报': 'Hold ↑ for WAiNK, hold R1 to scan, then press × to report',
    '按 × 切换警情大类': '× Change category',
    '警情事由': 'Incident',
    '警察增援': 'Backup',
    '报警模式': 'Response',
    '警务模块': 'Police modules',
    'AI爽窥举报（假警）': 'WAiNK reports',
    '路人目击报警': 'Witness reports',
    '警察接敌修复': 'Police response',
    '据点警匪冲突': 'Hideout battles',
    '追捕升级': 'Pursuit escalation',
    '非致命抓捕押送': 'Nonlethal arrests',
    '任务期间自动暂停': 'Mission pause',
    '场景测试': 'Scene tests',
    '测试抓捕': 'Arrest test',
    '测试追捕': 'Pursuit test',
    '返回 VCPD': 'Back to VCPD',
    '返回修改': 'Go back',
    '确认执行': 'Confirm',
    '请在 15 秒内确认，返回或收起手机会取消。': 'Confirm in 15 seconds. Going back or closing the phone cancels.',
}
app = view.app
stars, crime, waves, mode, radio, guard = [
    app.text(n) for n in ('stars', 'crime', 'waves', 'mode', 'radio', 'guard')]
modules = [('FAKE', 'AI爽窥举报（假警）'), ('REPORT', '路人目击报警'), ('AI', '警察接敌修复'),
           ('HIDEOUT', '据点警匪冲突'), ('PURSUIT', '追捕升级'), ('ARREST', '非致命抓捕押送')]
# The SDK binds TabCount to a constant conversion of INT(0). The conversion
# ignores its input, so the actual slot can still hold the first switch.
toggles = {key: ui.INT(0) if key == 'FAKE' else app.int(key, max=3 if key in ('REPORT', 'AI') else 1)
           for key, title in modules}
view.language_slots = tuple(toggles[k] for k in ('FAKE', 'REPORT', 'AI'))


@app.screen
def home():
    return view.home('VCPD警务平台',
                     view.home_row('STARS', '切换警情等级', adjust=True),
                     view.home_row('CALL', '上报警情'),
                     view.home_row('CANCEL', '撤回上报', arrow=True),
                     view.home_row('RADIO', '监听调度电台: 自动', adjust=True, arrow=True, dynamic=radio),
                     links=[view.home_row('DUTY', '警员执勤', arrow=True)],
                     options=view.home_row('OPTIONS', '警务设置', arrow=True, shortcut='R1'),
                     hint='长按↑开 AI爽窥，按住 R1 分析后按叉键举报')


@app.page(1)
def settings():
    option = view.option
    return stack('STACK_Settings', [
        view.header('警务设置'),
        panel('PAN_Report', [
            *view.labels('TXT_CategoryHint', '按 × 切换警情大类', lp=LP(ha=LEFT, va=MID, m=(60, 0, 0, 0)),
                  color=POLICE.muted, size=31),
            label('TXT_CurrentLevel', ' ', lp=LP(360, ha=RIGHT, va=MID, m=(0, 0, 60, 0)),
                  color=POLICE.muted, size=31, fit=True, halign='RIGHT', binding=bind_text(stars)),
        ], LP(h=74)),
        view.section('DispatchOptions', [
            option('CRIME', '警情事由', value=crime, select='CATEGORY'),
            option('WAVES', '警察增援', value=waves),
            option('MODE', '报警模式', value=mode, last=True),
        ], 88),
        view.caption('System', '警务模块'),
        view.section('Modules', [option(key, title, toggle=toggles[key]) for key, title in modules] + [
            option('GUARD', '任务期间自动暂停', value=guard, last=True),
        ], 88),
        view.caption('Sandbox', '场景测试'),
        view.section('Tests', [
            option('TEST_ARREST', '测试抓捕'),
            option('TEST_PURSUIT', '测试追捕'),
            option('BACK', '返回 VCPD', link=True, last=True),
        ], 88),
    ], padding=0)


@app.page(2)
def confirm_test():
    return view.confirmation('场景测试')


# FruitBasket has nine allocatable text slots. Duty reuses the hidden
# Settings and Home slots, which are restored on leaving this page.
shift, subject, location, support, position = stars, crime, waves, mode, guard
random_mode, random_status = radio, view.stats


@app.page(3)
def duty():
    def detail(key, slot, top, size, color):
        return label('TXT_' + key, ' ', lp=LP(692, ha=LEFT, m=(40, top, 0, 0)),
                     color=color, size=size, fit=True, binding=bind_text(slot))

    return stack('STACK_Duty', [
        view.header('警员执勤'),
        # Opening the page with two quick presses only browses incidents.
        view.section('Browse', [view.option('DUTY_BROWSE', '浏览警情', value=position,
                                           last=True, height=104)], 104, top=30),
        panel('PAN_Case', [
            ui.rect('RECT_Card', color=POLICE.cell, radius=38),
            detail('Subject', subject, 32, 49, POLICE.ink),
            detail('Location', location, 116, 40, POLICE.accent),
            detail('Support', support, 184, 35, POLICE.muted),
        ], LP(h=264, m=(40, 20, 40, 0))),
        view.section('CaseActions', [
            view.option('DUTY_FOCUS', '接案或切换主案', height=104, link=True),
            view.option('DUTY_BACKUP', '请求支援', height=104),
            view.option('DUTY_LEAVE', '退出关注', height=104, last=True),
        ], 104, top=32),
        view.caption('LeaveHint', '退出关注后，警方继续办案。'),
        view.section('Shift', [view.home_row('DUTY_SET', '上岗', dynamic=shift)], 114, top=42),
        view.section('Random', [view.option('RANDOM_MODE', '随机犯罪', value=random_mode,
                                           last=True, height=104)], 104, top=20),
        label('TXT_RandomStatus', ' ', lp=LP(740, ha=LEFT, m=(60, 16, 0, 10)),
              color=POLICE.muted, size=31, fit=True, binding=bind_text(random_status)),
        view.section('DutyBack', [view.option('DUTY_BACK', '返回 VCPD', height=104,
                                             link=True, last=True)], 104, top=20),
    ], padding=0)


sample = {view.status: '已连接', view.stats: '当前: 持械冲突(★★)',
          stars: '持械冲突(★★)', crime: '谋杀未遂/枪击', waves: '3 轮', mode: '蓝圈 · 玩家 0 星',
          radio: '监听调度电台: 自动', guard: '开',
          view.review: '测试抓捕~n~将在附近生成警察和无枪嫌犯。'}
PREVIEW_STATES = {
    'home': view.sample(0, 'STARS', sample),
    'english': view.sample(0, 'STARS', {**sample, view.status: 'Connected',
                                         view.stats: 'Selected Armed conflict (★★)',
                                         radio: 'Dispatch radio · Auto'},
                           {slot: 2 for slot in view.language_slots}),
    'reference': view.sample(0, 'STARS', {**sample, view.stats: '当前: 暴乱(★★★★)',
                                           stars: '暴乱(★★★★)', radio: '监听调度电台: 开'}),
    'active': view.sample(0, 'CANCEL', {**sample, view.stats: '枪击(★★★) · 活动:1',
                                        stars: '枪击(★★★)', radio: '监听调度电台: 开'}),
    'settings': view.sample(1, 'REPORT', sample, {key: 1 for key in toggles.values()}),
    'confirm': view.sample(2, 'ABORT', sample),
    'duty': view.sample(3, 'DUTY_BACKUP', {**sample, shift: '正在执勤 · 按 × 下班', position: '‹  2 / 4  ›',
                                           subject: '主案 · 枪击  ★★★', location: '目击中 · 东北  148 米',
                                           random_mode: '‹  徒手袭击  ›', random_status: '已观察到袭击',
                                           support: '支援警力正在接近'}),
    'observe': view.sample(3, 'RANDOM_MODE', {**sample, shift: '未执勤 · 按 × 上岗', position: '—',
                                              subject: '未执勤', location: '上岗后可接案', support: ' ',
                                              random_mode: '‹  只观察  ›', random_status: '正在寻找合适的路人'}),
    'duty_en': view.sample(3, 'DUTY_BROWSE', {**sample, view.status: 'Connected',
                                              shift: 'On duty · × End shift', position: '‹  8 / 8  ›',
                                              random_mode: '‹  Unarmed assault  ›', random_status: 'Attack observed',
                                              subject: 'Primary · Officer attacked  ★★★★★',
                                              location: 'Last seen · NW  99999 m', support: 'Backup contact lost'},
                           {slot: 2 for slot in view.language_slots}),
    'offline': view.sample(0, 'STARS', {**{k: '—' for k in sample},
                                        view.status: 'PEO 未连接', view.stats: 'PEO 未连接',
                                        radio: '监听调度电台: —'}),
}

if __name__ == '__main__':
    app.main()
