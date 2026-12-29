"""Test all SDK event loops and the complete offline command path. No console required."""
from pathlib import Path
import argparse
import io
import json
import os
import re
import shlex
import subprocess
import sys
import tempfile
import zipfile

if __package__:
    from .build_cross import VERSION
    from .phone_bundle import APPS as PACKAGES, verify_bundle
else:
    from build_cross import VERSION
    from phone_bundle import APPS as PACKAGES, verify_bundle

ROOT = Path(__file__).resolve().parents[1]
FB = Path(os.environ.get("FRUITBASKET_DIR", ROOT.parent / "FruitBasket")).resolve()
SDK = FB / "sdk"
APPS = [name for name, _ in PACKAGES]


def check_home(slug, first, last, labels, colors):
    folder = ROOT / "phone" / slug
    screen = (folder / "build/rbf/screen.rbf").read_bytes()
    program = (folder / "build" / (slug + ".elf")).read_bytes()
    if not screen or screen not in program:
        raise ValueError(f"{slug} preview layout differs from the embedded screen")
    home = re.split(rb"GRP_\w+_P1(?![0-9])", screen, maxsplit=1)[0]
    markers = re.findall(rb"GRP_(?:Report|Manage|Options)_P0|NAV_(?:Report|Manage)\d+_P0|ROW_[A-Z_]+_P0|"
                         rb"TXT_Chevron|TXT_Shortcut|RECT_Icon|TXT_PageName_P0", home)
    expected = [b"ROW_SETTINGS_P0", b"NAV_Report0_P0", b"ROW_" + first + b"_P0"]
    if slug == "vcpd911":
        expected += [b"NAV_Report1_P0", b"ROW_CALL_P0"]
    expected += [b"NAV_Manage0_P0", b"ROW_CANCEL_P0", b"TXT_Chevron", b"NAV_Manage1_P0",
                 b"ROW_" + last + b"_P0", b"TXT_Chevron"]
    if slug == "vcpd911":
        expected += [b"NAV_Manage2_P0", b"ROW_DUTY_P0", b"TXT_Chevron", b"GRP_Options_P0",
                     b"ROW_OPTIONS_P0", b"TXT_Shortcut", b"TXT_Chevron"]
    if markers != expected:
        raise ValueError(f"{slug}: unexpected home navigation or row order {markers}")
    for label in ["IMG_Identity", "TXT_Stats", "TXT_WainkHint", *labels, *colors]:
        if label.encode() not in screen:
            raise ValueError(f"missing {slug} screen element {label}")
    confirmation = [b"ABORT", b"DUTY_RELIEVE", b"APPLY"] if slug == "vcpd911" else [b"ABORT", b"APPLY"]
    if re.findall(rb"ROW_([A-Z_]+)_P2", screen) != confirmation:
        raise ValueError(f"{slug}: confirmation must start with Return")
    duty = {
        3: b"DUTY_CASES DUTY_ACCEPT DUTY_DECLINE DUTY_INSPECT DUTY_PIN DUTY_ROLE DUTY_SETUP DUTY_SET DUTY_UNIT DUTY_REPORT DUTY_CALLOUTS DUTY_BACK",
        4: b"DUTY_BROWSE DUTY_FOCUS DUTY_BACKUP DUTY_LEAVE DUTY_STOP DUTY_CHECKS DUTY_SURRENDER DUTY_CUFF DUTY_ESCORT DUTY_HANDOVER CASES_BACK",
        5: b"UNIT_BACK DUTY_GARAGE DUTY_PARTNER DUTY_EQUIP DUTY_BUY",
        6: b"DUTY_HISTORY REPORT_BACK",
        7: b"DUTY_ID DUTY_LICENSE DUTY_PLATE DUTY_BREATH DUTY_DRUG DUTY_SEARCH DUTY_TICKET DUTY_WARN DUTY_RELEASE CHECKS_BACK",
        8: b"CALLOUT_BROWSE CALLOUT_SWITCH CALLOUT_VEHICLE CALLOUT_FOOT CALLOUT_CRASH CALLOUT_SHOOTOUT CALLOUT_BACK",
        9: b"LOG_BROWSE LOG_BACK",
        10: b"EQUIP_BACK EQUIP_APPLY",
        11: b"DUTY_AGENCY DUTY_UNIFORM SETUP_BACK",
    }
    for page, expected_rows in duty.items():
        rows = re.findall(rb"ROW_([A-Z_]+)_P%d" % page, screen)
        if rows != (expected_rows.split() if slug == "vcpd911" else []):
            raise ValueError(f"{slug}: unexpected duty or legacy camera actions on P{page}: {rows}")
    for obsolete in ("最近的路人", "L2 报假警", "单人 · 选取最靠近画面中心的人", "右摇杆瞄准"):
        if obsolete.encode() in program:
            raise ValueError(f"{slug}: obsolete targeting instructions in app: {obsolete}")
    return screen


def check_phone_layouts():
    vcpd = check_home("vcpd911", b"STARS", b"RADIO",
                      ["VCPD警务平台", "切换警情等级", "上报警情", "AI爽窥举报（假警）",
                       "撤回上报", "监听调度电台: 自动", "长按↑开 AI爽窥，按住 R1 分析后按叉键举报",
                       "警员执勤", "浏览警情", "接案或切换主案", "请求支援", "退出关注",
                       "随机警情", "Callouts", "TXT_CalloutStatus", "盘查眼前人车", "案情记录",
                       "Police duty", "Browse cases", "Take or switch case", "Request backup", "Leave case",
                       "接受派单", "拒绝派单", "盘查与处置", "移交嫌疑人", "执勤报告", "警车与搭档",
                       "Accept call", "Decline call", "Check ID", "Hand over suspect", "Duty funds",
                       "开具罚单", "警告并放行", "先移交再下班", "Hand over and end shift",
                       "警局领装", "取消，返回警车与搭档", "执勤余额", "GRP_EquipConfirm",
                       "执法单位与制服", "Agency & uniform", "TXT_SetupHelp", "TXT_UniformOptions"],
                      ["COLOR_BACKGROUND_LIGHT", "COLOR_PHONE_OS_BLUE"])
    options = vcpd.split(b"ROW_OPTIONS_P0", 1)[1].split(b"TXT_Chevron", 1)[0]
    if "警务设置".encode() not in options or b"R1" not in options:
        raise ValueError("VCPD: missing visible settings title or R1 hint on the home row")
    # Injecting PHONE_EV_TAB_R1 in the desktop runner bypasses the game's
    # input behavior. Verify that the actual embedded screen emits tab events.
    if any(vcpd.count(key) != 1 for key in (b"uiScreenTabControlBehavior", b"PAGE_TAB",
                                            b"BehaviorSet.Behaviors.tabctl.TabCount")):
        raise ValueError("VCPD: missing or duplicate controller tab behavior")
    header = (ROOT / "phone/vcpd911/build/app_gen.h").read_text("utf-8")
    if "#define APP_TABS 2" not in header or "#define APP_TAB_KEYS 1" not in header:
        raise ValueError("VCPD: L1/R1 must reach the app for its two main pages")
    if re.findall(rb"ROW_([A-Z_]+)_P1(?![0-9])", vcpd) != [b"CRIME", b"WAVES", b"MODE", b"FAKE", b"REPORT",
            b"AI", b"HIDEOUT", b"PURSUIT", b"ARREST", b"GUARD", b"BACK"]:
        raise ValueError("VCPD: incomplete or misordered police settings")
    if b"ROW_TEST_" in vcpd or b"RANDOM_MODE" in vcpd:
        raise ValueError("VCPD: retired actions are still present")
    guide = vcpd.partition(b"GRP_Guide_P8")[2].partition(b"ROW_CALLOUT_BROWSE_P8")[0]
    if guide.count(b"CALLOUT_BROWSE") != 2 or any(key not in guide for key in (
            b"IB_SELECT", b"IB_ADJUST", b"BehaviorSet.Behaviors.adjust.Enabled")):
        raise ValueError("VCPD: callout guide needs Select and page-scoped Left/Right")
    for name, event in ((b"Agency", b"DUTY_AGENCY"), (b"Uniform", b"DUTY_UNIFORM")):
        row = vcpd.partition(b"GRP_" + name + b"_P11")[2].partition(b"ROW_" + event + b"_P11")[0]
        if row.count(event) != 2 or any(key not in row for key in (
                b"IB_SELECT", b"IB_ADJUST", b"BehaviorSet.Behaviors.adjust.Enabled")):
            raise ValueError(f"VCPD: {event} requires independent Select and page-scoped Left/Right")
    original = next((ROOT / "Original").rglob("callVCPD_icon.png"), None)
    if original and original.read_bytes() != (ROOT / "phone/vcpd911/icon.png").read_bytes():
        raise ValueError("VCPD icon does not match the supplied original badge")
    print("PASS VCPD embedded UI, callouts, checks, records, duty and all 11 settings rows" +
          (", original PNG byte match" if original else ""), flush=True)

    gang = check_home("didihit", b"SIZE", b"OPTIONS",
                      ["滴滴打人", "每波人数", "撤回队伍", "队伍设置", "启用帮派支援",
                       "占点范围", "队伍预设", "选择帮派", "车辆偏好", "直升机火力支援（实验）",
                       "长按↑开 AI爽窥，按住 R1 后方块键进滴滴子级（打人/绑架/占点）",
                       "直升机仅限加迪亚兄弟或黑蛾帮，车辆选「帮派默认」",
                       "TXT_Style", "TXT_Loadout", "TXT_Allocation"],
                      ["COLOR_BACKGROUND_XDARK", "COLOR_BACKGROUND_DARK", "COLOR_VALUE_WARNING"])
    if any(key in gang for key in (b"TXT_AirRisk", b"TXT_Target", b"TXT_Shortcut", b"ROW_CALL_P0")):
        raise ValueError("didihit settings contain obsolete permanent help text or camera row")
    if re.findall(rb"ROW_([A-Z_]+)_P1", gang) != [b"ENABLE", b"WAVES", b"HOLD_RADIUS", b"WEAPON", b"FACTION", b"VEHICLE", b"AIR", b"BACK"]:
        raise ValueError("didihit: incomplete or misordered dispatch settings")
    print("PASS didihit embedded dark UI, three home rows, WAiNK hint, settings and recall", flush=True)


    for slug, hint in (("peofpv", "收回无人机"), ("peobodycam", "退出观看")):
        folder = ROOT / "phone" / slug / "build"
        rbf = (folder / "rbf/screen.rbf").read_bytes()
        if not rbf or rbf not in (folder / (slug + ".elf")).read_bytes():
            raise ValueError(f"{slug}: preview and embedded UI differ")
        body = slug == "peobodycam"
        if any((key in rbf) != body for key in (b"TXT_Mount", b"IB_ADJUST", b"RECT_EFFECTSKnobOn",
                                               b"RECT_EFFECTSKnobOff", "滤镜与暗角".encode(), b"Filter and vignette")):
            raise ValueError(f"{slug}: invalid mount or lens effects controls")
        if body:
            for hint_text in ("警员机位", "警员 / 警车 / 直升机", "切换频道", "转动直升机镜头", "直升机缩小 / 放大",
                              "Officer / car / helicopter", "Aim helicopter camera", "Air zoom out / in",
                              "↑  /  ↓", "L1  /  R1", "L2  /  R2"):
                if hint_text.encode() not in rbf:
                    raise ValueError(f"peobodycam: missing control hint {hint_text!r}")
            launch, effects = rbf.split(b"GRP_Effects", 1)
            if b"IB_ADJUST" not in launch or b"IB_SELECT" not in launch or any(
                    token not in effects for token in (b"IB_ADJUST", b"IB_SELECT", b"BehaviorSet.Behaviors.adjust.Enabled")):
                raise ValueError("peobodycam: launch and effects need separate select and adjust events")
        help_title = "观看时的操作" if body else "操作说明"
        expected_rows = [b"ROW_APPLY", b"ROW_EFFECTS"] if body else [b"ROW_APPLY"]
        if re.findall(rb"ROW_[A-Z_]+", rbf) != expected_rows or any(
                key.encode() not in rbf for key in (hint, help_title, "IB_SELECT", "TXT_LaunchHint_EN", "TXT_Status", "IMG_Identity")):
            raise ValueError(f"{slug}: missing launch control, status, icon or help")
        print(f"PASS {slug} embedded launcher layout and controls", flush=True)

    check_radio_layout()


def check_radio_layout():
    folder = ROOT / "phone/peoradio/build"
    screen = (folder / "rbf/screen.rbf").read_bytes()
    program = (folder / "peoradio.elf").read_bytes()
    rows = [b"ROW_" + key for key in b"POLICE RADIO MUSIC CARD PROGRAM POSITION SUBTITLE SIZE HOLD PREVIEW".split()]
    if not screen or screen not in program or re.findall(rb"ROW_[A-Z_]+", screen) != rows:
        raise ValueError("peoradio: embedded settings screen is stale or incomplete")
    if any(label.encode("utf-8") not in screen for label in
           ("警方无线电", "电台节目", "音乐", "左上角警情卡", "Police intel card", "字幕语言", "字幕大小", "警频保留时间", "预览字幕",
            "Police dispatch", "Radio shows", "Music", "Language", "Text size", "Police hold time",
            "音乐卡位置", "Music position", "电台字幕位置", "Radio position",
            "Preview subtitles", "TXT_Status", "TXT_Stats", "IMG_Identity")):
        raise ValueError("peoradio: missing bilingual labels, status or icon")
    print("PASS peoradio channel switches, preferences and preview", flush=True)


def previous_assets(path):
    """Read a release ELF or an older ZIP as data, without running PS5 code."""
    legacy = ("vcpd911", "didihit")
    pattern = re.compile(r"PEO(?:_PS5|forPS5)_v(\d+\.\d+\.\d+)\.elf")
    if path.suffix.lower() == ".elf":
        match = pattern.fullmatch(path.name)
        if not match:
            raise ValueError("expected a versioned PEOforPS5 ELF filename")
        version, data = match[1], path.read_bytes()
    else:
        with zipfile.ZipFile(path) as kit:
            if all(f"install-{app}.elf" in kit.namelist() for app in legacy):
                sys.path.insert(0, str(SDK / "tools"))
                from repo import extract_installer
                for app in legacy:
                    parts = extract_installer(kit.read(f"install-{app}.elf"))
                    yield app, "1.5.20", (parts["APP_JSON"], parts["APP_ICON"], parts["APP_ELF"])
                return
            programs = [p for p in kit.namelist() if pattern.fullmatch(p)]
            if len(programs) != 1:
                raise ValueError("expected one PEO program or two legacy installers in the previous kit")
            version, data = pattern.fullmatch(programs[0])[1], kit.read(programs[0])

    from elftools.elf.elffile import ELFFile
    elf = ELFFile(io.BytesIO(data))
    symbols = elf.get_section_by_name(".symtab")
    if symbols is None:
        raise ValueError("the previous PEO program has no app symbols")

    def asset(name):
        matches = symbols.get_symbol_by_name(name)
        if not matches or len(matches) != 1:
            raise ValueError(f"missing or ambiguous app asset {name}")
        sym = matches[0]
        section = elf.get_section(sym["st_shndx"])
        start = sym["st_value"] - section["sh_addr"]
        end = start + sym["st_size"]
        if not 0 <= start < end <= section["sh_size"]:
            raise ValueError(f"invalid app asset bounds for {name}")
        return section.data()[start:end]

    # Check exactly the apps that shipped with that release.
    old = tuple(map(int, version.split(".")))
    included = legacy if old < (1, 34, 0) else (
        (*legacy, "peofpv", "peobodycam") if old < (1, 45, 0) else APPS)
    for app in included:
        yield app, version, tuple(asset(f"peo_{app}_{kind}") for kind in ("manifest", "icon", "program"))


def check_provision(temp, previous_kit):
    cc = shlex.split(os.environ.get("HOST_CC", "clang"))
    exe = temp / ("provision.exe" if os.name == "nt" else "provision")
    subprocess.run([*cc, "-std=gnu11", "-Wall", "-Wextra", "-Ibuild", "-Isrc/loader",
                    "tests/phone_provision.c", "src/loader/phone_install.c", "-o", exe],
                   check=True, cwd=ROOT)
    expected = {}
    for app in APPS:
        src = ROOT / "phone" / app / "build"
        for dst, name in [("app.elf", app + ".elf"), ("app.json", "app.json"), ("icon.bc7", "icon.bc7")]:
            expected[Path(app) / dst] = (src / name).read_bytes()

    def check_run(**states):
        if set(states) - set(APPS):
            raise ValueError(f"unknown app in expected states: {states}")
        output = subprocess.check_output([exe], cwd=work, timeout=15, text=True)
        if output.splitlines() != [f"{app} {states.get(app, 'current')}" for app in APPS]:
            raise ValueError(f"unexpected install result {output!r}")
        actual = {p.relative_to(apps): p.read_bytes() for p in apps.rglob("*") if p.is_file()}
        if actual != expected:
            raise ValueError("installed files do not match the expected app and user data")

    work = temp
    apps = work / "fruitbasket/apps"
    check_run(**dict.fromkeys(APPS, "new"))
    for p in expected:
        os.utime(apps / p, (1000000000, 1000000000))
    check_run()
    if any((apps / p).stat().st_mtime != 1000000000 for p in expected):
        raise ValueError("unchanged files were rewritten")
    states = {}
    if previous_kit:
        # Keep the fresh install separate. Missing apps (including Radio
        # through v1.44) must be installed, not just re-checked.
        work = temp / "upgrade"
        apps = work / "fruitbasket/apps"
        states = dict.fromkeys(APPS, "new")
        for app, version, parts in previous_assets(previous_kit):
            info = json.loads(parts[0])
            if info["slug"] != app or info["version"] != version:
                raise ValueError(f"expected the v{version} package for {app}")
            (apps / app).mkdir(parents=True)
            states[app] = "current"
            for name, data in zip(("app.json", "icon.bc7", "app.elf"), parts):
                (apps / app / name).write_bytes(data)
                if expected[Path(app) / name] != data:
                    states[app] = "updated"
    for app in APPS:
        if states.get(app) == "new":
            continue
        for name, value in (("disabled", b""), ("settings", f"custom-{app}".encode())):
            key = Path(app) / name
            (apps / key).write_bytes(value)
            expected[key] = value
    check_run(**states)
    check_run()
    if previous_kit:
        print(f"PASS v{version} release transition {states}, preserving disabled and settings", flush=True)
    # A newly added Radio app must be independently repairable, without
    # needing a reinstall or touching the other apps' settings.
    (apps / "peoradio/app.elf").write_bytes(b"incomplete")
    check_run(peoradio="updated")
    check_run()
    manifest = Path("vcpd911/app.json")
    previous = json.loads(expected[manifest])
    previous.update(version="1.5.21", name="VCPD 911")
    (apps / manifest).write_text(json.dumps(previous, ensure_ascii=False), encoding="utf-8")
    (apps / "vcpd911/app.elf").write_bytes(b"previous")
    (apps / "vcpd911/icon.bc7").write_bytes(b"old shield")
    check_run(vcpd911="updated")
    (apps / "didihit/icon.bc7").unlink()
    check_run(didihit="updated")
    previous["author"] = "another developer"
    expected[manifest] = json.dumps(previous).encode()
    (apps / manifest).write_bytes(expected[manifest])
    (apps / "didihit/app.elf").write_bytes(b"incomplete")
    newer = Path("peofpv/app.json")
    expected[newer] = json.dumps({**json.loads(expected[newer]), "version": "99.0.0"}).encode()
    (apps / newer).write_bytes(expected[newer])
    (apps / "peobodycam/icon.bc7").unlink()
    check_run(vcpd911="conflict", didihit="updated", peofpv="newer", peobodycam="updated")
    check_run(vcpd911="conflict", peofpv="newer")
    print("PASS real app install, unchanged mtimes, upgrade, repair, downgrade and conflict isolation", flush=True)


def run_test(app, integrated, temp):
    path = ROOT / "phone" / app
    cc = shlex.split(os.environ.get("HOST_CC", "clang"))
    inc = [SDK / "runtime", SDK / "desktop", path / "build", ROOT / "phone/common",
           ROOT / "src/common", ROOT / "src/loader", ROOT / "src/resident"]
    if os.name == "nt":
        inc.insert(0, ROOT / "phone/ui/win-test")
    target = temp / (app + ("-integration" if integrated else "-unit"))
    if os.name == "nt":
        target = target.with_suffix(".exe")
    flags = ["-std=gnu11", "-O1", "-UNDEBUG", "-Wall", "-Wextra", "-Wno-unused-parameter",
             "-Wno-unused-function", *("-I" + str(d) for d in inc)]
    if app == "vcpd911":
        flags.append("-DTEST_VCPD")
    if os.name != "nt":
        flags.append("-pthread")
    if app == "peobodycam":
        flags.append("-DTEST_BODYCAM")
    if app == "peoradio":
        flags += ["-DPEO_RADIO_DESKTOP"]
        sources = [path / ("integration.c" if integrated else "test.c")]
    elif not integrated:
        sources = [path / "test.c"]
    elif app in ("peofpv", "peobodycam"):
        sources = [ROOT / "tests/camera_app_integration.c", ROOT / "src/resident/bodycam.c",
                   ROOT / "src/resident/vehicle_cam.c",
                   ROOT / "src/resident/police_assignment.c"]
    else:
        sources = [ROOT / "tests/phone_integration.c"]
    subprocess.run([*cc, *flags, SDK / "desktop/phone.c", path / "app.c", *sources,
                    "-o", target, *([] if os.name == "nt" else ["-lm"])], check=True, cwd=temp)
    subprocess.run([target], check=True, cwd=temp, timeout=15)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--previous-kit", type=Path, help="Previous PEOforPS5 ELF or legacy ZIP (embedded apps require pyelftools)")
    args = parser.parse_args()
    os.environ.update(PYTHONUTF8="1", FRUITBASKET_DIR=str(FB))
    subprocess.run([sys.executable, SDK / "tools/check_app.py", "--no-build",
                    *("phone/" + a for a in APPS)], check=True, cwd=ROOT)
    (ROOT / "build").mkdir(exist_ok=True)
    verify_bundle((ROOT / "build" / f"PEO_PS5_{VERSION}.elf").read_bytes(), VERSION)
    check_phone_layouts()
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        check_provision(Path(tmp), args.previous_kit)
    for name in APPS:
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
            for full in [False, True]:
                run_test(name, full, Path(tmp))
