#!/usr/bin/env python3
"""
从 PS5 PPSA38500 01.002.001 的 eboot.bin 与 natives.1.0.2.1.json 自动解析并生成
Native 候选表。默认 --check 只读比较。--output 必须指定不存在的新文件。
"""
import argparse
import json
import os
from pathlib import Path
import re
import struct
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EBOOT = os.path.join(ROOT, 'reference', 'eboot.bin')
NATIVES_JSON = os.path.join(ROOT, 'Original', 'PEO1.5_VISE.Ver', 'PEO1.5_VISE.Ver', '放入VODKA根目录', 'profiles', 'natives.1.0.2.1.json')
PLUGIN_DIR = os.path.join(ROOT, 'Original', 'PEO1.5_VISE.Ver', 'PEO1.5_VISE.Ver', '放入VODKA根目录', 'plugins')
OUT_H = os.path.join(ROOT, 'src', 'common', 'ps5_natives.h')

EXTRA_NATIVES = [
    'CAM::ATTACH_CAM_TO_PED_BONE',
    'CAM::DETACH_CAM',
    'CAM::GET_CAM_COORD',
    'ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS',
    'ENTITY::GET_ENTITY_ROTATION',
    'CAM::SET_CAM_NEAR_CLIP',
    'ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME',
    'ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE',
    'CAM::CREATE_CAMERA',
    'CAM::DESTROY_CAM',
    'CAM::DOES_CAM_EXIST',
    'CAM::GET_GAMEPLAY_CAM_COORD',
    'CAM::GET_GAMEPLAY_CAM_ROT',
    'CAM::IS_CAM_RENDERING',
    'CAM::IS_GAMEPLAY_CAM_RENDERING',
    'CAM::RENDER_SCRIPT_CAMS',
    'CAM::SET_CAM_ACTIVE',
    'CAM::SET_CAM_COORD',
    'CAM::SET_CAM_FOV',
    'CAM::SET_CAM_ROT',
    'CLOCK::GET_CLOCK_DAY_OF_MONTH',
    'CLOCK::GET_CLOCK_HOURS',
    'CLOCK::GET_CLOCK_MINUTES',
    'CLOCK::GET_CLOCK_MONTH',
    'CLOCK::GET_CLOCK_SECONDS',
    'CLOCK::GET_CLOCK_YEAR',
    'SHAPETEST::GET_SHAPE_TEST_RESULT',
    'SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE',
    'INTERIOR::GET_INTERIOR_FROM_ENTITY',
    'LOCALIZATION::GET_CURRENT_LANGUAGE',
    'ENTITY::GET_ENTITY_POPULATION_TYPE',
    'ENTITY::_ENTITY_IS_IN_ANY_SCRIPTED_SCENE',
    'STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS',
    'ANIMSCENE::_IS_CUTSCENE_PLAYING',
    'MAP::_BLIP_SET_STYLE',
    'GRAPHICS::_SET_HIGHLIGHT_FOR_ENTITY',
    'UIAPPS::_CLOSE_ALL_UIAPPS',
    'TASK::TASK_GRAPPLE',
    'PED::_GET_PED_GRAPPLER',
    'PED::_GET_PED_GRAPPLE_ACTION',
    'MOBILE::_IS_CELL_CAM_ACTIVE_FOR_PED',
    'GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD',
    'ENTITY::IS_ENTITY_ON_SCREEN',
    'MOBILE::_CAN_PED_USE_MOBILE_PHONE',
    'MOBILE::_GET_MOBILE_PHONE_MODEL_FOR_PED',
    'VEHICLE::_IS_LAW_ENFORCEMENT_VEHICLE',
    'MISC::_HAS_OUTFIT_REQUEST_LOADED',
    'TASK::TASK_HELI_MISSION',
    'TASK::TASK_DRIVE_BY',
    'TASK::TASK_VEHICLE_SHOOT_AT_PED',
    'VEHICLE::SET_HELI_BLADES_FULL_SPEED',
    'MISC::SET_MISSION_FLAG',
    'PAD::GET_CONTROL_NORMAL',
    'PAD::IS_CONTROL_PRESSED',
    'PAD::IS_CONTROL_JUST_PRESSED',
    'PLAYER::SET_PLAYER_WANTED_LEVEL',
    'PLAYER::CLEAR_PLAYER_WANTED_LEVEL',
    'AUDIO::_SET_IS_POLICE_REPORTING_ENABLED',
    'AUDIO::_SET_SCRIPT_AUDIO_MODE',
    'AUDIO::SET_AUDIO_FLAG',
    'AUDIO::_QUEUE_LAW_REPORT_CRIME',
    'LAW::_GET_WANTED_INCIDENT_FOR_PED',
    'PED::_SET_PED_COMBAT_STYLE_MOD',
    'PED::_CLEAR_PED_COMBAT_STYLE_MOD',
    'PED::GET_RELATIONSHIP_BETWEEN_PEDS',
    'ENTITY::SET_ENTITY_COORDS',
    'ENTITY::SET_VEHICLE_AS_NO_LONGER_NEEDED',
    'MOBILE::_IS_PED_MOBILE_PHONE_ACTIVE',
    'MOBILE::_CREATE_MOBILE_PHONE_FOR_PED',
    'MOBILE::_SET_MOBILE_PHONE_STATE_FOR_PED',
    'MOBILE::_GET_MOBILE_PHONE_STATE_FOR_PED',
    'MOBILE::_DESTROY_MOBILE_PHONE_FOR_PED',
    'PED::_CREATE_PED_WITH_FLAGS',
    'PED::_CREATE_PED_OUTFIT',
    'PED::_CREATE_PED_OUTFIT_VARIANT',
    'PED::SET_PED_ACCURACY',
    'PED::SET_PED_ARMOUR',
    'PED::SET_PED_COMBAT_ABILITY',
    'PED::SET_PED_COMBAT_RANGE',
    'PED::SET_PED_COMBAT_MOVEMENT',
    'PATH::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING',
    'VEHICLE::GET_VEHICLE_CLASS',
    'VEHICLE::GET_CLOSEST_VEHICLE',
    'VEHICLE::IS_VEHICLE_MODEL',
    'VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY',
    'VEHICLE::DELETE_VEHICLE',
    'TASK::TASK_LEAVE_ANY_VEHICLE',
    'TASK::TASK_VEHICLE_DRIVE_TO_DESTINATION',
    'TASK::TASK_VEHICLE_DRIVE_TO_COORD',
    'TASK::TASK_VEHICLE_CHASE',
    'LAW::_SET_INCIDENT_LAST_SEEN_COORDS',
    'LAW::_SET_INCIDENT_DISPATCH_ENABLED',
    'LAW::_SET_CRIME_INCIDENT_DISPATCH_ALLOWED',
    'LAW::_SET_CRIME_INCIDENT_DISPATCH_DELAY',
    'STREAMING::IS_MODEL_A_PED',
    'WEAPON::HAS_PED_GOT_WEAPON',
    'WEAPON::_GIVE_WEAPON_COLLECTION_TO_PED',
    'WEAPON::SET_CURRENT_PED_WEAPON',
    'WEAPON::_SET_PED_INFINITE_AMMO_ALL',
    'MAP::BLIP_ADD_FOR_ENTITY',
    'MAP::SET_BLIP_SPRITE',
    'GRAPHICS::_DRAW_SCRIPT_SPRITE_WITH_UV',
    'GRAPHICS::SET_SCRIPT_GFX_DRAW_ORDER',
    'AUDIO::_AUDIO_SOUNDBANK_CREATE',
    'AUDIO::_AUDIO_SOUNDBANK_CHECK_SOUND_EXISTS',
    'AUDIO::_AUDIO_SOUNDBANK_CLEANUP',
    'AUDIO::_AUDIO_SOUNDBANK_SOUND_CREATE',
    'AUDIO::_AUDIO_SOUNDBANK_SOUND_PREPARE',
    'AUDIO::_AUDIO_SOUNDBANK_SOUND_PLAY',
    'AUDIO::_AUDIO_SOUNDBANK_SOUND_IS_PLAYING',
    'AUDIO::_AUDIO_SOUNDBANK_SOUND_STOP',
    'AUDIO::_AUDIO_SOUNDBANK_SOUND_CLEANUP',
    'AUDIO::SET_AMBIENT_VOICE_NAME',
    'AUDIO::IS_AMBIENT_SPEECH_PLAYING',
    'AUDIO::IS_ANY_SPEECH_PLAYING',
    'AUDIO::STOP_CURRENT_PLAYING_AMBIENT_SPEECH',
    'AUDIO::STOP_CURRENT_PLAYING_SPEECH',
    'AUDIO::_GET_PLAYING_SPEECH_CONTEXT',
    'TASK::TASK_GO_TO_ENTITY_WHILE_AIMING_AT_ENTITY',
    'TASK::TASK_FOLLOW_ENTITY_WHILE_AIMING_AT_ENTITY',
    'TASK::TASK_HANDS_UP',
    'TASK::_CUFF_PED',
    'TASK::UNCUFF_PED',
    'TASK::_TASK_FORCE_SHOOT_AT_ENTITY_WHILE_AIMING',
    'PED::_SET_ENTITY_VULNERABLE_TO_EXECUTION',
    'LAW::_CREATE_INCIDENT_WITH_PED',
    'MISC::IS_INCIDENT_VALID',
    'LAW::_SET_ALL_POLICE_IGNORE_PED',
    'LAW::_SUPPRESS_LAW_REACTIONS_TO_PED',
    'LAW::_SET_WANTED_ACTION_IGNORED_FOR_PED',
    'PED::SET_RELATIONSHIP_GROUP_AFFECTS_WANTED_LEVEL',
]

# 配置文件中的名称和项目使用的宏名不同。别名只影响 C 名称，不改变哈希。
ALIASES = {
}
PLUGINS = ('ArrestNPC', 'callVCPD', 'NpcCrimeReport', 'PoliceAiFix', 'PursuitDispatch')
# 原包中出现但当前项目未使用且本版参考表无法解析。源码引用仍由 parse_header 强制检查。
UNUSED_PLUGIN_NAMES = {'AUDIO::CANCEL_ALL_POLICE_REPORTS'}
# The older SDK lists some of these read-only audio commands by ID only.
RADIO_COMMANDS = {
    'AUDIO::_GET_ENTITY_RADIO_STATION': 0x383462BD52AD0E50,
    'AUDIO::_FIND_ENTITY_RADIO_SONG_TEXT': 0x2698153DBC2B0B9A,
    'AUDIO::_FIND_ENTITY_RADIO_ARTIST_TEXT': 0x4561E0BA4D1CE9CA,
    'AUDIO::_GET_CURRENT_TRACK_TIME': 0x9F04FC8DDB7DC4CA,
    'AUDIO::IS_RADIO_RETUNING': 0xB5DEB19A5EAE58C6,
    'AUDIO::_IS_ENTITY_RADIO_ON': 0x2D6C7D8A73506B74,
    'AUDIO::_GET_CURRENT_TRACK_DURATION': 0xBD161DCEA2827A85,
}
EXPECTED_COUNT = 267  # PPSA38500 01.002.001，表增减时与依赖清单一并审查


def source_natives():
    """只扫描真实的 C 源码引用，不把定义表本身算作引用。"""
    names = set()
    for path in Path(ROOT, 'src').rglob('*'):
        if path.suffix not in ('.h', '.c') or path.name == 'ps5_natives.h':
            continue
        text = path.read_text(encoding='utf-8')
        text = re.sub(r'''(?s)/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*' ''',
                      ' ', text, flags=re.X)
        names.update(re.findall(r'\bNAT_[A-Z0-9_]+\b', text))
    return names


def parse_header(text):
    text = re.sub(r'/\*.*?\*/|//[^\n]*', ' ', text, flags=re.S)
    pairs = re.findall(r'^\s*#define\s+(NAT_\w+)\s+(0x[0-9a-fA-F]+)[uU]?\b', text, re.M)
    if len(re.findall(r'^\s*#define\s+NAT_\w+', text, re.M)) != len(pairs):
        raise ValueError('Native 表存在无法解析的映射')
    result = {name: int(rva, 16) for name, rva in pairs}
    count = re.findall(r'^\s*#define\s+PS5_NATIVES_COUNT\s+(\d+)\b', text, re.M)
    if len(result) != len(pairs) or len(result) != EXPECTED_COUNT or count != [str(len(result))]:
        raise ValueError('Native 表项数量不符或宏名重复')
    missing = source_natives() - result.keys()
    if missing:
        raise ValueError('源码依赖缺失: ' + ', '.join(sorted(missing)))
    return result


def generate():
    from capstone import Cs, CS_ARCH_X86, CS_MODE_64
    import pefile

    ndata = json.loads(Path(NATIVES_JSON).read_text(encoding='utf-8'))['natives']
    hash2name = {int(x['hash'], 16): x['name'] for x in ndata}
    name2hash = {x['name']: int(x['hash'], 16) for x in ndata}

    name2hash.update(RADIO_COMMANDS)
    hash2name.update({key: name for name, key in RADIO_COMMANDS.items()})
    needed = set(EXTRA_NATIVES) | ALIASES.keys() | RADIO_COMMANDS.keys()
    for plugin in PLUGINS:
        fp = Path(PLUGIN_DIR, plugin + '.asi')
        pe = pefile.PE(data=fp.read_bytes())
        for sec in pe.sections:
            d = sec.get_data()
            if sec.Name.startswith(b'.text'):
                for i in range(len(d) - 10):
                    if d[i] in (0x48, 0x49) and 0xb8 <= d[i+1] <= 0xbf:
                        val = struct.unpack_from('<Q', d, i+2)[0]
                        if val in hash2name:
                            needed.add(hash2name[val])
            elif sec.Name.startswith(b'.rdata') or sec.Name.startswith(b'.data'):
                for i in range(0, len(d) - 7, 8):
                    val = struct.unpack_from('<Q', d, i)[0]
                    if val in hash2name:
                        needed.add(hash2name[val])
    needed -= UNUSED_PLUGIN_NAMES
    unknown = needed - name2hash.keys()
    if unknown:
        raise ValueError('JSON 缺少所需依赖: ' + ', '.join(sorted(unknown)))

    eb = Path(EBOOT).read_bytes()
    # FSELF text segment
    TEXT_OFF, TEXT_SZ = 0x485d0, 0x8f692dc
    eb_text = eb[TEXT_OFF : TEXT_OFF + TEXT_SZ]
    if len(eb_text) != TEXT_SZ:
        raise ValueError('参考文件长度不足')
    md = Cs(CS_ARCH_X86, CS_MODE_64)

    resolved = []
    for nm in sorted(needed):
        h = name2hash[nm]
        idx = eb_text.find(struct.pack('<Q', h))
        if idx < 0:
            continue
        body_rva = None
        for ins in md.disasm(eb_text[idx-2 : idx+24], idx-2):
            if ins.mnemonic == 'jmp':
                try:
                    body_rva = int(ins.op_str, 16)
                    break
                except ValueError:
                    pass
        if body_rva is None:
            continue
        fn_rva = None
        for p in range(body_rva, max(0, body_rva - 80), -1):
            if eb_text[p:p+4] == b'\x55\x48\x89\xe5' and (p == 0 or eb_text[p-1] in (0xcc, 0x90, 0xc3)):
                fn_rva = p
                break
        if fn_rva is None:
            for p in range(body_rva, max(0, body_rva - 80), -1):
                if eb_text[p:p+4] == b'\x55\x48\x89\xe5':
                    fn_rva = p
                    break
        if fn_rva is not None and b'\x83\x7f\x10\x00' in eb_text[fn_rva : body_rva]:
            macro = 'NAT_' + re.sub(r'[^A-Za-z0-9_]', '_', nm.replace('::', '_'))
            resolved.append((ALIASES.get(nm, macro), fn_rva, h, nm))

    missing = needed - {entry[3] for entry in resolved}
    if missing:
        raise ValueError('存在未解析的依赖: ' + ', '.join(sorted(missing)))
    lines = [
        '/* 自动生成：PS5 GTA VI PPSA38500 01.002.001 实测 Native Handler RVA */',
        '#pragma once', '#include <stdint.h>', '',
        f'#define PS5_NATIVES_COUNT {len(resolved)}', '',
    ]
    for macro, rva, h, nm in sorted(resolved):
        lines.append(f'#define {macro:64s} 0x{rva:08X}U /* {nm} (0x{h:016X}) */')
    return '\n'.join(lines) + '\n'


def write_new(path, text):
    # Windows rename 和 POSIX link 都拒绝覆盖并发创建的同名文件。
    with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
        candidate = Path(tmp, 'candidate.h')
        candidate.write_bytes(text.encode('utf-8'))
        parse_header(candidate.read_text(encoding='utf-8'))
        if os.name == 'nt':
            os.rename(candidate, path)
        else:
            os.link(candidate, path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--check', action='store_true', help='只读比较项目头文件（默认）')
    mode.add_argument('--output', type=Path, help='另存候选表到不存在的新路径')
    args = parser.parse_args()
    if args.output and os.path.lexists(args.output):
        parser.error(f'输出文件已存在，拒绝覆盖: {args.output}')
    try:
        candidate = generate()
        generated = parse_header(candidate)
        if args.output:
            write_new(args.output, candidate)
            print(f'已生成候选表 {args.output}，共 {len(generated)} 项；项目头文件未改动')
        else:
            current = parse_header(Path(OUT_H).read_text(encoding='utf-8'))
            changed = [name for name in sorted(current.keys() | generated.keys())
                       if current.get(name) != generated.get(name)]
            if changed:
                raise ValueError('Native 映射与现有头文件不同: ' + ', '.join(changed))
            print(f'[PASS] {len(generated)} 个 Native 宏及其地址一致，已覆盖源码依赖')
    except (OSError, ImportError, ValueError, KeyError, TypeError) as exc:
        print(f'[FAIL] {exc}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
