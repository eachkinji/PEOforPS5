"""Radio · one settings screen for the three subtitle channels."""
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'ui'))
from peo_layout import DISPATCH, DispatchUI, LEFT, LP, MID, bind_text, label, panel, rect, stack, ui

colors = DISPATCH._replace(accent='COLOR_THEME_ACCENT_SECONDARY')
view = DispatchUI(HERE, 'Radio', 'APP_ICON_PHONE_SMALL',
                  '设置警方无线电、电台节目和音乐字幕。可单独开关频道、调整语言和字号，预览字幕样式。',
                  colors, first='POLICE')
app = view.app
language = app.int('language', max=2)
police = app.int('police', max=1)
radio = app.int('radio', max=1)
music = app.int('music', max=1)
subtitle = view.review
size = app.text('size')
hold = app.text('hold')
card = app.text('card')
position = app.text('position')
program = app.text('program')
view.language_slots = (language,)
view.english = {
    '字幕频道': 'Channels', '警方无线电': 'Police dispatch', '电台节目': 'Radio shows',
    '音乐': 'Music', '显示设置': 'Display', '字幕语言': 'Language',
    '字幕大小': 'Text size', '警频保留时间': 'Police hold time', '预览字幕': 'Preview subtitles',
    '左上角警情卡': 'Police intel card', '音乐卡位置': 'Music position', '电台字幕位置': 'Radio position',
    '左右调整，设置自动保存': 'Use left / right. Changes save automatically.',
}


def heading(key, text):
    return panel('PAN_Heading' + key, view.labels('TXT_' + key, text,
                 lp=LP(ha=LEFT, va=MID), size=35, color=colors.muted), LP(h=76, m=(60, 10, 40, 0)))


@app.screen
def home():
    h = 80
    return stack('STACK_Radio', [
        panel('PAN_Identity', [
            ui.image('IMG_Identity', app.icon_texture or app.glyph,
                     LP(152, 152, ha=LEFT, va=MID, m=(44, 0, 0, 0))),
            label('TXT_Title', 'Radio', 'WIDGET_HEADER_TEXT', LP(ha=LEFT, m=(230, 41, 20, 0)),
                  size=76, color=colors.ink),
            label('TXT_Status', ' ', lp=LP(560, ha=LEFT, m=(232, 145, 0, 0)),
                  size=40, color=colors.accent, fit=True, binding=bind_text(view.status)),
        ], LP(h=228)),
        heading('Channels', '字幕频道'),
        view.section('Channels', [
            view.option('POLICE', '警方无线电', toggle=police, height=h),
            view.option('RADIO', '电台节目', toggle=radio, height=h),
            view.option('MUSIC', '音乐', toggle=music, height=h, last=True),
        ], height=h),
        heading('Display', '显示设置'),
        view.section('Display', [
            view.option('CARD', '左上角警情卡', value=card, height=h),
            view.option('PROGRAM', '电台字幕位置', value=program, height=h),
            view.option('POSITION', '音乐卡位置', value=position, height=h),
            view.option('SUBTITLE', '字幕语言', value=subtitle, height=h),
            view.option('SIZE', '字幕大小', value=size, height=h),
            view.option('HOLD', '警频保留时间', value=hold, height=h, last=True),
        ], height=h),
        view.section('Preview', [
            view.option('PREVIEW', '预览字幕', last=True, link=True, height=h),
        ], height=h, top=38),
        panel('PAN_Notice', [
            label('TXT_Stats', ' ', lp=LP(720, ha=LEFT, va=MID), color=colors.ink,
                  size=37, fit=True, binding=bind_text(view.stats)),
        ], LP(h=76, m=(60, 25, 30, 0))),
        panel('PAN_Hint', view.labels('TXT_Hint', '左右调整，设置自动保存',
              lp=LP(740, ha=LEFT, va=MID), color=colors.muted, fit=True, size=31),
              LP(h=55, m=(60, 0, 20, 0))),
    ], padding=0)


def example(status, note, selection='POLICE', english=False, channels=(1, 1, 1)):
    return dict(ints={language: 2 if english else 0, police: channels[0], radio: channels[1], music: channels[2]},
                texts={view.status: status, view.stats: note, subtitle: 'Bilingual' if english else '中文',
                       size: 'Medium' if english else '中', hold: '5 s' if english else '5 秒',
                       card: 'Detailed' if english else '详细', position: 'Right' if english else '右侧',
                       program: 'Right' if english else '右侧'},
                focus='ROW_' + selection)


PREVIEW_STATES = {
    'home': example('等待音轨', '已识别 0 条'),
    'police': example('字幕显示中', '已识别 12 条', 'HOLD', channels=(1, 0, 0)),
    'preview': example('字幕预览中', '预览不计入识别次数', 'PREVIEW'),
    'offline': example('PEO 未连接', '连接后应用设置'),
    'home_en': example('Waiting for audio', '0 matches', 'SUBTITLE', english=True),
}

if __name__ == '__main__':
    app.main()
