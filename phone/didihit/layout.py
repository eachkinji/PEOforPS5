"""PEO • 滴滴打人."""
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'ui'))
from peo_layout import DISPATCH, LEFT, LP, DispatchUI, bind_text, label, stack

view = DispatchUI(HERE, '滴滴打人', 'APP_ICON_CONTACTS_SMALL',
                  '设置帮派与车辆，查看或撤回订单。在 AI爽窥 对准目标，按住 R1 分析后按方块键进滴滴子级（打人、绑架、占点）。',
                  DISPATCH, first='SIZE')
app = view.app
enabled = app.int('enabled', max=1)
air = app.int('air', max=1)
size, waves, weapon, vehicle = [app.text(n) for n in ('size', 'waves', 'weapon', 'vehicle')]
loadout, allocation = app.text('loadout'), app.text('allocation')
# Page-local aliases mirror draw_page_labels(). Confirmation page writes TXT_REVIEW right before switching.
faction, style, hold_radius = size, view.stats, view.review


@app.screen
def home():
    return view.home('滴滴打人',
                     view.home_row('SIZE', '每波人数: —', adjust=True, dynamic=size),
                     None,
                     view.home_row('CANCEL', '撤回队伍', arrow=True),
                     view.home_row('OPTIONS', '队伍设置', arrow=True),
                     hint='长按↑开 AI爽窥，按住 R1 后方块键进滴滴子级（打人/绑架/占点）')


@app.page(1)
def settings():
    option = view.option
    row_h = 98
    return stack('STACK_Settings', [
        view.header('队伍设置'),
        view.caption('Party', '队伍与装备'),
        view.section('Party', [
            option('ENABLE', '启用帮派支援', toggle=enabled, height=row_h),
            option('WAVES', '最多增援', value=waves, height=row_h),
            option('HOLD_RADIUS', '占点范围', value=hold_radius, height=row_h),
            option('WEAPON', '队伍预设', value=weapon, height=row_h, last=True),
        ], row_h),
        label('TXT_Loadout', ' ', lp=LP(768, ha=LEFT, m=(60, 24, 36, 0)), size=34,
              color=DISPATCH.accent, fit=True, binding=bind_text(loadout)),
        label('TXT_Allocation', ' ', lp=LP(768, ha=LEFT, m=(60, 10, 36, 20)), size=31,
              color=DISPATCH.muted, fit=True, binding=bind_text(allocation)),
        view.caption('FactionHeader', '帮派与车辆'),
        view.section('Faction', [
            option('FACTION', '选择帮派', value=faction, height=row_h),
            option('VEHICLE', '车辆偏好', value=vehicle, height=row_h),
            option('AIR', '直升机火力支援（实验）', toggle=air, height=row_h, last=True),
        ], row_h),
        label('TXT_Style', ' ', lp=LP(768, ha=LEFT, m=(60, 24, 36, 0)), size=34,
              color=DISPATCH.accent, fit=True, binding=bind_text(style)),
        label('TXT_AirRule', '直升机仅限加迪亚兄弟或黑蛾帮，车辆选「帮派默认」。',
              lp=LP(768, ha=LEFT, m=(60, 10, 36, 20)), size=31, color=DISPATCH.muted, fit=True),
        view.section('Back', [
            option('BACK', '返回滴滴打人', link=True, last=True, height=row_h),
        ], row_h, top=36),
    ], padding=0)


@app.page(2)
def check_order():
    return view.confirmation('撤回队伍', height=310)


sample = {view.status: '已连接', view.stats: '待命 · 随机帮派 · 增援 5 轮',
          size: '每波人数: 3 人', waves: '5 轮', weapon: '帮派默认武装', vehicle: '帮派默认',
          loadout: '机枪、榴弹发射器、机枪、步枪', allocation: '每波 3 人，按顺序配发前 3 件。注意误伤。',
          view.review: '撤回当前订单~n~将结束本次呼叫，~n~撤回本单的成员和车辆。'}


def order_sample(text):
    return view.sample(0, 'CANCEL', {**sample, view.stats: text}, {enabled: 1})


def settings_sample(name, detail, air_support):
    values = {**sample, waves: '5 轮', hold_radius: '20 米', faction: name, style: detail}
    if name == '随机帮派':
        values[loadout] = '接单后按抽中的帮派配装'
        values[allocation] = '每波 3 人，抽中黑蛾帮会配榴弹，注意误伤。'
    return view.sample(1, 'FACTION', values, {enabled: 1, air: air_support})


PREVIEW_STATES = {
    'home': view.sample(0, 'SIZE', sample, {enabled: 1}),
    'assembling': order_sample('正在集结 · 第 1 波 · 1 人 · 黑蛾帮'),
    'active': order_sample('正在赶往 · 第 1 波 · 3 人 · 黑蛾帮'),
    'combat': order_sample('正在交火 · 第 1 波 · 3 人 · 黑蛾帮'),
    'transport': order_sample('押送途中 · 第 1 波 · 3 人 · 黑蛾帮'),
    'resolved': order_sample('目标已解决 · 第 1 波 · 2 人 · 黑蛾帮'),
    'leaving': order_sample('正在撤离 · 第 1 波 · 2 人 · 黑蛾帮'),
    'support': order_sample('撤离支援 · 第 2 波 · 4 人 · 黑蛾帮'),
    'done': view.sample(0, 'SIZE', {**sample, view.stats: '订单完成'}, {enabled: 1}),
    'settings': settings_sample('黑蛾帮', '重装车队 · 100 护甲 · 基础掩护 24 秒', 1),
    'random': settings_sample('随机帮派', '接单时抽签，增援沿用同一帮派', 0),
    'recall': view.sample(2, 'ABORT', sample, {enabled: 1}),
    'offline': view.sample(0, 'SIZE', {**{k: '—' for k in sample}, size: '每波人数: —',
                                      view.status: 'PEO 未连接', view.stats: 'PEO 未连接'}, {enabled: 0}),
}

if __name__ == '__main__':
    app.main()
