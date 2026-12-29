"""Export a local illustrated viewer from the SDK's rendered screen.rbf layouts."""
import base64
import html
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
FB = Path(os.environ["FRUITBASKET_DIR"]).resolve()
os.environ.update(FRUITBASKET_DIR=str(FB), PYTHONUTF8="1")
APPS = {"vcpd911": "VCPD", "didihit": "滴滴打人", "peobodycam": "执法记录仪",
        "peofpv": "FPV 无人机", "peoradio": "Radio"}
CAMERA_STATES = {"home": "主页", "pending": "等待收起手机", "offline": "离线", "home_en": "English"}
TABS = {
    "peoradio": {"home": "主页", "police": "仅警频", "preview": "字幕预览", "offline": "离线", "home_en": "English"},
    "peofpv": CAMERA_STATES,
    "peobodycam": {"home": "胸前正中", "left_chest": "左胸部", "left": "左肩部", "eyes": "第一人称（双眼）",
                   "effects_off": "关闭滤镜与暗角",
                   "pending": "等待收起手机", "offline": "离线", "home_en": "English"},
    "vcpd911": {"home": "主页", "reference": "四星示例", "active": "有警情",
                "station": "警局签到", "setup": "执法单位与制服", "duty": "派单", "cases": "警情处置", "checks": "盘查与处置", "callouts": "随机警情",
                "unit": "警车与搭档", "equip": "警局领装", "buy": "购置装备", "report": "执勤报告",
                "history": "案情记录", "confirm": "结束执勤",
                "setup_en": "Shift setup", "duty_en": "Police duty", "cases_en": "Cases", "checks_en": "Checks", "callouts_en": "Callouts",
                "unit_en": "Unit", "equip_en": "Equipment", "buy_en": "Purchase",
                "report_en": "Report", "history_en": "History",
                "settings": "警务设置", "offline": "离线"},
    "didihit": {"home": "主页", "settings": "指定帮派", "random": "随机帮派",
                "recall": "撤回确认", "offline": "离线", "assembling": "集结",
                "active": "赶往", "combat": "交火", "transport": "押送", "resolved": "目标已解决",
                "leaving": "撤离", "support": "撤离支援", "done": "完成"},
}


def render(name, state):
    path = ROOT / "phone" / name
    target = path / "build/preview" / (state + ".html")
    target.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, FB / "sdk/tools/render.py", ".", "--rbf", "build/rbf/screen.rbf",
                    "--state", state, "--out", target, "--no-png"], cwd=path, check=True)
    page = target.read_text("utf-8")
    css = page.split("<style>", 1)[1].split("</style>", 1)[0]
    screen = page.split('<div id="screen">', 1)[1].split('</div><div class="btm">', 1)[0]
    # The SDK preview has no access to the in-game gallery service.
    screen = screen.replace('<span>IMG_Identity</span>', '<div class="identity"></div>')
    return css, screen.replace("~n~", "<br>")


def main():
    cards = []
    for app, name in APPS.items():
        buttons, content = [], []
        for state, title in TABS[app].items():
            css, screen = render(app, state)
            buttons.append(f'<button aria-pressed="{str(state == "home").lower()}" data-view="{state}">{title}</button>')
            content.append(f'<div class="screen" data-view="{state}" {"" if state == "home" else "hidden"}>{screen}</div>')
        # Embed the original artwork once per app, shared by all of its preview states.
        icon = base64.b64encode((ROOT / "phone" / app / "icon.png").read_bytes()).decode()
        cards.append(f'<section style="--badge:url(data:image/png;base64,{icon})">'
                     f'<h2>{html.escape(name)}</h2><nav>{"".join(buttons)}</nav>'
                     f'<div class="frame"><div class="surface">{"".join(content)}</div></div></section>')
    widgets = css[css.index(".el{"):css.index(".ph{")]
    version = json.loads((ROOT / "phone/vcpd911/build/app.json").read_text(encoding="utf-8"))["version"]
    page = """<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1"><title>PEOforPS5 · 手机应用预览</title>
<style>""" + widgets + """
*{box-sizing:border-box}body{margin:0;background:#0c111b;color:#f6f8fe;font:15px/1.5 system-ui,'Microsoft YaHei',sans-serif}
main{max-width:932px;margin:auto;padding:28px 16px 40px}h1{margin:0;font-size:25px;letter-spacing:.5px}
p{color:#a5b5ca;margin:8px 0 24px}h2{font-size:18px;margin:0 0 12px}section{--accent:#80d2ff}
section:nth-child(2){--accent:#7be1cf}section:nth-child(4){--accent:#ffbf71}.apps{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:32px}
nav{display:flex;flex-wrap:wrap;gap:5px;margin-bottom:16px}button{background:#1a2434;border:0;border-radius:7px;font:inherit;font-size:14px;color:#c2cddd;padding:7px 8px;cursor:pointer}
button[aria-pressed=true]{background:var(--accent);color:#101b2b;font-weight:650}
.apps>section{display:flex;flex-direction:column}
.frame{margin-top:auto;width:100%;aspect-ratio:9/16;border-radius:24px;overflow:hidden;outline:2px solid #394454;position:relative;background:#101114}
.surface,.screen{position:absolute;width:864px;height:1536px;inset:0;transform-origin:0 0}
.t-UIText{font-family:'Microsoft YaHei','PingFang SC',sans-serif!important}
[data-name=TXT_Review]{top:50%!important;transform:translateY(-50%);height:auto!important}
.ph{background:transparent}.identity{width:100%;height:100%;background:var(--badge) center/contain no-repeat}
@media(max-width:720px){main{max-width:462px}.apps{grid-template-columns:1fr}}
</style><main><h1>PEOforPS5 · 手机应用　v""" + version + """</h1>
<p>从 FruitBasket 布局生成的离线预览。点击标签切换示例状态，数值为演示数据，未连接游戏。</p>
<div class="apps">""" + "".join(cards) + """</div></main>
<script>
for(const section of document.querySelectorAll('section')){
 const f=section.querySelector('.frame'), s=section.querySelector('.surface');
 const scale=()=>s.style.transform='scale('+f.getBoundingClientRect().width/864+')';
 new ResizeObserver(scale).observe(f);scale();
 for(const b of section.querySelectorAll('button')) b.onclick=()=>{
    for(const c of section.querySelectorAll('button')) c.setAttribute('aria-pressed',c===b);
    for(const p of section.querySelectorAll('.screen')) p.hidden=p.dataset.view!==b.dataset.view;
 };
}
</script></html>"""
    target = ROOT / "build" / f"PEO_v{version}_preview.html"
    target.parent.mkdir(exist_ok=True)
    target.write_text(page, encoding="utf-8")
    print(target)


if __name__ == "__main__":
    main()
