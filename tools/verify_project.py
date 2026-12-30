#!/usr/bin/env python3
"""校验项目清单、配置和已提供的本地文件。只读，不执行游戏或插件。

默认缺少参考资料或构建产物时明确跳过。--strict 要求所有可选文件和依赖齐备。
"""
import argparse
import ast
from collections import Counter
import configparser
from pathlib import Path
import re
import struct
import sys

if __package__:
    from .gen_ps5_natives import parse_header
    from .resident_budget import LIMIT, require_budget
else:
    from gen_ps5_natives import parse_header
    from resident_budget import LIMIT, require_budget

ROOT = Path(__file__).resolve().parents[1]
TEXT_OFF = 0x485D0
ERRORS = []
SKIPPED = []
C_TOKENS = re.compile(r'''/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*' ''', re.S | re.X)


def strip_c(text, keep_strings=False):
    def replacement(match):
        token = match.group()
        if keep_strings and token[0] in "\"'":
            return token
        return ' ' + '\n' * token.count('\n')
    return C_TOKENS.sub(replacement, text)


def read(path):
    return (ROOT / path).read_text(encoding='utf-8-sig')


def check_brackets(path, text):
    pairs = {')': '(', '}': '{', ']': '['}
    stack = []
    for m in re.finditer(r'[][{}()]', text):
        token = m.group()
        if token in pairs:
            if not stack or stack.pop()[0] != pairs[token]:
                ERRORS.append(f'{path} 第 {text.count(chr(10), 0, m.start()) + 1} 行括号不配对')
                return
        else:
            stack.append((token, m.start()))
    if stack:
        ERRORS.append(f'{path} 第 {text.count(chr(10), 0, stack[-1][1]) + 1} 行括号未闭合')


def check_crime_dependencies(path, text):
    # The shared enum and loader still decode captures from older builds.
    if re.search(r'\bPEO_STAGE_WITNESS_LOS\b', text):
        ERRORS.append(f'{path} 旧路人视线阶段仅供读取兼容格式的日志')
    if path.name == 'crime_group.c' and re.search(r'\bmod_gang_hit_(?:order_id|faction|is_member)\s*\(', text):
        ERRORS.append(f'{path} 共犯必须核实本人派系，不能用当前订单代替')
    # Direct calls only. Standalone link tests also check object dependencies.
    allowed_law = {
        "crime_search.c": {"case_closed", "has_incident"},
        "patrol_progress.c": {"case_closed", "eligible", "get_wanted_incident", "has_incident"},
        "crime_evidence.c": set(),
        "police_assignment.c": {"has_incident"},
        "crime_traffic.c": {"eligible", "has_incident", "report_pending", "same_target"},
    }
    if path.name in allowed_law:
        extra = set(re.findall(r'\bpeo_law_(\w+)\s*\(', text)) - allowed_law[path.name]
        if extra:
            ERRORS.append(f'{path} 超出只读案件接口 {sorted(extra)}')
    if path.name in ("mod_npc_crime.c", "crime_traffic.c") and re.search(
            r'\bpeo_blip_\w+\s*\(', text):
        ERRORS.append(f'{path} 应将通缉圈绘制交给 crime_search')
    if path.name in ("law_dispatch.c", "law_dispatch.h") and re.search(
            r'\b(?:peo_|mod_|NAT_|PS5_|OFF_)\w+|\bPeo\w+', text):
        ERRORS.append(f'{path} 派警计时与预算不应依赖游戏对象')
    if path.name in ('crime_group.c', 'patrol_progress.c') and re.search(
            r'\b(?:peo_task_\w+|peo_raise_wanted\w*|peo_clear_wanted|peo_blip_\w+|peo_ped_set_\w+)\s*\(', text):
        ERRORS.append(f'{path} 不能直接派令、写星、清案或绘制')
    if path.name == 'crime_reports.c':
        allowed = {'peo_ref_equal', 'peo_ref_valid', 'peo_logf', 'peo_law_auto_allowed',
                   'peo_law_direct_state', 'peo_law_submit_officer', 'peo_law_submit_witness',
                   'peo_law_submit', 'peo_law_submit_accomplice', 'peo_law_submit_exchange'}
        extra = set(re.findall(r'\b((?:peo_|mod_)\w+)\s*\(', text)) - allowed
        if extra:
            ERRORS.append(f'{path} 自动上报只可核对、记录和提交事件 {sorted(extra)}')
    if path.name not in ('law_events.c', 'law_events.h', 'crime_reports.c'):
        if re.search(r'\bpeo_law_submit(?:_officer|_witness|_accomplice|_exchange)?\s*\(', text):
            ERRORS.append(f'{path} 自动报案须经 crime_reports')
        if path.name != 'mod_callvcpd.c' and re.search(r'\bpeo_law_submit_manual\s*\(', text):
            ERRORS.append(f'{path} 手动报案仅属于 VCPD')
        if path.name not in ('mod_arrest.c', 'mod_pursuit.c') and re.search(r'\bpeo_law_report\s*\(', text):
            ERRORS.append(f'{path} 不得绕过自动报案或手动报案入口')
    if path.name == 'mod_npc_crime.c' and re.search(
            r'\bpeo_ped_(?:is_shooting|is_jacking|is_in_melee|get_melee_target)\s*\(', text):
        ERRORS.append(f'{path} 路人取证应复用 crime_evidence 的当帧结果')
    if path.name in ('police_assignment.c', 'crime_evidence.c', 'patrol_progress.c') and re.search(
            r'\b(?:crime_reports_\w+|peo_task_\w+|mod_\w+|peo_blip_\w+)\s*\(', text):
        ERRORS.append(f'{path} 不可直接报案、派令或绘制')
    if path.name not in ('game_api.c', 'game_api.h'):
        for call, owner in [('peo_scanner_audio_apply', 'dispatch_radio.c'),
                            ('peo_law_update_position', 'law_events.c'),
                            ('peo_law_request_case_dispatch', 'law_events.c')]:
            if path.name != owner and re.search(rf'\b{call}\s*\(', text):
                ERRORS.append(f'{path} 调用 {call} 应由 {owner} 统一处理')


def check_task_dependencies(path, text):
    """Every direct TASK write goes through the engine's per-frame arbitration."""
    writes = r'\b(?:NAT_TASK_(?:_?TASK_|CLEAR_|_?CUFF_|UNCUFF_|_GIVE_PED_)\w+|NAT_PED_REGISTER_TARGET)\b'
    if path.name == 'game_api.c':
        # Check each command including both branches of vehicle combat.
        for match in re.finditer(writes, text):
            start = text.rfind(';', 0, match.start()) + 1
            if not re.search(r'\btask_dispatch\s*\(', text[start:match.start()]):
                ERRORS.append(f'{path} 的 {match.group()} 未经过统一任务检查')
        return
    if path.name == 'game_api.h':
        return
    if re.search(writes, text) or re.search(r'\b(?:task_dispatch|task_authorize)\s*\(', text):
        ERRORS.append(f'{path} 应经 game_api 的角色任务接口下令')
    calls = set(re.findall(r'\bpeo_task_(\w+)\s*\(', text))
    if re.search(r'\bpeo_ped_register_target\s*\(', text):
        calls.add('register_target')
    if not calls:
        return
    if path.name.startswith(('gang_', 'arrest_')) or path.name in ('mod_arrest.c', 'mod_gang_hit.c'):
        if 'release_crew' in calls and path.name != 'mod_gang_hit.c':
            ERRORS.append(f'{path} 归还队员须走统一释放流程')
        return
    allowed = {
        'law_events.c': {'clear'},
        'mod_police_ai.c': {'register_target', 'combat_ped', 'combat_hated', 'gang_run_to',
                            'go_to_entity', 'respond_to'},
        'mod_pursuit.c': {'veh_drive_wander', 'veh_flee_coord', 'veh_temp_action',
                          'leave_any_vehicle', 'gang_run_to', 'flee_ped',
                          'set_drive_cruise_speed', 'set_drive_style'},
        'callout_scene.c': {'veh_drive_wander', 'veh_flee_coord', 'veh_drive_to_dest', 'veh_chase',
                            'gang_run_to', 'gang_face', 'go_to_entity', 'stand_still', 'combat_ped',
                            'leave_any_vehicle', 'enter_vehicle'},
        # Player custody and assigned partner have disjoint authority.
        'duty_field.c': {'gang_run_to', 'veh_flee_coord', 'stand_still', 'hands_up', 'go_to_entity', 'leave_any_vehicle', 'enter_vehicle'},
        'duty_fleet.c': {'go_to_entity', 'follow_entity_aiming', 'leave_any_vehicle', 'enter_vehicle'},
        'duty_takeover.c': {'clear', 'clear_immediately'},
        'duty_backup.h': {'veh_drive_to_dest', 'veh_chase', 'leave_any_vehicle', 'go_to_entity',
                          'combat_ped', 'register_target'},
        'pursuit_intercept.c': {'veh_drive_to_dest', 'veh_chase', 'leave_any_vehicle',
                                'enter_vehicle', 'go_to_entity', 'combat_ped', 'register_target',
                                'set_chase_behavior', 'set_chase_ideal_dist'},
        'pursuit_roadblock.c': {'stand_still', 'combat_ped', 'register_target', 'go_to_entity'},
    }
    extra = calls - allowed.get(path.name, set()) - {'can_issue'}
    if extra:
        ERRORS.append(f'{path} 超出模块任务职责 {sorted(extra)}')
    if path.name in allowed and 'can_issue' not in calls:
        ERRORS.append(f'{path} 下令前应核对角色任务占用')


def check_sources():
    makefile = re.sub(r'\\\n', ' ', read('Makefile'))
    for modules, variable, suffix in [(('resident',), 'RES_SRCS', '*.c'),
                                      (('loader', 'radio'), 'LOADER_SRCS', '*.c'),
                                      (('radio',), 'RADIO_CXX_SRCS', '*.cpp')]:
        files = {p.relative_to(ROOT).as_posix() for module in modules
                 for p in (ROOT / 'src' / module).rglob(suffix)}
        match = re.search(rf'^{variable}\s*:=\s*([^#\n]+)', makefile, re.M)
        names = Counter(match.group(1).split() if match else [])
        if not names or set(names) != files or any(v != 1 for v in names.values()):
            ERRORS.append(f'Makefile {variable} 清单差异 {sorted(files ^ names.keys())}，'
                          f'重复项 {[k for k, v in names.items() if v > 1]}')
    paths = sorted(p.relative_to(ROOT) for p in (ROOT / 'src').rglob('*') if p.suffix in ('.h', '.c', '.cpp'))
    defines = set()
    uses = {}
    forbidden = re.compile(
        r'(?<![\w>.-])(?:printf|fprintf|sprintf|snprintf|vsnprintf|puts|fopen|fclose|'
        r'malloc|calloc|realloc|free|strlen|strcpy|strncpy|strcmp|strncmp|strcasecmp|strchr|'
        r'strtol|strtoul|strtod|sqrtf?|fabsf?|sleep|usleep|socket|connect|send|recv)\s*\(')
    for path in paths:
        raw = read(path)
        text = strip_c(raw)
        check_brackets(path, text)
        defines.update(re.findall(r'^\s*#\s*define\s+(\w+)', text, re.M))
        for body in re.findall(r'\benum\s*\w*\s*\{([^}]*)\}', text, re.S):
            defines.update(re.findall(r'(?:^|,)\s*([A-Z][A-Z0-9_]*)', body))
        # 测试构建可通过 -D 指定可选开关，条件编译允许查询不存在的宏。
        references = re.sub(r'^\s*#\s*(?:ifn?def|if|elif)\b[^\n]*', '', text, flags=re.M)
        uses[path] = set(re.findall(r'\b(?:NAT|PS5|OFF|PEO)_[A-Z0-9_]+\b', references))
        for name in re.findall(r'^\s*#\s*include\s+"([^"]+)"', strip_c(raw, True), re.M):
            if name.endswith(".c"):
                ERRORS.append(f'{path} 直接包含实现文件 {name}')
            if name in ('peo_resident_embed.h', 'phone_bundle.h') and path.parent.name == 'loader':
                continue
            if not any((base / name).is_file() for base in (ROOT / path.parent, ROOT / 'src/common')):
                ERRORS.append(f'{path} 找不到本地头文件 {name}')
        if path.parent.name == 'resident':
            check_crime_dependencies(path, text)
            check_task_dependencies(path, text)
            if path.name in ('bodycam.c', 'vehicle_cam.c', 'bodycam_mount.h', 'camera_pool.h'):
                allowed = {'NAT_ENTITY_GET_ENTITY_BONE_INDEX_BY_NAME',
                           'NAT_ENTITY_GET_WORLD_POSITION_OF_ENTITY_BONE'}
                if path.name == 'vehicle_cam.c':
                    allowed.update({'NAT_ENTITY_GET_ENTITY_ROTATION', 'NAT_ENTITY_GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS'})
                elif path.name == 'bodycam_mount.h':
                    allowed = {'NAT_CAM_ATTACH_CAM_TO_PED_BONE', 'NAT_CAM_DETACH_CAM', 'NAT_CAM_GET_CAM_COORD'}
                elif path.name == 'camera_pool.h':
                    allowed = {'NAT_VEHICLE__IS_LAW_ENFORCEMENT_VEHICLE'}
                if set(re.findall(r'\bNAT_\w+', text)) - allowed or re.search(
                        r'\bpeo_(?:weapon_|task_|law_|ent_set_|ped_set_|ent_delete|ped_register_|veh_set_|veh_delete)\w*', text):
                    ERRORS.append(f'{path} 记录仪不得修改人物、载具或警务任务')
            if path.name.startswith(('fpv_', 'mod_fpv')):
                if re.search(r'\b(?:peo_(?:weapon_|task_|law_|ent_set_|ped_set_)\w+|NAT_(?!CAM_|SHAPETEST_)\w+)\b', text):
                    ERRORS.append(f'{path} FPV 不可修改角色、装备或警务任务')
                if path.name.startswith('fpv_pad') and re.search(r'\b(?:NAT_|peo_nat_)\w+', text):
                    ERRORS.append(f'{path} 手柄线程不可调用游戏 Native')
            for m in forbidden.finditer(text):
                ERRORS.append(f'{path} 引用 libc 函数 {m.group()[:-1]}')
            for header in re.findall(r'^\s*#\s*include\s*<([^>]+)>', text, re.M):
                if header not in ('stdint.h', 'stddef.h', 'stdarg.h', 'stdbool.h'):
                    ERRORS.append(f'{path} 包含非独立环境头文件 <{header}>')
    for path, names in uses.items():
        missing = names - defines
        if missing:
            ERRORS.append(f'{path} 存在未定义宏或枚举 {sorted(missing)}')
    native_map = parse_header(read('src/common/ps5_natives.h'))
    print(f'已扫描 {len(paths)} 个源文件和头文件、{len(native_map)} 个 Native 定义')


def ini_values(text):
    parser = configparser.ConfigParser(interpolation=None, delimiters=('=',),
                                       inline_comment_prefixes=('#', ';'), strict=True)
    parser.read_string(text)
    if parser.defaults():
        raise ValueError('配置不支持 DEFAULT 节')
    return {(section, key): value for section in parser.sections() for key, value in parser.items(section)}


def check_config():
    file_values = ini_values(read('config/peo.ini'))
    source = strip_c(read('src/loader/config_ini.c'), True)
    ipc = strip_c(read('src/common/peo_ipc.h'))
    defaults = dict(re.findall(r'\bc->(\w+)\s*=\s*(-?[\d.]+)[fFuU]?\s*;', ipc))
    types = dict((name, typ) for typ, name in re.findall(r'\b(uint(?:8|16|32)_t|float)\s+(\w+)\s*;', ipc))
    field_types = {'U8': 'uint8_t', 'U16': 'uint16_t', 'U32': 'uint32_t', 'F32': 'float'}
    fields = {}
    pattern = (r'\bFIELD\(\s*"(\w+)"\s*,\s*"(\w+)"\s*,\s*(\w+)\s*,\s*'
               r'(U8|U16|U32|F32)\s*,\s*(-?\d+)\s*,\s*(-?\d+)\s*\)')
    for section, key, member, kind, lo, hi in re.findall(pattern, source):
        if (section, key) in fields or types.get(member) != field_types[kind]:
            ERRORS.append(f'配置表条目重复或类型不匹配 [{section}] {key} -> {member}')
        fields[section, key] = (member, kind, int(lo), int(hi))
    host = {('Global', name) for name in re.findall(r'strcasecmp\(\s*k\s*,\s*"(web_ui_\w+)"', source)}
    block = re.search(r'static void write_default_ini\b.*?fputs\((.*?),\s*f\s*\);', source, re.S)
    if not block or not fields or not defaults:
        raise ValueError('未找到解析表、默认配置写入函数或配置默认值')
    literals = re.findall(r'"(?:\\.|[^"\\])*"', block.group(1))
    written = ini_values(''.join(ast.literal_eval(line) for line in literals))
    for pair in file_values.keys() | written.keys():
        if pair not in file_values or pair not in written or file_values[pair] != written[pair]:
            ERRORS.append(f'随包配置与首次生成配置不一致 [{pair[0]}] {pair[1]}')
    covered = set()
    for pair, value in file_values.items():
        if pair in host:
            continue
        if pair not in fields:
            ERRORS.append(f'解析表未收录 [{pair[0]}] {pair[1]}')
            continue
        member, kind, lo, hi = fields[pair]
        if member in covered:
            ERRORS.append(f'多个配置项指向同一字段 {member}')
        covered.add(member)
        try:
            x = float(value) if kind == 'F32' else int(value, 10)
        except ValueError:
            ERRORS.append(f'配置数值无效 [{pair[0]}] {pair[1]}')
            continue
        if not lo <= x <= hi and not (member == 'vcpd_max_reinforce' and x == 255):
            ERRORS.append(f'默认配置超出解析范围 {member}')
        if member not in defaults or x != float(defaults[member]):
            ERRORS.append(f'随包配置与内存默认值不一致 {member}')
    if covered != defaults.keys() or not host <= file_values.keys():
        ERRORS.append(f'默认字段覆盖差异 {sorted(covered ^ defaults.keys())}，缺少宿主字段 {sorted(host - file_values.keys())}')
    print(f'已核对 {len(file_values)} 个配置项的分节、键名及默认配置')


# 保留已知参考文件检查范围。只比较原始字节，不构造运行时替换指令。
PROLOGUES = [
    ("HUD Help Text", 0x05312040),
    ("HUD Objective SetText", 0x0327A5C0),
    ("HUD Objective Clear", 0x06D62180),
    ("GFx ObjectRelease", 0x01D513D0),
    ("PED::_CREATE_PED_OUTFIT", 0x06C3A540),
    ("PED::_CREATE_PED_OUTFIT_VARIANT", 0x06C59CB0),
    ("FN_PED_QUEUE", 0x06C78C90),
    ("FN_VEH_QUEUE", 0x06DDD370),
    ("FN_ADD_WEAPON", 0x03914BF0),
    ("FN_GALLERY_HASH2", 0x008D8240),
    ("FN_STR_CLEAR", 0x003B1C20),
    ("FN_STR_ASSIGN", 0x003B6320),
    ("FN_GALLERY_SUBMIT", 0x066F2560),
    ("FN_SPEECH_REQ_INIT", 0x003B58D0),
    ("FN_AUDIO_META_LKP", 0x00A224E0),
    ("FN_SPEECH_PARAMS", 0x036CD8D0),
    ("FN_AUD_PLAY_SPEECH", 0x06B0F4A0),
    ("FN_SPEECH_REQ_FREE", 0x003A4CA0),
    ("FN_PED_GET_AUD_COMP", 0x01ABCAB0),
    ("FN_AUD_GET_SPEECH", 0x01147700),
    ("FN_BLIP_SET_STYLE", 0x021F90B0),
    ("FN_MUSIC_TRIGGER_EVT", 0x02D6BC90),
    ("FN_MUSIC_CTX_INIT", 0x00161A70),
    ("NAT_AUDIO_IS_MUSIC", 0x06ACBE20),
    ("NAT_AUDIO_TRIG_MUSIC", 0x06ACEFF0),
    ("NAT_AUDIO_CANCEL_MUSIC", 0x06ACE850),
    ("FN_BB_SET_BOOL", 0x005E59D0),
    ("FN_BB_CLEAR_KEY", 0x01ECEC70),
    ("NAT_PLAY_SCRIPTED_ANIM", 0x06D3E140),
    ("NAT_IS_PLAYING_ANIM", 0x06B63630),
    ("NAT_STOP_ANIM_TASK", 0x06D1D1C0),
    ("NAT_GET_ANIM_TIME", 0x06B6B990),
    ("NAT_REQUEST_ANIM_DICT", 0x06CD12E0),
    ("NAT_HAS_ANIM_DICT_LOADED", 0x06CD1940),
    ("NAT_REMOVE_ANIM_DICT", 0x06CD0D30),
    ("NAT_ATTACH_ENTITY", 0x06B63BB0),
    ("NAT_DETACH_ENTITY", 0x06B5B310),
    ("NAT_IS_ENTITY_ATTACHED", 0x06B5F230),
    ("NAT_SET_NO_COLLISION", 0x06B6D830),
    ("NAT_SET_PED_CAN_RAGDOLL", 0x06C3ED40),
    ("NAT_TASK_KNOCKED_OUT", 0x06D21CF0),
    ("NAT_TASK_KO_SET_TUNING", 0x06D4E4B0),
    ("NAT_CHANGE_PLAYER_PED", 0x06C7C7A0),
    ("NAT_IS_PLAYER_DEAD", 0x06C7C320),
    ("NAT_CLEAR_PED_WALK_STYLE", 0x06C5BC40),
    ("NAT_GET_PED_PERSONALITY", 0x06C40A80),
    ("NAT_SET_PED_PERSONALITY", 0x06C41BF0),
    ("NAT_GET_PED_CONFIG_FLAG", 0x06C3D8F0),
    ("NAT_GET_PED_BRAWLING_STYLE", 0x06C44710),
    ("NAT_SET_PED_BRAWLING_STYLE", 0x06C45E90),
    ("NAT_GET_PED_INTERACT_PERS", 0x06C5E990),
    ("NAT_SET_PED_INTERACT_PERS", 0x06C5F410),
    ("NAT_GET_ENTITY_HEALTH", 0x06B5D3F0),
    ("NAT_SET_ENTITY_HEALTH", 0x06B5E690),
    ("NAT_SET_ENTITY_MAX_HEALTH", 0x06B68170),
    ("NAT_GET_PED_MAX_HEALTH", 0x06C3C8E0),
    ("NAT_SET_PED_MAX_HEALTH", 0x06C462E0),
    ("NAT_SET_PLAYER_HP_RECHARGE", 0x06C86C00),
    ("NAT_SET_PED_HP_RECHARGE", 0x06C5D210),
    ("NAT_SET_AI_PLAYER_DEFENSE", 0x06C86B00),
    ("NAT_SET_PLAYER_DEF_TYPE", 0x06C87C20),
    ("NAT_SET_PED_TO_PLY_WEP_DMG", 0x06C5E2C0),
    ("NAT_SET_POLICE_IGNORE_PLY", 0x06BBA9D0),
    ("NAT_SET_MAX_WANTED_LEVEL", 0x06BBBEA0),
    ("NAT_SUPPRESS_CRIME_FRAME", 0x06BBE1F0),
    ("NAT_SET_VEH_INFL_WANTED", 0x06DBEB60),
    ("NAT_CAM_SET_ACTIVE_INTERP", 0x06B1C910),
    ("NAT_CAM_IS_INTERPOLATING", 0x06B1AE00),
    ("NAT_CAM_POINT_AT_COORD", 0x06B199F0),
    ("NAT_CAM_POINT_AT_ENTITY", 0x06B19E00),
    ("NAT_CAM_GET_GAMEPLAY_FOV", 0x06B1A470),
    ("NAT_CAM_STOP_CATCH_UP", 0x06B1ED50),
    ("NAT_SET_FOCUS_POS_VEL", 0x06CD1AF0),
    ("NAT_SET_FOCUS_ENTITY", 0x06CD1160),
    ("NAT_SET_CHASE_BEHAVIOR", 0x06D46050),
    ("NAT_SET_CHASE_IDEAL_DIST", 0x06D4DAF0),
    ("NAT_SET_DRIVE_CRUISE_SPD", 0x06D34F40),
    ("NAT_SET_DRIVE_STYLE", 0x06D364C0),
    ("NAT_VEH_MOD_TOP_SPEED", 0x06DA3360),
    ("NAT_VEH_CHEAT_POWER", 0x06DB8C00),
    ("NAT_VEH_GET_ENGINE_HP", 0x06DA5580),
    ("NAT_TASK_FLEE_COORD", 0x06D1E9F0),
    ("NAT_TASK_FLEE_PED", 0x06D1C8C0),
]


def check_reference():
    path = ROOT / 'reference/eboot.bin'
    if not path.is_file():
        SKIPPED.append('未提供 reference/eboot.bin，未执行参考文件字节及指令检查')
        return
    try:
        from capstone import Cs, CS_ARCH_X86, CS_MODE_64
        decoder = Cs(CS_ARCH_X86, CS_MODE_64)
    except ImportError:
        decoder = None
        SKIPPED.append('未安装 Capstone，未执行原始指令边界检查')
    checks = [
        ('ENTITY::DOES_ENTITY_EXIST', 0x06B5D259, bytes.fromhex('E8 F2 3D 4A F9')),
        ('GFx OnAcquire', 0x01753B30, bytes.fromhex('55 48 89 E5 41 57')),
        ('CIncident::RaiseThreatState', 0x0295BF30, bytes.fromhex('39 B7 58 B2 00 00')),
        ('C4A::RaiseThreatState', 0x027659F0, bytes.fromhex('55 48 89 E5 41 57')),
        ('FN_GET_INV_COMP', 0x01ADFF60, bytes.fromhex('89 F8 25 00 00 3E 00')),
        ('FN_GET_PED_VEH_EXT', 0x00011560, bytes.fromhex('89 F8 25 00 00 3E 00')),
        ('FN_BLIP_NOTIFY', 0x03742D20, bytes.fromhex('48 8B 05 89 8F 59 0A')),
        ('FN_AUDIO_RESOLVE_REF', 0x01132540, bytes.fromhex('B8 FF FF FF FF 83 FF FD')),
        ('FN_GET_GRAPPLE_COMP', 0x001421A0, bytes.fromhex('89 F8 25 00 00 3E 00')),
        ('FN_GET_BB_COMP', 0x000145D0, bytes.fromhex('89 F8 25 00 00 3E 00')),
    ]
    for index, offset in enumerate((0x079CC8A6, 0x079CDA94, 0x079CE359), 1):
        checks.append((f'CTaskArrestPed #{index}', offset,
                       b'\xe8' + struct.pack('<i', 0x0008DBA0 - (offset + 5))))
    checks.extend((label, offset, bytes.fromhex('55 48 89 E5')) for label, offset in PROLOGUES)
    # FruitBasket v0.3.7 game table for the look operations. Include complete
    # instructions only. The collection submit routine is separate from the SDK.
    look = {key: int(value,16) for key,value in re.findall(
        r'\b(LOOK_[A-Z]+)\s*=\s*(0x[\dA-Fa-f]+)U', read('src/resident/duty_look.c'))}
    for key, signature in {
        'LOOK_APPLY': '554889e5415741564155415453',
        'LOOK_ALLOC': '554889e5415741564154534883ec10',
        'LOOK_CAPTURE': '554889e5415741564155415453',
        'LOOK_REMOVE': '554889e55350837f1000',
        'LOOK_ADD': '554889e54156534883ec10',
        'LOOK_FREE': '554889e55350837f1000',
        'LOOK_COMMIT': '554889e5',
    }.items():
        checks.append((key, look[key], bytes.fromhex(signature)))
    # New camera adapters must match the target build independently of the PC API catalogue.
    for name, offset in parse_header(read('src/common/ps5_natives.h')).items():
        if name.startswith(('NAT_CAM_', 'NAT_CLOCK_', 'NAT_SHAPETEST_', 'NAT_ENTITY_GET_ENTITY_BONE_INDEX_BY_NAME',
                            'NAT_ENTITY_GET_WORLD_POSITION_OF_ENTITY_BONE', 'NAT_PAD_GET_CONTROL_NORMAL')):
            checks.append((name, offset, bytes.fromhex('55 48 89 E5')))
    with path.open('rb') as stream:
        for name, offset, expected in checks:
            stream.seek(TEXT_OFF + offset)
            actual = stream.read(len(expected))
            if actual != expected:
                ERRORS.append(f'参考文件原始字节不符 {name}')
            elif decoder and sum(i.size for i in decoder.disasm(actual, offset)) != len(actual):
                ERRORS.append(f'参考文件原始指令不完整 {name}')
    print(f'已核对 {len(checks)} 处参考文件原始字节')


def check_embedded():
    elf = ROOT / 'build/peo_resident.elf'
    header = ROOT / 'build/peo_resident_embed.h'
    if not elf.is_file() or not header.is_file():
        SKIPPED.append('缺少已构建的驻留 ELF 或嵌入头文件，未比较构建产物')
        return
    data = elf.read_bytes()
    used = require_budget(data)
    print(f'驻留模块页对齐后占用 {used}/{LIMIT} 字节，剩余 {LIMIT-used} 字节')
    text = read(header)
    size = re.search(r'\bg_peo_resident_elf_size\s*=\s*(\d+)U;', text)
    init = re.search(r'\bg_peo_resident_elf\[\][^=]*=\s*\{([^}]*)\}', text, re.S)
    if not data.startswith(b'\x7fELF') or not size or not init or int(size.group(1)) != len(data):
        raise ValueError('驻留 ELF 或嵌入数组声明无效')
    if bytes(int(v, 16) for v in init.group(1).split(',') if v.strip()) != data:
        raise ValueError('驻留 ELF 与实际嵌入数组存在字节差异')
    print(f'已比对驻留 ELF 与实际嵌入数组，共 {len(data)} 字节')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--strict', action='store_true', help='跳过任一检查即失败')
    parser.add_argument('--check', action='store_true', help='兼容只读检查命令')
    parser.add_argument('--source-only', action='store_true', help='只检查源码与配置')
    args = parser.parse_args()
    checks = [check_sources, check_config]
    if not args.source_only:
        checks += [check_reference, check_embedded]
    for check in checks:
        try:
            check()
        except (OSError, ValueError, configparser.Error) as exc:
            ERRORS.append(f'{check.__name__} {exc}')
    for msg in SKIPPED:
        print('[SKIP]', msg)
    for msg in ERRORS:
        print('[FAIL]', msg)
    print('检查范围不含游戏运行时动态代码和实机行为。')
    if ERRORS or (args.strict and SKIPPED):
        print(f'[FAIL] {len(ERRORS)} 项错误，{len(SKIPPED)} 项跳过')
        return 1
    print(f'[PASS] 已执行项无错误，{len(SKIPPED)} 项跳过')
    return 0


if __name__ == '__main__':
    sys.exit(main())
