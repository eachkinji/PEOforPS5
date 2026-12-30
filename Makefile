# PEO PS5 (PPSA38500 01.002.001) 交叉编译构建文件
# 需在 Linux / WSL 环境下安装 ps5-payload-dev/sdk 并配置 PS5_PAYLOAD_SDK 环境变量

PS5_PAYLOAD_SDK ?= /opt/ps5-payload-sdk
PEO_VERSION     ?= v1.51.0
export PEO_VERSION

# 1) 驻留模块 (运行于 GTA VI 进程 0x9300400000，无 libc 依赖)
RES_CC      ?= clang
RES_LD      ?= ld.lld
RES_CFLAGS  := -target x86_64-unknown-freebsd11 -O2 -fPIC -fvisibility=hidden \
               -ffreestanding -fno-builtin -fno-stack-protector -fno-exceptions \
               -fno-asynchronous-unwind-tables -mno-red-zone -Wall -Wextra \
               -Wno-unused-parameter -DPEO_VERSION_STR=\"$(PEO_VERSION)\" \
               -Isrc/common -Isrc/resident
RES_LDFLAGS := -shared -Bsymbolic --pack-dyn-relocs=relr --no-undefined \
               -z max-page-size=0x1000 -T src/resident/resident.ld

RES_SRCS := \
    src/resident/crt_mini.c \
    src/resident/law_events.c \
    src/resident/law_dispatch.c \
    src/resident/crime_reports.c \
    src/resident/crime_group.c \
    src/resident/patrol_progress.c \
    src/resident/crime_evidence.c \
    src/resident/police_assignment.c \
    src/resident/dispatch_radio.c \
    src/resident/game_api.c \
    src/resident/engine_patches.c \
    src/resident/mod_callvcpd.c \
    src/resident/mod_duty.c \
    src/resident/duty_takeover.c \
    src/resident/duty_music.c \
    src/resident/duty_uniform.c \
    src/resident/duty_look.c \
    src/resident/duty_dispatch.c \
    src/resident/duty_field.c \
    src/resident/duty_fleet.c \
    src/resident/mod_police_ai.c \
    src/resident/mod_callouts.c \
    src/resident/callout_scene.c \
    src/resident/duty_evidence.c \
    src/resident/mod_npc_crime.c \
    src/resident/crime_search.c \
    src/resident/crime_traffic.c \
    src/resident/mod_pursuit.c \
    src/resident/pursuit_intercept.c \
    src/resident/pursuit_roadblock.c \
    src/resident/arrest_scene.c \
    src/resident/mod_arrest.c \
    src/resident/mod_gang_hit.c \
    src/resident/mod_hud_gfx.c \
    src/resident/mod_phone_audio.c \
    src/resident/bodycam.c \
    src/resident/vehicle_cam.c \
    src/resident/mod_fpv.c \
    src/resident/mod_interact_call.c \
    src/resident/mod_phone_ui.c \
    src/resident/entry.c

RES_OBJS := $(patsubst src/resident/%.c,build/resident/%.o,$(RES_SRCS))
RES_ELF  := build/peo_resident.elf
RES_HDR  := build/peo_resident_embed.h

# 2) 宿主注入器 (PS5 Payload ELF，通过 pldmgr 加载)
LOADER_CC     := $(PS5_PAYLOAD_SDK)/bin/prospero-clang
LOADER_CFLAGS := -O2 -Wall -Wextra -Wno-unused-parameter -DPEO_VERSION_STR=\"$(PEO_VERSION)\" \
                 -Isrc/common -Isrc/loader -Ibuild
LOADER_SRCS   := \
    src/radio/radio_db.c \
    src/radio/radio_timeline.c \
    src/radio/radio_service.c \
    src/loader/ps5dbg.c \
    src/loader/relr.c \
    src/loader/config_ini.c \
    src/loader/phone_files.c \
    src/loader/phone_install.c \
    src/loader/hud_packs.c \
    src/loader/web_ui.c \
    src/loader/main.c
RADIO_CXX_SRCS := src/radio/rage_tracker.cpp src/radio/radio_tracker.cpp src/radio/radio_live.cpp
RADIO_CXXFLAGS := -std=c++17 -fno-rtti -fno-exceptions -fno-threadsafe-statics -fno-use-cxa-atexit
LOADER_OBJS   := $(patsubst src/%.c,build/%.o,$(LOADER_SRCS)) $(patsubst src/%.cpp,build/%.o,$(RADIO_CXX_SRCS))
LOADER_ELF    := build/PEO_PS5_$(PEO_VERSION).elf

.PHONY: all clean resident loader syntax-check loader-check test

all: $(LOADER_ELF)

resident: $(RES_ELF)

build/resident/mod_gang_hit.o: src/resident/mod_gang_hit.h src/resident/gang_evac.h src/resident/gang_air.h src/resident/gang_kidnap.h src/resident/gang_hold.h
build/resident/mod_hud_gfx.o: src/resident/mod_hud_gfx.h src/resident/hud_atlas_dds.h \
    src/resident/hud_radio.h src/resident/hud_radio_pages.h src/resident/hud_radio_font.h \
    src/resident/hud_radio_card.h src/resident/hud_radio_style.h src/resident/hud_radio_voices.h \
    src/resident/hud_radio_board.h src/resident/hud_radio_roster.h src/resident/hud_radio_signal.h \
    src/resident/hud_dispatch.h src/resident/duty_font_dds.h src/common/peo_radio.h
build/resident/entry.o: src/resident/radio_case.h src/common/peo_radio.h
build/resident/mod_npc_crime.o: src/resident/mod_npc_crime.h src/resident/crime_search.h src/resident/crime_traffic.h
build/resident/%.o: src/resident/%.c src/common/ps5_offsets.h src/common/ps5_natives.h src/common/peo_ipc.h src/common/peo_phone.h src/common/peo_gang_phase.h src/common/peo_gang_factions.h src/common/peo_gang_weapons.h
	@mkdir -p build/resident
	$(RES_CC) $(RES_CFLAGS) -MMD -MP -c $< -o $@

$(RES_ELF): $(RES_OBJS) src/resident/resident.ld
	@mkdir -p build
	$(RES_LD) $(RES_LDFLAGS) $(RES_OBJS) -o $@
	@ls -lh $@

$(RES_HDR): $(RES_ELF) tools/embed_elf.py tools/resident_budget.py
	python3 tools/embed_elf.py $(RES_ELF) $(RES_HDR)

build/phone_bundle.h: phone tools/phone_bundle.py Makefile
	python3 tools/phone_bundle.py --version "$(PEO_VERSION)"

build/loader/main.o: build/phone_bundle.h src/loader/script_sample.h
build/loader/hud_packs.o: src/resident/duty_font_dds.h src/resident/hud_radio_font.h
build/radio/radio_timeline.o: src/radio/radio_intel.h

build/radio/%.o: src/radio/%.c src/common/peo_radio.h
	@mkdir -p build/radio
	$(LOADER_CC) $(LOADER_CFLAGS) -MMD -MP -c $< -o $@

build/radio/%.o: src/radio/%.cpp src/common/peo_radio.h
	@mkdir -p build/radio
	$(LOADER_CC) $(LOADER_CFLAGS) $(RADIO_CXXFLAGS) -MMD -MP -c $< -o $@

build/loader/%.o: src/loader/%.c $(RES_HDR) src/common/ps5_offsets.h src/common/peo_ipc.h src/common/peo_phone.h src/common/peo_gang_phase.h src/common/peo_gang_factions.h src/common/peo_gang_weapons.h
	@mkdir -p build/loader
	$(LOADER_CC) $(LOADER_CFLAGS) -MMD -MP -c $< -o $@

$(LOADER_ELF): $(LOADER_OBJS)
	$(LOADER_CC) $(LOADER_CFLAGS) $(LOADER_OBJS) -o $@ -lpthread -lkernel_sys
	@ls -lh $@

# 驻留模块无需 PS5 SDK，宿主检查需要 SDK 和内嵌镜像。
syntax-check:
	$(RES_CC) $(RES_CFLAGS) -fsyntax-only $(RES_SRCS)

loader: $(LOADER_ELF)

loader-check: $(RES_HDR) build/phone_bundle.h
	$(LOADER_CC) $(LOADER_CFLAGS) -fsyntax-only $(LOADER_SRCS)
	$(LOADER_CC) $(LOADER_CFLAGS) $(RADIO_CXXFLAGS) -fsyntax-only $(RADIO_CXX_SRCS)

test:
	python3 tools/verify_project.py
	python3 tools/run_tests.py
	python3 tools/test_phone_bundle.py
	python3 tools/test_radio_assets.py
	python3 tools/test_resident_budget.py
	python3 tools/test_watch_ps5.py

.PHONY: radio-replay
radio-replay:
	python3 tools/test_radio_replay.py "$(RADIO_DB)"

FRUITBASKET_DIR ?= ../FruitBasket
export FRUITBASKET_DIR := $(abspath $(FRUITBASKET_DIR))
export PS5_PAYLOAD_SDK
.PHONY: phone phone-test phone-layout phone-preview phone-check
phone: PHONE_GOAL := all
phone-test: PHONE_GOAL := test
phone-layout: PHONE_GOAL := layout
phone phone-test phone-layout:
	@test -f "$(FRUITBASKET_DIR)/sdk/app.mk" || { echo "Set FRUITBASKET_DIR to FruitBasket v0.3.7"; exit 1; }
	@set -e; apps="$$(python3 tools/phone_bundle.py --list)"; for app in $$apps; do \
		$(MAKE) -C phone/$$app FRUITBASKET_DIR="$(abspath $(FRUITBASKET_DIR))" $(PHONE_GOAL); \
	done

phone-check: all
	python3 tools/test_phone.py

phone-preview: phone-layout
	python3 tools/preview_phone.py

-include $(RES_OBJS:.o=.d) $(LOADER_OBJS:.o=.d)

clean:
	rm -rf build
