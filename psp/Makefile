# Source-only export build. Asset identity comes from checksum metadata.
# Release audits check specific data boundaries: inventoried external data symbols
# must use BSS storage, and excluded generated includes must not be dependencies.
# The audits also verify source/module bindings.
TARGET = jgrview
.DEFAULT_GOAL := all
# GNU Make's wildcard order depends on the locale. Sort the object inputs so
# fresh checkouts link the same executable on different build machines.
GAME_SOURCES = $(filter-out $(wildcard src/portable_*.c) src/startup_module.c,$(sort $(wildcard src/*.c))) src/portable_assets.c src/portable_bundle.c src/portable_startup_cache.c
OBJS = $(patsubst %.c,%.o,$(GAME_SOURCES))
OBJS += src/savedata_imports.o
DIAGNOSTICS ?= 0
FPS_LOGGING ?= 0
VIEW_CAPTURE ?= 0
VIEW_DIAGNOSTIC ?= 0
DEVICE_SETUP ?= 1
# Development entry points can opt into recording independently of detailed clocks.
RUNTIME_REPORTS ?= $(if $(filter 1,$(DIAGNOSTICS) $(FPS_LOGGING) $(VIEW_CAPTURE) $(VIEW_DIAGNOSTIC)),1,0)
ifeq ($(RUNTIME_REPORTS),0)
GAME_SOURCES := $(filter-out src/crash.c src/hang.c src/release_report.c,$(GAME_SOURCES))
endif
# An explicit release entry point cannot inherit a previous probe command or
# environment override. .portable-config rebuilds objects when these change.
.PHONY: release
release:
	$(MAKE) all RUNTIME_REPORTS=0 DIAGNOSTICS=0 FPS_LOGGING=0 VIEW_CAPTURE=0 VIEW_DIAGNOSTIC=0 DEVICE_SETUP=1 INSTALLER_DEVELOPMENT=0 JGR_EXTRA_CFLAGS=

# Keep the diagnostic objects, generated source fingerprint and packaged game
# separate so a hardware capture build never replaces the release EBOOT.
VIEW_BUILD = ../build/$@
GRIND_TRIAL_FLAGS := -DJGR_SAVINGS_PROBE=1 -DJGR_GRIND_PROBE=1 -DJGR_GRIND_FOCUS=1 -DJGR_GRIND_LOD_TRIALS=1 -DJGR_GRIND_VIEW_TRIALS=1
GRIND_ME_TARGETS := grind-me-diagnostic grind-me-cadence-diagnostic
GRIND_TRIAL_TARGETS := grind-texture-diagnostic grind-route-diagnostic grind-frame-cost-diagnostic grind-view-diagnostic $(GRIND_ME_TARGETS)
grind-texture-diagnostic: GRIND_TRIAL_TITLE := JGR - Grind Building Textures
grind-texture-diagnostic: GRIND_TRIAL_FLAGS := -DJGR_GRIND_FOCUS=1 -DJGR_GRIND_FRAME_COST=1 -DJGR_GRIND_TOUR=1 -DJGR_GRIND_TEXTURE_TOUR=1
grind-route-diagnostic: GRIND_TRIAL_TITLE := JGR - Grind Square Route
grind-route-diagnostic: GRIND_TRIAL_FLAGS := -DJGR_GRIND_FOCUS=1 -DJGR_GRIND_FRAME_COST=1 -DJGR_GRIND_TOUR=1
grind-frame-cost-diagnostic: GRIND_TRIAL_TITLE := JGR - Grind Frame Cost
grind-frame-cost-diagnostic: GRIND_TRIAL_FLAGS := -DJGR_GRIND_FOCUS=1 -DJGR_GRIND_FRAME_COST=1
grind-view-diagnostic: GRIND_TRIAL_TITLE := JGR - Grind Square Diagnostics
grind-me-diagnostic: GRIND_TRIAL_TITLE := JGR - Grind ME Test
grind-me-cadence-diagnostic: GRIND_TRIAL_TITLE := JGR - Grind ME Cadence
$(GRIND_ME_TARGETS): GRIND_TRIAL_FLAGS += -DJGR_GRIND_ME_TRIALS=1
grind-me-cadence-diagnostic: GRIND_TRIAL_FLAGS += -DJGR_GRIND_ME_CADENCE_TRIALS=1
view-diagnostic: TEST_OPTIONS := FPS_LOGGING=0 VIEW_DIAGNOSTIC=1 JGR_EXTRA_CFLAGS=
$(GRIND_TRIAL_TARGETS): TEST_OPTIONS = FPS_LOGGING=1 VIEW_DIAGNOSTIC=0 JGR_EXTRA_CFLAGS="$(GRIND_TRIAL_FLAGS)" PSP_EBOOT_TITLE="$(GRIND_TRIAL_TITLE)"
love-attack-test: TEST_OPTIONS := FPS_LOGGING=0 VIEW_DIAGNOSTIC=0 JGR_EXTRA_CFLAGS="-DJGR_LOVE_ATTACK_TEST=1" PSP_EBOOT_TITLE="JGR - Love Attack Test"
.PHONY: view-diagnostic $(GRIND_TRIAL_TARGETS) love-attack-test
view-diagnostic $(GRIND_TRIAL_TARGETS) love-attack-test:
	mkdir -p "$(VIEW_BUILD)/psp" "$(VIEW_BUILD)/decompile/tools"
	rsync -a --delete --exclude='*.o' --exclude='*.d' --exclude='*.su' --exclude='*.elf' --exclude='*.prx' --exclude='generated/' --exclude='crash_build.inc' --exclude='portable_asset_identity.h' src tools "$(VIEW_BUILD)/psp/"
	cp -p Makefile crash_handler_license.txt "$(VIEW_BUILD)/psp/"
	cp -p ../decompile/tools/crash_build_id.py "$(VIEW_BUILD)/decompile/tools/"
	ln -sfn ../../tools "$(VIEW_BUILD)/tools"
	ln -sfn ../../icon "$(VIEW_BUILD)/icon"
	ln -sfn ../../LICENSE "$(VIEW_BUILD)/LICENSE"
	ln -sfn ../../THIRD_PARTY_NOTICES.md "$(VIEW_BUILD)/THIRD_PARTY_NOTICES.md"
	$(if $(filter $(GRIND_TRIAL_TARGETS) love-attack-test,$@),cd "$(VIEW_BUILD)" && patch -s -f -p1 < tools/portable/patches/grind-square-test.patch)
	$(MAKE) -C "$(VIEW_BUILD)/psp" all RUNTIME_REPORTS=1 DIAGNOSTICS=0 VIEW_CAPTURE=0 DEVICE_SETUP=1 INSTALLER_DEVELOPMENT=0 $(TEST_OPTIONS)
# Incomplete installer plans are permitted only for local converter development.
INSTALLER_DEVELOPMENT ?= 0
REPLAY_PROFILE ?= native-v1
NATIVE_REPLAY_IDENTITY ?= ../tools/portable/native_replay_identity.json
REPLAY_PROFILE_ARGS = --replay-profile $(REPLAY_PROFILE) $(if $(filter native-v1,$(REPLAY_PROFILE)),--native-identity "$(NATIVE_REPLAY_IDENTITY)")
REPLAY_PROFILE_INPUTS = ../tools/portable/replay_identity.py $(if $(filter native-v1,$(REPLAY_PROFILE)),$(NATIVE_REPLAY_IDENTITY))
CFLAGS = -O2 -G0 -Wall -std=gnu99 -ffp-contract=off -g
CFLAGS += -fstack-usage -Werror=frame-larger-than=24576 -MMD -MP
CFLAGS += -DJGR_DIAGNOSTICS=$(DIAGNOSTICS) -DJGR_FPS_LOGGING=$(FPS_LOGGING) -DJGR_PORTABLE_ASSETS=1
CFLAGS += -DJGR_RUNTIME_REPORTS=$(RUNTIME_REPORTS)
CFLAGS += -DJGR_VIEW_CAPTURE=$(VIEW_CAPTURE)
ifeq ($(VIEW_DIAGNOSTIC),1)
CFLAGS += -DJGR_VIEW_DIAGNOSTIC=1
endif
CFLAGS += -DJGR_DEVICE_SETUP=0 -DJGR_BUNDLED_RUNTIME=$(DEVICE_SETUP)
CFLAGS += -include src/portable_assets.h -include src/runtime_optimizations.h $(JGR_EXTRA_CFLAGS)
ifeq ($(RUNTIME_REPORTS),0)
# The firmware finds module metadata, exports and the save-hash import record
# of src/savedata_imports.S by section, without C references.
CFLAGS += -ffunction-sections -fdata-sections
LDFLAGS += -Wl,--gc-sections,--undefined=__library_exports,--undefined=module_info,--undefined=jgr_savedata_imports
endif
src/savedata_imports.o: src/savedata_imports.S
	$(CC) $(filter-out -include src/portable_assets.h src/runtime_optimizations.h,$(CFLAGS)) -c $< -o $@
src/main.o: CFLAGS += -Werror=frame-larger-than=12288
src/audio_job.o src/reverb_job.o: CFLAGS += -fno-builtin
LDFLAGS += -Wl,--wrap=sceGeListUpdateStallAddr,--wrap=sceGuGetMemory
LDFLAGS += -Wl,--wrap=sceKernelAllocPartitionMemory
ifneq ($(filter -DJGR_GPU_REPLAY=1,$(JGR_EXTRA_CFLAGS)),)
LDFLAGS += -Wl,--wrap=sceGuDrawArray,--wrap=sceGuCallList
endif
LIBS = -lpspgum -lpspgu -lpspaudiolib -lpspaudio -lpsppower -lm
BUILD_PRX = 1
PSP_FW_VERSION = 660
PSP_LARGE_MEMORY = 0
EXTRA_TARGETS = EBOOT.PBP
SFOFLAGS = -s DISC_ID=JGRV00001
PSP_EBOOT_TITLE = JGR Portable
PSP_EBOOT_ICON ?= ../icon/ICON0.png
PSP_EBOOT_PIC1 ?= ../icon/PIC1.png
ifeq ($(DEVICE_SETUP),1)
GAME_SOURCES += src/startup_module.c
LDFLAGS += -Wl,--wrap=__libcglue_init
PSP_EBOOT = game-preview.PBP
install.recipe: ../tools/portable/install_plan.py ../tools/portable/asset_catalog.json ../tools/portable/raw_assets.json ../tools/portable/mission_sets.json ../tools/portable/tables_recipes.py ../tools/portable/resource_recipes.py ../tools/portable/misc_recipes.py ../tools/portable/model_recipes.py ../tools/portable/model_lighting.py ../tools/portable/model_jobs.json ../tools/portable/world_recipes.py ../tools/portable/scene_recipes.py ../tools/portable/graffiti_recipes.py ../tools/portable/replay_recipes.py ../tools/portable/capture_jobs.json $(wildcard src/portable_tables*.inc) .portable-config
	python3 ../tools/portable/install_plan.py --out $@ --report install-coverage.json --replace $(REPLAY_PROFILE_ARGS) $(if $(filter 1,$(INSTALLER_DEVELOPMENT)),--development,)
runtime-notices.txt: ../LICENSE ../THIRD_PARTY_NOTICES.md crash_handler_license.txt ../tools/portable/notices/Pillow-11.3.0.txt ../tools/portable/notices/FreeBSD-sort.txt ../tools/portable/notices/Flycast-hardware.txt ../tools/portable/notices/Flycast-GPL-2.0.txt ../tools/portable/notices/Newlib-4.5.0.txt ../tools/portable/notices/PSPSDK.txt ../tools/portable/notices/PSPSDK-savedata.txt ../tools/portable/notices/libmecore-2.0.1.txt
	cat $^ > $@
CRASH_HELPER = $(if $(filter 1,$(RUNTIME_REPORTS)),jgr_crash.prx)
portable_helpers.psar: .setup/jgrsetup.prx jgr_me.prx $(CRASH_HELPER) jgr_jpeg.prx runtime-notices.txt install.recipe ../tools/portable/bundle.py
	python3 ../tools/portable/bundle.py --me jgr_me.prx $(if $(CRASH_HELPER),--crash $(CRASH_HELPER)) --jpeg jgr_jpeg.prx --notice runtime-notices.txt --recipe install.recipe --converter .setup/jgrsetup.prx --out $@
.PHONY: converter_module_force
.setup/jgrsetup.prx: converter_module_force src/portable_asset_identity.h src/crash_build.inc
	python3 ../tools/portable/build_device_setup.py --psp . --module-only $(if $(filter 1,$(RUNTIME_REPORTS)),--reports)
EBOOT.PBP: jgrview.prx PARAM.SFO portable_helpers.psar ../tools/portable/build_device_setup.py ../tools/portable/public_review.py $(wildcard src/portable_*.c src/portable_*.h src/portable_*.inc) src/source_fmac.h src/source_float_fast.h src/stage_texture_usage.inc .portable-config
	python3 ../tools/portable/build_device_setup.py --psp . --bundle portable_helpers.psar --out $@ --icon0 "$(PSP_EBOOT_ICON)" --pic1 "$(PSP_EBOOT_PIC1)"
endif
PSPSDK = $(shell psp-config --pspsdk-path)
$(OBJS): Makefile src/portable_asset_identity.h src/runtime_optimizations.h .portable-config
src/portable_asset_identity.h: ../tools/portable/package.py ../tools/portable/asset_catalog.json $(REPLAY_PROFILE_INPUTS) .portable-config
	python3 ../tools/portable/package.py identity --catalog ../tools/portable/asset_catalog.json --out $@ $(REPLAY_PROFILE_ARGS)
install.recipe: ../tools/portable/package.py $(REPLAY_PROFILE_INPUTS)
.PHONY: portable_config_force
.portable-config: portable_config_force
	@printf '%s\n' '$(CFLAGS) $(INSTALLER_DEVELOPMENT) $(REPLAY_PROFILE) $(NATIVE_REPLAY_IDENTITY) $(PSP_EBOOT_ICON) $(PSP_EBOOT_PIC1)' | cmp -s - $@ || printf '%s\n' '$(CFLAGS) $(INSTALLER_DEVELOPMENT) $(REPLAY_PROFILE) $(NATIVE_REPLAY_IDENTITY) $(PSP_EBOOT_ICON) $(PSP_EBOOT_PIC1)' > $@
all: jgr_me.prx $(if $(filter 1,$(RUNTIME_REPORTS)),jgr_crash.prx) jgr_jpeg.prx
jgr_jpeg.prx: tools/jpegprx/main.c tools/jpegprx/decoder.c tools/jpegprx/heap.S tools/jpegprx/exports.exp tools/jpegprx/Makefile src/graffiti_jpeg.h src/graffiti_library.h src/graffiti_texture_size.h
	$(MAKE) -C tools/jpegprx
	cp tools/jpegprx/jgr_jpeg.prx $@
jgr_me.prx: tools/meprx/main.c tools/meprx/power.inc tools/meprx/me_stub.S tools/meprx/exports.exp tools/meprx/Makefile src/me_shared.h src/me_protocol.h src/me_handoff.h src/me_work.h src/me_queue.h
	$(MAKE) -C tools/meprx
	cp tools/meprx/jgr_me.prx $@
jgr_crash.prx: tools/crashprx/main.c tools/crashprx/profile.inc tools/crashprx/exports.exp tools/crashprx/exception.S tools/crashprx/Makefile src/crash_shared.h src/geometry_probe_shared.h
	$(MAKE) -C tools/crashprx
	cp tools/crashprx/jgr_crash.prx $@
.PHONY: crash_build_force
src/crash_build.inc: crash_build_force
	python3 ../decompile/tools/crash_build_id.py "$(CFLAGS)"
src/crash.o: src/crash_build.inc
PARAM.SFO EBOOT.PBP: Makefile
include $(PSPSDK)/lib/build.mak
$(sort EBOOT.PBP $(PSP_EBOOT)): $(filter-out NULL,$(PSP_EBOOT_ICON) $(PSP_EBOOT_PIC1))
-include $(OBJS:.o=.d)

src/portable_stage_derived.o: src/portable_stage_derived.h src/portable_stage_visibility.inc src/stage_texture_usage.inc

src/portable_stage_props.o: src/portable_stage_props.h src/portable_stage.h src/portable_models.h

src/portable_tables_cached.o: src/portable_tables.h
src/portable_scene_convert.o: src/portable_scene_convert.h src/portable_disc.h
src/portable_graffiti_convert.o: src/portable_graffiti_convert.h src/portable_disc.h

src/portable_grind_convert.o: src/portable_grind_convert.h src/portable_stage.h
src/portable_roster_convert.o: src/portable_roster_convert.h src/portable_roster_anim.inc src/portable_scratch.h
src/portable_bubble.o: src/portable_bubble.h src/portable_models.h

src/portable_mission_cast.o: src/portable_mission_cast.h src/portable_disc.h

src/portable_people_convert.o: src/portable_people_convert.h src/portable_disc.h
src/portable_replay_demo_table.o: src/portable_replay_demo_table.h src/portable_replay_demo_table_data.inc src/portable_tables.h
