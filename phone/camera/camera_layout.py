"""Camera launchers. The bodycam keeps launch and lens effects on separate rows."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'ui'))
from peo_layout import (DISPATCH, DispatchUI, FILL, LEFT, LP, MID,
                        bind_text, label, panel, rect, stack, ui)


def camera_app(folder, *, bodycam):
    if bodycam:
        name, title = '执法记录仪', 'Bodycam'
        about = '观看警员、警车和直升机的实时画面。上下切换类别，左右或 L1、R1 切换频道。警员有四种机位，所有画面都可开关滤镜与暗角。'
        palette = DISPATCH._replace(accent='COLOR_THEME_ACCENT_SECONDARY')
        controls = [('↑  /  ↓', '警员 / 警车 / 直升机', 'Officer / car / helicopter'),
                    ('L1  /  R1', '切换频道（也可按 ← / →）', 'Channel (also ← / →)'),
                    ('R', '转动直升机镜头', 'Aim helicopter camera'),
                    ('L2  /  R2', '直升机缩小 / 放大', 'Air zoom out / in'),
                    ('○', '退出观看', 'Stop watching')]
        caption = ('实时观看，不保存录像。', 'Live view only. No video is saved.')
    else:
        name, title = 'FPV 无人机', 'FPV Drone'
        about = '操控第一人称无人机，在周围 100 米内飞行。按圆圈收回。'
        palette = DISPATCH
        controls = [('L', '移动', 'Move'), ('R', '转动视角', 'Look around'),
                    ('R2  /  L2', '上升 / 下降', 'Ascend / descend'),
                    ('○', '收回无人机', 'Recall drone')]
        caption = ('松开摇杆可悬停。', 'Release both sticks to hover.')

    view = DispatchUI(folder, name, 'APP_ICON_CAMERA_SMALL', about, palette, first='APPLY')
    app = view.app
    language = app.int('language', max=2)
    blocked = app.int('blocked', max=1)
    if bodycam:
        mount = app.int('mount', max=3)
        mount_name = app.text('mount')
        effects = app.int('effects', max=1)
    key_height = 82 if bodycam else 108
    view.language_slots = (language,)
    view.english = {name: title, '操作说明': 'Controls', caption[0]: caption[1],
                    '警员机位': 'Officer camera', '左右切换机位': 'Use left / right',
                    '滤镜与暗角': 'Filter and vignette',
                    '观看时的操作': 'While watching',
                    '自由漫游中徒步使用，确认后收起手机。':
                        'On foot in free roam. Confirm, then put the phone away.',
                    **{cn: en for _, cn, en in controls}}

    def key_row(index, key, text):
        return panel('PAN_Key%d' % index, [
            rect('RECT_Key', color='COLOR_GRAY_XDARK', radius=18,
                 lp=LP(214, 66 if bodycam else 72, ha=LEFT, va=MID, m=(28, 0, 0, 0))),
            label('TXT_Button', key, lp=LP(214, ha=LEFT, va=MID, m=(28, 0, 0, 0)),
                  color=palette.accent, size=38, halign='CENTER'),
            *view.labels('TXT_Control%d' % index, text,
                         lp=LP(ha=LEFT, va=MID, m=(278, 0, 28, 0)),
                         size=40, color=palette.ink, fit=True),
        ], LP(h=key_height))

    def mount_selector():
        # Keep the same focused action for adjustment and confirmation.
        bars = []
        for i in range(4):
            x = 304 + 46 * i
            bars.extend([
                rect('RECT_MountTrack%d' % i, color=palette.paper, radius=5,
                     lp=LP(34, 10, ha=LEFT, m=(x, 165, 0, 0))),
                rect('RECT_MountCurrent%d' % i, color=palette.accent, radius=5,
                     lp=LP(34, 10, ha=LEFT, m=(x, 165, 0, 0)),
                     binding=ui.bind_if('Visible', mount, i)),
            ])
        return panel('PAN_Mount', [
            rect('RECT_Mount', color=palette.cell, radius=30),
            *view.labels('TXT_MountTitle', '警员机位', lp=LP(366, ha=LEFT, m=(36, 18, 0, 0)),
                         size=35, color=palette.muted, fit=True),
            *view.labels('TXT_MountHint', '左右切换机位', lp=LP(340, ha=LEFT, m=(404, 18, 0, 0)),
                         size=35, color=palette.muted, fit=True, halign='RIGHT'),
            label('TXT_Prev', '‹', lp=LP(100, ha=LEFT, va=MID, m=(16, 0, 0, 0)),
                  size=92, color=palette.accent, halign='CENTER'),
            label('TXT_Mount', ' ', lp=LP(540, ha='HALIGN_CENTER', va=MID),
                  size=54, halign='CENTER', color=palette.ink, fit=True, binding=bind_text(mount_name)),
            label('TXT_Next', '›', lp=LP(100, ha=LEFT, va=MID, m=(664, 0, 0, 0)),
                  size=92, color=palette.accent, halign='CENTER'),
            *bars,
        ], LP(h=200, m=(42, 0, 42, 22)))

    @app.screen
    def home():
        title_row = panel('PAN_Device', [
            ui.image('IMG_Identity', app.icon_texture or app.glyph,
                     LP(168, 168, ha=LEFT, va=MID, m=(42, 0, 0, 0))),
            *view.labels('TXT_Title', name, 'WIDGET_HEADER_TEXT',
                         LP(ha=LEFT, m=(250, 59, 40, 0)), size=72, color=palette.ink, fit=True),
            label('TXT_Stats', '100 m', lp=LP(ha=LEFT, m=(250, 154, 40, 0)), size=40,
                  color=palette.muted, fit=True, binding=bind_text(view.stats)),
        ], LP(h=252 if bodycam else 272))

        actions = [ui.focusable(), ui.selectable(ui.event('APPLY'))]
        if bodycam:
            actions.append(ui.adjustable(ui.event('MOUNT')))
        action = panel('ROW_APPLY', [
            rect('RECT_Focus', color=palette.ink, radius=34, binding=ui.focus_binding()),
            rect('RECT_Action', color=palette.accent, radius=27, lp=FILL((8, 8, 8, 8))),
            rect('RECT_Blocked', color=palette.muted, radius=27, lp=FILL((8, 8, 8, 8)),
                 binding=ui.bind_if('Visible', blocked, 1)),
            label('TXT_Action', ' ', lp=LP(708, ha='HALIGN_CENTER', va=MID), size=52,
                  halign='CENTER', color=palette.paper, fit=True, binding=bind_text(view.review)),
        ], LP(h=138), actions)

        rows = [key_row(i, key, cn) for i, (key, cn, _) in enumerate(controls)]
        # A separate navigation container for each row avoids the phone
        # skipping the second focusable item in a two-item column.
        settings = []
        if bodycam:
            toggle = view.option('EFFECTS', '滤镜与暗角', toggle=effects, last=True, height=104)
            settings.append(view.section('Effects', [toggle], height=104, top=16))
        return stack('STACK_Camera', [
            title_row,
            panel('PAN_Link', [
                rect('RECT_Link', color=palette.cell, radius=26),
                rect('RECT_Indicator', color=palette.accent, radius=5,
                     lp=LP(9, 46, ha=LEFT, va=MID, m=(34, 0, 0, 0))),
                label('TXT_Status', 'PEO 未连接', lp=LP(ha=LEFT, va=MID, m=(74, 0, 34, 0)),
                      size=40, color=palette.ink, fit=True, binding=bind_text(view.status)),
            ], LP(h=112, m=(42, 0, 42, 22))),
            *([mount_selector()] if bodycam else []),
            stack('NAV_Launch', [action], LP(m=(42, 0, 42, 0)), padding=0, behaviors=[ui.nav(None)]),
            *settings,
            panel('PAN_Hint', view.labels('TXT_LaunchHint', '自由漫游中徒步使用，确认后收起手机。',
                  lp=LP(ha=LEFT, va=MID), size=35, color=palette.muted, fit=True),
                  LP(h=66, m=(52, 6 if bodycam else 20, 52, 0))),
            panel('PAN_Controls', view.labels('TXT_Controls', '观看时的操作' if bodycam else '操作说明',
                  lp=LP(ha=LEFT, va=MID), size=42, color=palette.ink),
                  LP(h=66, m=(52, 4 if bodycam else 54, 0, 8 if bodycam else 12))),
            panel('PAN_Keys', [
                rect('RECT_Keys', color=palette.cell, radius=34),
                stack('STACK_Keys', rows, LP(m=(0, 14, 0, 14)), padding=0),
            ], LP(h=28 + key_height * len(rows), m=(42, 0, 42, 0))),
            panel('PAN_Note', view.labels('TXT_Note', caption[0],
                  lp=LP(ha=LEFT, va=MID), size=35, color=palette.muted, fit=True),
                  LP(h=56 if bodycam else 66, m=(52, 0 if bodycam else 18, 52, 0))),
        ], padding=0)

    def example(status, stats, action, english=False, disabled=False, position=0, effects_on=True):
        values = {view.status: status, view.stats: stats, view.review: action}
        ints = {language: 2 if english else 0, blocked: int(disabled)}
        if bodycam:
            labels = ('Center chest', 'Left chest', 'Left shoulder', 'First person (eyes)') if english else (
                '胸前正中', '左胸部', '左肩部', '第一人称（双眼）')
            values[mount_name] = labels[position]
            ints[mount] = position
            ints[effects] = int(effects_on)
        return {'ints': ints, 'texts': values, 'focus': 'ROW_APPLY' if effects_on else 'ROW_EFFECTS'}

    stats = '100 米内 · 3 名警员' if bodycam else '飞行半径 100 米'
    examples = {
        'home': example('已连接', stats, '确认观看' if bodycam else '确认起飞'),
        'home_en': example('Connected', '3 officers within 100 m' if bodycam else 'Flight radius 100 m',
                           'Watch now' if bodycam else 'Take off', True, position=3),
        'pending': example('请在 12 秒内收起手机启动', stats, '等待收起手机', disabled=True, position=3),
        'offline': example('PEO 未连接', '—', '暂不可用', disabled=True),
    }
    if bodycam:
        for i, key in enumerate(('left_chest', 'left', 'eyes'), start=1):
            examples[key] = example('已连接', stats, '确认观看', position=i)
        examples['effects_off'] = example('已连接', stats, '确认观看', position=3, effects_on=False)
    return app, examples
