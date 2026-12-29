"""PEO • Vice City Police Department."""
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'ui'))
from peo_layout import (LEFT, MID, RIGHT, POLICE, DispatchUI, LP, bind_text,
                        label, panel, stack, ui)

view = DispatchUI(HERE, 'VCPD', 'APP_ICON_PHONE_SMALL',
                  '到警局签到执勤，接警、追捕、呼援，查看警车、搭档与执勤报告。也可上报警情、监听调度电台。',
                  # tab_hotkey builds the game's L1/R1 control. tab_keys alone
                  # only tells FruitBasket to forward its events to app.c.
                  POLICE, first='STARS', parents={2: 3, 4: 3, 5: 3, 6: 3, 7: 4, 8: 3, 9: 6, 10: 5, 11: 3}, tab_hotkey=2)
# Rotate the language bit over all six switches to keep the title and
# action labels on each page within FruitBasket's per-model limit.
view.english = {
    'VCPD警务平台': 'VCPD Dispatch',
    '切换警情等级': 'Select response level',
    '上报警情': 'Report incident',
    '撤回上报': 'Withdraw report',
    '警员执勤': 'Police duty',
    '最近警局': 'Station',
    '警种': 'Role',
    '执法单位与制服': 'Agency & uniform',
    '接受派单': 'Accept call',
    '盘查眼前人车': 'Check person or driver ahead',
    '拒绝派单': 'Decline call',
    '警情处置': 'Cases',
    '警车与搭档': 'Unit',
    '执勤报告': 'Report',
    '返回执勤': 'Back to duty',
    '拦停嫌疑人': 'Order to stop',
    '盘查与处置': 'Checks',
    '核查身份': 'Check ID',
    '核查驾照': 'Check license',
    '查询车牌': 'Run plate',
    '酒精检测': 'Breath analysis',
    '毒品检测': 'Drug screening',
    '现场搜查': 'Search',
    '开具罚单': 'Issue ticket',
    '警告并放行': 'Warn and release',
    '放行': 'Release',
    '返回警情处置': 'Back to cases',
    '命令投降': 'Order to surrender',
    '上铐拘捕': 'Handcuff',
    '押送嫌疑人': 'Escort suspect',
    '移交嫌疑人': 'Hand over suspect',
    '领取或归还警车': 'Request or return car',
    '呼叫或遣返搭档': 'Call or dismiss partner',
    '警局领装': 'Equipment',
    '取消，返回警车与搭档': 'Cancel and return to Unit',
    '执勤统计': 'Service record',
    '接警次数': 'Calls taken',
    '警局收押': 'Station bookings',
    '完成任务': 'Completed',
    '执勤余额': 'Duty funds',
    '余额可在警局购置装备，与游戏钱包分开。': 'Buy equipment at a station. Game cash is separate.',
    '浏览警情': 'Browse cases',
    '接案或切换主案': 'Take or switch case',
    '请求支援': 'Request backup',
    '退出关注': 'Leave case',
    '随机警情': 'Callouts',
    '‹  左右浏览警情类型  ›': '‹  Browse callout types  ›',
    '案情记录': 'History',
    '浏览记录': 'Browse log',
    '返回执勤报告': 'Back to report',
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
    '返回 VCPD': 'Back to VCPD',
    '结束执勤': 'End shift',
    '取消，继续执勤': 'Cancel and stay on duty',
    '先移交再下班': 'Hand over and end shift',
    '15 秒内未确认或收起手机将取消下班。': 'Close the phone or wait 15 seconds to cancel.',
}
app = view.app
stars, crime, waves, mode, radio, guard = [
    app.text(n) for n in ('stars', 'crime', 'waves', 'mode', 'radio', 'guard')]
modules = [('FAKE', 'AI爽窥举报（假警）'), ('REPORT', '路人目击报警'), ('AI', '警察接敌修复'),
           ('HIDEOUT', '据点警匪冲突'), ('PURSUIT', '追捕升级'), ('ARREST', '非致命抓捕押送')]
# The SDK binds TabCount to a constant conversion of INT(0). The conversion
# ignores its input, so the actual slot can still hold the first switch.
toggles = {key: ui.INT(0) if key == 'FAKE' else app.int(key, max=3)
           for key, title in modules}
view.language_slots = tuple(toggles.values())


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
        view.section('Return', [option('BACK', '返回 VCPD', link=True, last=True)], 88, top=32),
    ], padding=0)


@app.page(2)
def end_shift():
    # On P2 the sixth switch controls the custody-only handover action.
    slots = view.language_slots
    view.language_slots = slots[:-1]
    content = stack('STACK_EndShift', [
        view.header('结束执勤'),
        view.review_card(255),
        menu('CancelShift', [('ABORT', '取消，继续执勤')], 116),
        stack('STACK_Handover', [menu('Relieve', [('DUTY_RELIEVE', '先移交再下班', dict(link=True))], 116)],
              LP(), padding=0, binding=ui.bind_if('Visible', toggles['ARREST'], 1)),
        view.section('EndShift', [view.home_row('APPLY', ' ', dynamic=guard)], 114, top=20),
        view.caption('Expiry', '15 秒内未确认或收起手机将取消下班。'),
    ], padding=0)
    view.language_slots = slots
    return content


# Each visible page borrows up to eight text slots in addition to status.
# Keep the review slot reserved while P2 is open.
def detail(key, slot, top, size, color, *, left=42, width=700):
    return label('TXT_' + key, ' ', lp=LP(width, ha=LEFT, m=(left, top, 0, 0)),
                 color=color, size=size, fit=True, binding=bind_text(slot))


def briefing(kicker, subject, detail_line):
    return panel('PAN_Briefing', [
        ui.rect('RECT_Card', color=POLICE.cell, radius=38),
        ui.rect('RECT_Stripe', color=POLICE.accent, radius=5,
                lp=LP(9, 152, ha=LEFT, va=MID, m=(30, 0, 0, 0))),
        detail('Channel', kicker, 23, 31, POLICE.accent, left=66, width=682),
        detail('Subject', subject, 74, 49, POLICE.ink, left=66, width=682),
        detail('Location', detail_line, 151, 35, POLICE.muted, left=66, width=682),
    ], LP(h=226, m=(40, 14, 40, 0)))


def note(key, slot):
    return label('TXT_' + key, ' ', lp=LP(744, ha=LEFT, m=(60, 14, 0, 6)),
                 color=POLICE.muted, size=31, fit=True, binding=bind_text(slot))


def menu(name, rows, height=90, top=20):
    # Keep navigation inside each section. A value row supports adjustment,
    # except for the station pin (one-shot action).
    buttons = []
    for i, row in enumerate(rows):
        key, title, *options = row
        button = view.option(key, title, **(options[0] if options else {}),
                             last=i == len(rows) - 1, height=height)
        buttons.append(button)
    if len(buttons) == 2:
        # FruitBasket can skip the second target in a two-item nav column.
        buttons = [stack('NAV_' + name + str(i), [button], LP(), padding=0, behaviors=[ui.nav(None)])
                   for i, button in enumerate(buttons)]
    return view.section(name, buttons, height, top=top)


def station_row(height):
    children = [
        ui.rect('RECT_Rule', color=POLICE.paper, lp=LP(h=3, va='VALIGN_BOTTOM', m=(34, 0, 20, 0))),
        ui.rect('RECT_Focus', color=POLICE.accent, style='WIDGET_FOCUS_ADORNMENT', radius=34,
                binding=ui.focus_binding()),
        ui.rect('RECT_Inset', color=POLICE.cell, radius=27, lp=ui.FILL((7, 7, 7, 7)),
                binding=ui.focus_binding()),
        *view.labels('TXT_Key', '最近警局', lp=LP(ha=LEFT, va=MID, m=(34, 0, 0, 0)),
                     color=POLICE.accent, size=39),
        label('TXT_Station', ' ', lp=LP(548, ha=RIGHT, va=MID, m=(0, 0, 34, 0)),
              size=33, fit=True, halign='RIGHT', color=POLICE.muted, binding=bind_text(mode)),
    ]
    return view.interactive('DUTY_PIN', children, height)


def setup_link(height):
    # Only the fifth language slot has two more bindings available. Keep
    # the existing rotation intact for pages built after this row.
    slots, index = view.language_slots, view.language_index
    view.language_slots = (toggles['PURSUIT'],)
    row = view.option('DUTY_SETUP', '执法单位与制服', link=True, height=height)
    view.language_slots, view.language_index = slots, index
    return row


@app.page(3)
def duty():
    # First focus opens the call desk, never accepting a call or ending a shift.
    return stack('STACK_Duty', [
        view.header('警员执勤'),
        briefing(view.review, crime, waves),
        note('Assignment', view.stats),
        menu('Dispatch', [
            ('DUTY_CASES', '警情处置', dict(link=True)),
            ('DUTY_ACCEPT', '接受派单'),
            ('DUTY_DECLINE', '拒绝派单'),
        ], 82),
        # The inspection shortcut exists only on shift without an active
        # assignment. Keep the language bit when encoding visibility (1/2).
        stack('STACK_Inspect', [
            stack('STACK_InspectActive', [
                menu('Inspect', [('DUTY_INSPECT', '盘查眼前人车', dict(link=True))], 82, top=10),
            ], LP(), padding=0, binding=ui.bind_if('Visible', toggles['ARREST'], 2, 'LESS_EQUAL')),
        ], LP(), padding=0, binding=ui.bind_if('Visible', toggles['ARREST'], 1, 'GREATER_EQUAL')),
        view.section('Shift', [
            station_row(82),
            view.option('DUTY_ROLE', '警种', value=guard, height=82),
            setup_link(82),
            view.interactive('DUTY_SET', [
                ui.rect('RECT_Focus', color=POLICE.accent, radius=34, binding=ui.focus_binding()),
                ui.rect('RECT_Inset', color=POLICE.cell, radius=27, lp=ui.FILL((7, 7, 7, 7))),
                label('TXT_Shift', ' ', lp=LP(704, ha=LEFT, va=MID, m=(34, 0, 0, 0)),
                      size=39, fit=True, color=POLICE.ink, binding=bind_text(stars)),
            ], 82),
        ], 82, top=16),
        menu('Resources', [
            ('DUTY_UNIT', '警车与搭档', dict(link=True)),
            ('DUTY_REPORT', '执勤报告', dict(link=True)),
            ('DUTY_CALLOUTS', '随机警情', dict(link=True)),
        ], 82),
        note('CalloutStatus', radio),
        menu('DutyBack', [('DUTY_BACK', '返回 VCPD', dict(link=True))], 82, top=10),
    ], padding=0)


@app.page(4)
def cases():
    return stack('STACK_Cases', [
        view.header('警情处置'),
        briefing(mode, crime, waves),
        menu('Cases', [
            ('DUTY_BROWSE', '浏览警情', dict(value=guard)),
            ('DUTY_FOCUS', '接案或切换主案', dict(link=True)),
            ('DUTY_BACKUP', '请求支援'),
            ('DUTY_LEAVE', '退出关注'),
        ], 86),
        note('Progress', radio),
        note('FieldStatus', view.stats),
        menu('Scene', [
            ('DUTY_STOP', '拦停嫌疑人'),
            ('DUTY_CHECKS', '盘查与处置', dict(link=True)),
            ('DUTY_SURRENDER', '命令投降'),
            ('DUTY_CUFF', '上铐拘捕'),
            ('DUTY_ESCORT', '押送嫌疑人'),
            ('DUTY_HANDOVER', '移交嫌疑人'),
        ], 86, top=10),
        menu('CasesBack', [('CASES_BACK', '返回执勤', dict(link=True))], 86),
    ], padding=0)


@app.page(5)
def unit():
    return stack('STACK_Unit', [
        view.header('警车与搭档'),
        briefing(view.review, crime, waves),
        menu('UnitBack', [('UNIT_BACK', '返回执勤', dict(link=True))]),
        menu('Garage', [('DUTY_GARAGE', '领取或归还警车')], 105, top=42),
        note('GarageStatus', mode),
        menu('Partner', [('DUTY_PARTNER', '呼叫或遣返搭档')], 105, top=42),
        note('PartnerStatus', guard),
        view.section('Equipment', [view.home_row('DUTY_EQUIP', ' ', dynamic=radio, arrow=True)], 114, top=42),
        note('EquipmentRole', stars),
        view.section('Supply', [view.home_row('DUTY_BUY', ' ', dynamic=view.stats, arrow=True)], 114, top=20),
    ], padding=0)


@app.page(6)
def report():
    rows = []
    for key, title, slot in [('Taken', '接警次数', stars), ('Booked', '警局收押', guard),
                             ('Resolved', '完成任务', radio), ('Pay', '执勤余额', mode)]:
        rows.append(panel('PAN_' + key, [
            *view.labels('TXT_Title', title, lp=LP(ha=LEFT, va=MID, m=(34, 0, 0, 0)),
                         color=POLICE.ink, size=39),
            label('TXT_Value', ' ', lp=LP(375, ha=RIGHT, va=MID, m=(0, 0, 34, 0)),
                  size=39, fit=True, halign='RIGHT', color=POLICE.accent, binding=bind_text(slot)),
        ], LP(h=108)))
    return stack('STACK_Report', [
        view.header('执勤报告'),
        briefing(view.review, crime, waves),
        view.caption('Stats', '执勤统计'),
        panel('PAN_Metrics', [
            ui.rect('RECT_Card', color=POLICE.cell, radius=38),
            stack('GRP_Metrics', rows, LP(), padding=0),
        ], LP(h=432, m=(40, 0, 40, 0))),
        view.caption('PayHint', '余额可在警局购置装备，与游戏钱包分开。'),
        note('Standing', view.stats),
        menu('Archive', [('DUTY_HISTORY', '案情记录', dict(link=True))]),
        menu('ReportBack', [('REPORT_BACK', '返回执勤', dict(link=True))]),
    ], padding=0)


@app.page(7)
def checks():
    return stack('STACK_Checks', [
        view.header('盘查与处置'),
        briefing(view.review, crime, waves),
        note('Facts', guard),
        note('Evidence', mode),
        note('Charges', radio),
        menu('Investigation', [
            ('DUTY_ID', '核查身份'), ('DUTY_LICENSE', '核查驾照'),
            ('DUTY_PLATE', '查询车牌'), ('DUTY_BREATH', '酒精检测'),
            ('DUTY_DRUG', '毒品检测'), ('DUTY_SEARCH', '现场搜查'),
        ], 80),
        note('Disposition', view.stats),
        menu('Disposition', [
            ('DUTY_TICKET', '开具罚单'), ('DUTY_WARN', '警告并放行'), ('DUTY_RELEASE', '放行'),
        ], 80),
        menu('ChecksBack', [('CHECKS_BACK', '返回警情处置', dict(link=True))], 80),
    ], padding=0)


@app.page(8)
def callouts():
    # The catalogue is read-only. Browsing an incident cannot trigger it.
    return stack('STACK_Callouts', [
        view.header('随机警情'),
        briefing(view.review, crime, waves),
        view.section('Guide', [view.home_row('CALLOUT_BROWSE', '‹  左右浏览警情类型  ›', adjust=True)], 114, top=20),
        view.section('Generator', [view.home_row('CALLOUT_SWITCH', ' ', dynamic=view.stats)], 114, top=30),
        view.section('Families', [
            view.home_row('CALLOUT_VEHICLE', ' ', dynamic=stars),
            view.home_row('CALLOUT_FOOT', ' ', dynamic=guard),
            view.home_row('CALLOUT_CRASH', ' ', dynamic=mode),
            view.home_row('CALLOUT_SHOOTOUT', ' ', dynamic=radio),
        ], 114, top=20),
        menu('CalloutsBack', [('CALLOUT_BACK', '返回执勤', dict(link=True))]),
    ], padding=0)


@app.page(9)
def history():
    return stack('STACK_History', [
        view.header('案情记录'),
        briefing(view.review, crime, waves),
        menu('LogBook', [('LOG_BROWSE', '浏览记录', dict(value=guard))]),
        note('Verdict', view.stats),
        menu('LogBack', [('LOG_BACK', '返回执勤报告', dict(link=True))]),
    ], padding=0)


@app.page(10)
def equipment():
    # Give each label one of the three language switches with a spare pair
    # of bindings. The confirmation must not share actions with End shift.
    slots = view.language_slots
    view.language_slots = (slots[0], slots[3], slots[4])
    content = stack('STACK_Equipment', [
        view.header('警局领装'),
        briefing(view.review, crime, waves),
        note('Inventory', mode),
        note('Duplicate', guard),
        menu('EquipBack', [('EQUIP_BACK', '取消，返回警车与搭档')], 112, top=42),
        view.section('EquipConfirm', [view.home_row('EQUIP_APPLY', ' ', dynamic=radio)], 114, top=20),
        note('EquipExpiry', view.stats),
    ], padding=0)
    view.language_slots = slots
    return content


@app.page(11)
def shift_setup():
    # All labels on this page come from the same live snapshot as their
    # values. Reuse text slots instead of binding any more integer switches.
    return stack('STACK_ShiftSetup', [
        view.header('VCPD'),
        briefing(view.review, crime, waves),
        view.section('Agency', [view.home_row('DUTY_AGENCY', ' ', dynamic=mode, adjust=True)], 114, top=36),
        note('UniformOptions', radio),
        view.section('Uniform', [view.home_row('DUTY_UNIFORM', ' ', dynamic=guard, adjust=True)], 114, top=32),
        note('SetupHelp', view.stats),
        view.section('SetupReturn', [view.home_row('SETUP_BACK', ' ', dynamic=stars, arrow=True)], 114, top=48),
    ], padding=0)


sample = {view.status: '已连接', view.stats: '当前: 持械冲突(★★)',
          stars: '持械冲突(★★)', crime: '谋杀未遂/枪击', waves: '3 轮', mode: '蓝圈 · 玩家 0 星',
          radio: '监听调度电台: 自动', guard: '开',
          view.review: '嫌疑人已上铐。~n~可先移交，或解除控制后下班。'}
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
    'confirm': view.sample(2, 'ABORT', {**sample, guard: '解除控制并下班'}, {toggles['ARREST']: 1}),
    'duty': view.sample(3, 'DUTY_ACCEPT', {**sample, view.review: '接警倒计时 · 18 秒',
                                          crime: '枪击  ★★★', waves: '目击中 · 东北  148 米',
                                          mode: '标记 · 罪城警局  西南 482 米', guard: '巡警', stars: 'VCPD · 已换装 · 按 × 下班',
                                          radio: '疑似酒驾 · 待核实', view.stats: '选择接受或拒绝派单'},
                        {toggles['ARREST']: 1}),
    'station': view.sample(3, 'DUTY_SETUP', {**sample, view.review: '警局签到 · VCPD · 摩巡制服',
                                              crime: '罪城警局', waves: '请到警局 30 米内上岗',
                                              mode: '标记 · 罪城警局  东 267 米', guard: '‹  特警  ›', stars: '未执勤 · 按 × 上岗',
                                              radio: '随机警情 · 等候警情', view.stats: '选择最近警局可切换地图标记'}),
    'duty_en': view.sample(3, 'DUTY_CASES', {**sample, view.status: 'Connected',
                                             view.review: 'Dispatch · 18 s left', crime: 'Officer attacked  ★★★★★',
                                             waves: 'Last seen · NW  99999 m', mode: 'Unmark · Port Gellhorn PD  NE 865 m',
                                             guard: 'SWAT', stars: 'KCSO · Uniform applied · × End shift',
                                             radio: 'Possible DUI · Unconfirmed', view.stats: 'Accept or decline this call'},
                           {slot: 2 for slot in view.language_slots}),
    'setup': view.sample(11, 'DUTY_UNIFORM', {**sample, view.review: '上岗设置 · 巡警',
                                              crime: '罪城警察局', waves: '仅在上岗时应用，警种单独选择',
                                              mode: '执法单位    ‹  VCPD  ›', guard: '制服    ‹  摩巡制服  ›',
                                              view.stats: '左右切换或按 × 选择，返回执勤页上岗',
                                              radio: '罪城警局可选标准巡逻制服、摩巡制服或便衣', stars: '返回执勤'}),
    'setup_en': view.sample(11, 'SETUP_BACK', {**sample, view.status: 'Connected', view.review: 'On duty · SWAT',
                                                crime: "Leonard County Sheriff's Office", waves: 'Failed · Own clothes kept',
                                                mode: 'Agency    LCSO', guard: 'Uniform    Marine patrol',
                                                view.stats: 'End shift to change agency or uniform',
                                                radio: 'Sheriff · Patrol, marine or own clothes', stars: 'Back to duty'},
                            {slot: 2 for slot in view.language_slots}),
    'cases': view.sample(4, 'DUTY_CUFF', {**sample, guard: '‹  2 / 4  ›', crime: '主案 · 枪击  ★★★',
                                          waves: '目击中 · 东北  2 米', mode: '支援警力正在接近',
                                          radio: '退出关注后，警方继续办案。', view.stats: '已举手投降 · 2.25 米内上铐'}),
    'cases_en': view.sample(4, 'DUTY_BACKUP', {**sample, view.status: 'Connected', guard: '‹  8 / 8  ›',
                                                crime: 'Primary · Officer attacked  ★★★★★', mode: 'Backup en route',
                                                waves: 'Last seen · NW  99999 m', radio: 'Last sighting 31 s ago · Search the area',
                                                view.stats: 'Find the suspect first'},
                            {slot: 2 for slot in view.language_slots}),
    'unit': view.sample(5, 'DUTY_BUY', {**sample, view.review: 'VCPD · 保留原装', crime: '特警 · 便衣执勤',
                                           waves: '罪城警局 · 西  18 米', mode: '警车已就绪', guard: '搭档正在赶来 · × 取消',
                                           radio: '警局领装 · 免费配枪', stars: '巡警 K17 · 特警 Duke 556 · 每班一次',
                                           view.stats: '购置 PD-90  $500 · 余额 $750'}),
    'unit_en': view.sample(5, 'DUTY_PARTNER', {**sample, view.status: 'Connected', view.review: 'LCSO · Uniform applied',
                                               crime: 'SWAT · Recognized by game', waves: 'Vice City PD · W  460 m',
                                               mode: 'Patrol car ready', guard: 'Partner en route · × Cancel',
                                               radio: 'Station equipment · Free', stars: 'Patrol K17 · SWAT Duke 556 · Once per shift',
                                               view.stats: 'Buy PD-90  $500 · Funds $750'},
                           {slot: 2 for slot in view.language_slots}),
    'equip': view.sample(10, 'EQUIP_BACK', {**sample, view.review: '特警 · 每班限领一次', crime: 'Duke 556',
                                            waves: '警局 30 米内步行领取', mode: '放入个人背包，下班后保留。',
                                            guard: '已持有这把枪时不会重复发放。', radio: '确认领取', view.stats: '15 秒内未确认或收起手机将取消。'}),
    'buy': view.sample(10, 'EQUIP_BACK', {**sample, view.review: '执勤账户 · 购置装备', crime: 'KVGA-12  ·  $300',
                                          waves: '余额 $750 · 确认入包后扣款', mode: '放入个人背包，下班后保留。',
                                          guard: '已持有这把枪时不会重复发放。', radio: '确认购买  $300',
                                          view.stats: '15 秒内未确认或收起手机将取消。'}),
    'buy_en': view.sample(10, 'EQUIP_BACK', {**sample, view.status: 'Connected', view.review: 'Duty funds · Purchase',
                                             crime: 'PD-90  ·  $500', waves: 'Funds $750 · Pay on delivery',
                                             mode: 'Added to your inventory. You keep it after duty.',
                                             guard: 'No duplicate if you already own this weapon.', radio: 'Confirm purchase  $500',
                                             view.stats: 'Close the phone or wait 15 seconds to cancel.'},
                          {slot: 2 for slot in view.language_slots}),
    'equip_en': view.sample(10, 'EQUIP_BACK', {**sample, view.status: 'Connected', view.review: 'Patrol · Once per shift',
                                               crime: 'K17', waves: 'Collect on foot within 30 m of a station',
                                               mode: 'Added to your inventory. You keep it after duty.',
                                               guard: 'No duplicate if you already own this weapon.',
                                               radio: 'Confirm pickup', view.stats: 'Close the phone or wait 15 seconds to cancel.'},
                            {slot: 2 for slot in view.language_slots}),
    'report': view.sample(6, 'REPORT_BACK', {**sample, view.review: '警员档案', crime: '资深警员 · 5 / 9',
                                              waves: '经验 1280 XP · 声誉 82 / 100', stars: '19',
                                              guard: '8', radio: '12', mode: '$320', view.stats: '执勤资格正常'}),
    'report_en': view.sample(6, 'REPORT_BACK', {**sample, view.status: 'Connected',
                                                 view.review: 'Officer record', crime: 'Senior Officer · 5 / 9',
                                                 waves: '1280 XP · Reputation 82 / 100', stars: '19',
                                                 guard: '8', radio: '12', mode: '$320', view.stats: 'In good standing'},
                             {slot: 2 for slot in view.language_slots}),
    'checks': view.sample(7, 'DUTY_TICKET', {**sample, view.review: '已查 2 项 · 紧张度 56 / 100', crime: '交通违章',
                                             waves: '身份 · 车牌', mode: '证据 · 违章', radio: '指控 · 违章',
                                             guard: '已核实 · 违章', view.stats: '可开罚单或警告放行'}),
    'checks_en': view.sample(7, 'DUTY_RELEASE', {**sample, view.status: 'Connected', view.review: '6 checks · Stress 56 / 100',
                                                  crime: 'Traffic violation', waves: 'ID · License · Plate · Breath · Drug · Search',
                                                  mode: 'Evidence · Traffic', radio: 'Charges · Traffic', guard: 'Verified · Traffic',
                                                  view.stats: 'Ticket issued · Release when done'},
                             {slot: 2 for slot in view.language_slots}),
    'callouts': view.sample(8, 'CALLOUT_BROWSE', {**sample, view.review: '04 / 39   ·   车辆', crime: '疑似酒驾',
                                                  waves: '找到车辆，拦停后核查人车', view.stats: '关闭全部随机警情',
                                                  stars: '车辆   ·   已开启', guard: '徒步   ·   已开启',
                                                  mode: '事故   ·   已开启', radio: '交火   ·   已开启'}),
    'callouts_en': view.sample(8, 'CALLOUT_SHOOTOUT', {**sample, view.status: 'Connected',
                                                       view.review: '31 / 39   ·   Shootout · High risk', crime: 'Patrol ambush',
                                                       waves: 'Respond and secure the scene', view.stats: 'Turn all callouts off',
                                                       stars: 'Vehicle   ·   On', guard: 'On foot   ·   On',
                                                       mode: 'Collision   ·   On', radio: 'Shootout   ·   Off'},
                               {slot: 2 for slot in view.language_slots}),
    'history': view.sample(9, 'LOG_BROWSE', {**sample, view.review: '执勤记录', crime: '交通违章',
                                             waves: '处罚放行  ·  +20 XP', view.stats: '裁决 · 通过', guard: '‹  1 / 6  ›'}),
    'history_en': view.sample(9, 'LOG_BROWSE', {**sample, view.status: 'Connected', view.review: 'Duty log',
                                                crime: 'Traffic violation', waves: 'Ticket issued  ·  +20 XP',
                                                view.stats: 'Ruling · Upheld', guard: '‹  1 / 6  ›'},
                              {slot: 2 for slot in view.language_slots}),
    'offline': view.sample(0, 'STARS', {**{k: '—' for k in sample},
                                        view.status: 'PEO 未连接', view.stats: 'PEO 未连接',
                                        radio: '监听调度电台: —'}),
}

if __name__ == '__main__':
    app.main()
