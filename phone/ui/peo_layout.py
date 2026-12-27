"""FruitBasket profile, home, settings and confirmation pages."""
import copy
import json
import os
import re
from pathlib import Path
import sys
from typing import NamedTuple

if 'FRUITBASKET_DIR' in os.environ:
    sys.path.insert(0, str(Path(os.environ['FRUITBASKET_DIR']) / 'sdk' / 'layout'))

from phonekit import App, ui
from phonekit.ui import LP, FILL, bind_text, label, rect, panel, stack

LEFT, RIGHT, MID = 'HALIGN_LEFT', 'HALIGN_RIGHT', 'VALIGN_CENTER'


MAKEFILE = Path(__file__).resolve().parents[2] / 'Makefile'
VERSION = os.environ.get('PEO_VERSION') or re.search(
    r'^PEO_VERSION\s+\?= (\S+)', MAKEFILE.read_text('utf-8'), re.M)[1]


class Palette(NamedTuple):
    paper: str
    cell: str
    ink: str
    muted: str
    accent: str
    divider: str


POLICE = Palette('COLOR_BACKGROUND_LIGHT', 'COLOR_PURE_WHITE', 'COLOR_TEXT_DARK_EMPHASIS_HIGH',
                 'COLOR_GRAY_MID', 'COLOR_PHONE_OS_BLUE', 'COLOR_GRAY_LIGHT')
DISPATCH = Palette('COLOR_BACKGROUND_XDARK', 'COLOR_BACKGROUND_DARK', 'COLOR_TEXT_LIGHT_EMPHASIS_HIGH',
                   'COLOR_TEXT_LIGHT_EMPHASIS_MEDIUM', 'COLOR_VALUE_WARNING', 'COLOR_GRAY_XDARK')


class PeoApp(App):
    def _app_json(self, path):
        # FruitBasket v0.3.7's Installed list expects literal UTF-8.
        super()._app_json(path)
        target = Path(path)
        data = json.loads(target.read_text(encoding="utf-8"))
        target.write_text(json.dumps(data, ensure_ascii=False, indent=1), encoding="utf-8")


class DispatchUI:
    def __init__(self, folder, name, glyph, description, palette, first, *, parents=None, tab_hotkey=False):
        self.colors = palette
        self.english = {}
        self.language_slots = ()
        self.language_index = 0
        self.app = app = PeoApp(
            author='eachkinji', name=name, slug=folder.name, glyph=glyph,
            version=VERSION.lstrip('v'), game='01.002.001', description=description,
            icon=str(folder / 'icon.png'), icon_corner=0.0, header=False,
            background=palette.paper, header_bg=palette.paper, title=' ',
            focus_first=['ROW_' + first], tab_keys=True, tab_hotkey=tab_hotkey, parents=parents)
        ui.HOST_NEEDS['screen visibility'] = '0.2.4'
        self.status = app.text('status')
        self.stats = app.text('stats')
        self.review = app.text('review')

    def labels(self, name, text, *args, **options):
        """Reuse the same layout and focus row for both phone languages."""
        if text not in self.english or options.get('binding') is not None:
            return [label(name, text, *args, **options)]
        # The engine permits at most 32 bindings per model value. Spread
        # the language bit over three toggle slots, including INT(0).
        slot = self.language_slots[self.language_index % len(self.language_slots)]
        self.language_index += 1
        output = []
        for suffix, value, comparison in [('', text, 'LESS'), ('_EN', self.english[text], 'GREATER_EQUAL')]:
            config = copy.deepcopy(options)
            config['binding'] = ui.bind_if('Visible', slot, 2, comparison)
            output.append(label(name + suffix, value, *copy.deepcopy(args), **config))
        return output

    def header(self, title):
        return panel('PAN_Title', [
            *self.labels('TXT_PageName', title, 'WIDGET_HEADER_TEXT',
                  LP(ha=LEFT, va=MID, m=(54, 20, 0, 0)), color=self.colors.ink, size=58),
            label('TXT_Feedback', ' ', lp=LP(430, ha=RIGHT, va=MID, m=(0, 20, 54, 0)),
                  size=32, color=self.colors.muted, halign='RIGHT', fit=True, binding=bind_text(self.status)),
        ], LP(h=115))

    def profile(self, title):
        c = self.colors
        return panel('ROW_SETTINGS', [
            rect('RECT_Profile', color=c.cell),
            rect('RECT_ProfileRule', color=c.divider, alpha=60, lp=LP(h=3, va='VALIGN_BOTTOM')),
            rect('RECT_Focus', color=c.accent, radius=88, binding=ui.focus_binding(),
                 lp=LP(174, 174, ha=LEFT, va=MID, m=(44, 0, 0, 0))),
            rect('RECT_Inset', color=c.cell, radius=82, binding=ui.focus_binding(),
                 lp=LP(164, 164, ha=LEFT, va=MID, m=(49, 0, 0, 0))),
            ui.image('IMG_Identity', self.app.icon_texture or self.app.glyph,
                     LP(154, 154, ha=LEFT, va=MID, m=(54, 0, 0, 0))),
            *self.labels('TXT_ProfileName', title, 'WIDGET_HEADER_TEXT',
                  LP(ha=LEFT, m=(244, 59, 42, 0)), size=72, color=c.ink, fit=True),
            label('TXT_Stats', 'PEO 未连接', lp=LP(578, ha=LEFT, m=(244, 150, 0, 0)),
                  color=c.muted, size=43, fit=True, binding=bind_text(self.stats)),
        ], LP(h=248), [ui.focusable(), ui.selectable(ui.event('SETTINGS'))])

    def interactive(self, key, children, height, adjust=False, select=None):
        actions = [ui.focusable(), ui.selectable(ui.event(select or key))]
        enabled = None
        if adjust:
            # A hidden row can still receive Left/Right unless explicitly disabled.
            actions.append(ui.adjustable(ui.event(key)))
            enabled = ui.bind_if('BehaviorSet.Behaviors.adjust.Enabled',
                                 ui.FPAGE(), self.app.page_index(self.app.current_page))
        return panel('ROW_' + key, children, LP(h=height), actions, enabled)

    def home_row(self, key, text, *, adjust=False, arrow=False, dynamic=None, shortcut=None):
        c = self.colors
        children = [
            rect('RECT_Focus', color=c.accent, radius=24, binding=ui.focus_binding()),
            rect('RECT_Inset', color=c.cell, radius=17, lp=FILL((6, 6, 6, 6))),
            *self.labels('TXT_Key', text, lp=LP(ha=LEFT, va=MID, m=(44, 0, 224 if shortcut else 104, 0)),
                  size=50, fit=True, color=c.ink, binding=bind_text(dynamic) if dynamic else None),
        ]
        if shortcut:
            children.append(label('TXT_Shortcut', shortcut, lp=LP(120, ha=RIGHT, va=MID, m=(0, 0, 100, 0)),
                                  size=40, fit=True, halign='RIGHT', color=c.accent))
        if arrow:
            children.append(label('TXT_Chevron', '›', lp=LP(68, ha=RIGHT, va=MID, m=(0, 0, 24, 6)),
                                  size=96, halign='CENTER', color=c.accent))
        return self.interactive(key, children, 114, adjust=adjust)

    def home(self, title, first, call, cancel, last, *, links=(), options=None, hint=None):
        # The avatar is a shortcut. Focus starts on the first menu item.
        def group(name, rows, top):
            # FruitBasket skips the second focusable panel of a pair in one
            # nav column. Each interactive row keeps its own nav wrapper.
            rows = [stack('NAV_%s%d' % (name, i), [row], LP(), padding=0, behaviors=[ui.nav(None)])
                    for i, row in enumerate(rows)]
            return stack('GRP_' + name, rows, LP(m=(42, top, 42, 0)), padding=20)

        report_rows = [first, call] if call is not None else [first]
        groups = [
            stack('GRP_Profile', [self.profile(title)], LP(), padding=0, behaviors=[ui.nav(None)]),
            group('Report', report_rows, 54),
            group('Manage', [cancel, last, *links], 72 if options is not None else 104),
        ]
        if options is not None:
            groups.append(stack('GRP_Options', [options], LP(m=(42, 72, 42, 0)),
                                padding=0, behaviors=[ui.nav(None)]))
        if hint is not None:
            groups.extend(self.labels('TXT_WainkHint', hint, lp=LP(768, ha=LEFT, m=(56, 36, 40, 0)),
                                size=32, color=self.colors.muted, fit=True))
        return stack('STACK_Dispatch', groups, padding=0)

    def option(self, key, title, value=None, toggle=None, select=None, last=False, link=False, height=88):
        c = self.colors
        children = []
        if not last:
            children.append(rect('RECT_Rule', color=c.paper,
                                 lp=LP(h=3, va='VALIGN_BOTTOM', m=(34, 0, 20, 0))))
        children += [
            rect('RECT_Focus', color=c.accent, style='WIDGET_FOCUS_ADORNMENT', radius=34,
                 binding=ui.focus_binding()),
            rect('RECT_Inset', color=c.cell, radius=27, lp=FILL((7, 7, 7, 7)),
                 binding=ui.focus_binding()),
            *self.labels('TXT_Key', title, lp=LP(ha=LEFT, va=MID, m=(34, 0, 0, 0)),
                  color=c.accent if link else c.ink, size=39),
        ]
        if value is not None:
            children.append(label('TXT_Value', ' ', lp=LP(404, ha=RIGHT, va=MID, m=(0, 0, 34, 0)),
                                  size=34, fit=True, halign='RIGHT', color=c.muted, binding=bind_text(value)))
        if toggle is not None:
            enabled = {1: 100, 3: 100} if toggle in self.language_slots else {1: 100}
            children.append(ui.switch(key, lambda: ui.bind_alpha(toggle, enabled, default=0),
                                      LP(90, 52, ha=RIGHT, va=MID, m=(0, 0, 34, 0)),
                                      on_color=c.accent, w=90, h=52))
        return self.interactive(key, children, height, value is not None or toggle is not None, select)

    def section(self, name, rows, height=88, top=0):
        return panel('PAN_' + name, [
            rect('RECT_Card', color=self.colors.cell, radius=38),
            stack('GRP_' + name, rows, LP(), padding=0, behaviors=[ui.nav(None)]),
        ], LP(h=height * len(rows), m=(40, top, 40, 0)))

    def caption(self, key, title):
        lines = self.labels('TXT_' + key, title, lp=LP(ha=LEFT, m=(60, 16, 36, 10)),
                            size=31, color=self.colors.muted)
        return lines[0] if len(lines) == 1 else panel('PAN_' + key + 'Title', lines, LP())

    def review_card(self, height):
        return panel('PAN_Review', [
            rect('RECT_Card', color=self.colors.cell, radius=38),
            label('TXT_Review', ' ', lp=LP(ha=LEFT, va=MID, m=(40, 0, 40, 0)), size=44,
                  color=self.colors.ink, wrap=True, rich=True, binding=bind_text(self.review)),
        ], LP(h=height, m=(40, 44, 40, 24)))

    def confirmation(self, title, height=260):
        return stack('STACK_Confirm', [
            self.header(title),
            self.review_card(height),
            # Return is the first focus target, so repeated Cross cannot place an order.
            self.section('Abort', [self.option('ABORT', '返回修改', last=True, height=122)], 122, top=20),
            self.section('Apply', [self.option('APPLY', '确认执行', last=True, link=True, height=122)], 122, top=20),
            self.caption('Expiry', '请在 15 秒内确认，返回或收起手机会取消。'),
        ], padding=0)

    def sample(self, page, focus, values, switches=None):
        # An unbound language bit makes the offline renderer draw both labels.
        language = {slot: 0 for slot in self.language_slots}
        return {
            'ints': {ui.PAGE(): page, ui.PAGE2(): page, ui.FPAGE(): page, **language, **(switches or {})},
            'texts': values, 'focus': 'ROW_%s_P%d' % (focus, page),
        }
