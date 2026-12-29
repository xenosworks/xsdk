# Builds the SDK library and the test title. Run inside WSL Debian.

# The toolchain tools/toolchain/build.sh builds.
TOOLCHAIN ?= $(HOME)/xsdk-gcc/bin/powerpc-xsdk-elf-
# Its PREFIX, for the CMake builds below.
XSDK_TOOLCHAIN := $(abspath $(TOOLCHAIN:%/bin/powerpc-xsdk-elf-=%))
CC := $(TOOLCHAIN)gcc
CXX := $(TOOLCHAIN)g++
AR := $(TOOLCHAIN)ar
OBJDUMP := $(TOOLCHAIN)objdump
SIZE := $(TOOLCHAIN)size
PYTHON ?= python3
HOST_CC ?= gcc

BUILD := build

WARNINGS := -Wall -Wextra -Werror
CFLAGS := -mcpu=cell -fno-pic -std=gnu17 -O2 -g $(WARNINGS) -Iinclude -MMD -MP
CXXFLAGS := -mcpu=cell -fno-pic -std=c++23 -O2 -g $(WARNINGS) -Iinclude -MMD -MP
HOST_CFLAGS := -std=gnu17 -O2 -g $(WARNINGS) -fPIC -Iinclude -MMD -MP
ASFLAGS := -mcpu=cell -Wa,-mregnames -Iinclude -MMD -MP
LDFLAGS := -static -nostdlib -T src/xsdk.ld
# libxsdk.a after libstdc++: what libstdc++ calls that xsdk replaces in newlib, rename among them, comes from xsdk.
LIBS := -Wl,--start-group -lstdc++ $(BUILD)/libxsdk.a -lc -lm -lgcc -Wl,--end-group

SDK_SOURCES := src/start.c src/log.c src/sbrk.c src/memalign.c src/thread.c src/file.c src/path.c src/dir.c \
	src/pthread.c src/lock.c src/reent.c src/time.c src/sysconf.c src/entropy.c src/exit.c src/gpu.c \
	src/gpu_setup.c src/gpu_resolve.c src/gpu_draw.c src/gpu_constants.c src/gpu_tiles.c src/display.c src/shader.c \
	src/microcode.c src/texture.c src/texture_layout.c src/tiled.c src/present.c src/splash.c src/copy.c src/socket.c \
	src/netdb.c src/net.c src/launch.c src/libgen.c src/xam.c src/save.c src/system_ui.c src/semaphore.c src/mman.c \
	src/jit.c src/system.c src/terminate.c src/text.c src/audio.c src/fnmatch.c src/exfat.c src/exfat_format.c
# xost's compiler, in the SDK for titles and built for the PC as libxsc.so for the shader tools.
XSC_SOURCES := src/xsc_memory.c src/xsc_spirv.c src/xsc_resolve.c src/xsc_unroll.c src/xsc_encode.c src/xsc_container.c \
	src/xsc_program.c src/xsc_optimize.c src/xsc_lower.c src/xsc_lower_block.c src/xsc_lower_matrix.c \
	src/xsc_lower_glsl.c src/xsc_lower_stage.c src/xsc_lower_vertex.c src/xsc_lower_fragment.c src/xsc_lower_loop.c \
	src/xsc_lower_flow.c src/xsc_lower_sample.c src/xsc_inline.c src/xsc_switch.c src/xsc_ssa.c src/xsc_compile.c
SDK_SOURCES += $(XSC_SOURCES)
XSC_HEADERS := include/xsdk/xsc.h src/xsc_private.h src/xsc_lower.h
# The compiler's version, xsdk_xsc_version(): a hash of its sources, line endings aside, so a changed compiler keeps
# what it compiles apart from what an older one did.
XSC_VERSION := $(shell cat $(XSC_SOURCES) $(XSC_HEADERS) | tr -d '\r' | sha256sum | cut -c1-16)
IMPORT_NAMES := $(shell $(PYTHON) tools/gen_imports.py --list imports/imports.txt)
IMPORT_SOURCES := $(IMPORT_NAMES:%=$(BUILD)/imports/%.S)
SDK_OBJECTS := $(patsubst src/%,$(BUILD)/sdk/%.o,$(basename $(SDK_SOURCES))) $(IMPORT_NAMES:%=$(BUILD)/imports/%.o)
# A plugin's runtime and the kernel's imports, all a plugin links (cmake/xsdk.cmake, xsdk_add_plugin), with no floating
# point or VMX: the kernel may run a plugin's code in a DPC, which saves neither (xcn:docs/INTERNALS.md:122-124).
PLUGIN_CFLAGS := $(CFLAGS) -msoft-float -mno-altivec -fno-tree-loop-distribute-patterns
PLUGIN_OBJECTS := $(BUILD)/plugin/plugin.o $(IMPORT_NAMES:%=$(BUILD)/imports/%.o)

TEST_SOURCES := tests/main.c tests/mode_from_name.c tests/test_image.c tests/test_memory.c tests/test_threads.c tests/test_placement.c \
	tests/test_pthread.c tests/test_clocks.c tests/test_kernel_entry.c tests/kernel_entry_check.S tests/test_files.c \
	tests/test_input.c tests/test_audio.c tests/audio_frame.c tests/test_cpp_objects.cpp tests/test_cpp_threads.cpp \
	tests/test_cpp_atomics.cpp tests/test_cpp_exceptions.cpp tests/test_cpp_unwind.cpp tests/test_fp_align.cpp \
	tests/test_cpp_chrono.cpp tests/test_cpp_filesystem.cpp \
	tests/test_cpp_format.cpp tests/test_gpu.c tests/test_present.c tests/test_splash.c tests/test_triangle.c tests/test_texture.c \
	tests/test_render.c tests/test_pacing.c tests/bar_scene.c tests/test_scale.c tests/test_constants.c \
	tests/test_indexed.c tests/test_depth.c tests/test_depth_clamp.c tests/test_raster.c tests/test_sampling.c \
	tests/test_anisotropy.c \
	tests/test_formats.c tests/test_upload.c tests/test_vertex.c tests/test_replay.c tests/test_registers.c \
	tests/test_copy.c tests/test_microcode.c tests/test_multisample.c tests/test_hiz.c tests/test_net.c \
	tests/test_interrupts.c tests/test_xsc.c tests/test_cube_volume.c tests/test_targets.c tests/test_resolve_rect.c \
	tests/test_visibility.c tests/test_tiles.c tests/test_instancing.c tests/test_indexed_reads.c tests/test_xam.c \
	tests/test_hlsl.c tests/test_text.c tests/test_system.c tests/test_objects.c tests/test_semaphore.c tests/test_thread_control.c tests/test_pages.c \
	tests/jit_pool.S tests/record_form_check.c tests/test_vector.c tests/vector_lane_check.c
TEST_OBJECTS := $(patsubst tests/%,$(BUILD)/tests/%.o,$(basename $(TEST_SOURCES)))
# The text checks compare what's drawn with the font's bits in src/text_font.h.
$(BUILD)/tests/test_text.o: CFLAGS += -Isrc
# The sync check counts the kernel's flushes through src/file_private.h.
$(BUILD)/tests/test_files.o: CFLAGS += -Isrc
# A title for listening to the audio frame layout on the console.
AUDIO_CHECK_SOURCES := tests/audio_check.c tests/audio_frame.c
AUDIO_CHECK_OBJECTS := $(patsubst tests/%,$(BUILD)/tests/%.o,$(basename $(AUDIO_CHECK_SOURCES)))
# Milestone 9's 10-minute pacing run, too long for the test title.
PACING_SOURCES := tests/pacing.c tests/bar_scene.c
PACING_OBJECTS := $(patsubst tests/%,$(BUILD)/tests/%.o,$(basename $(PACING_SOURCES)))
# Milestone 37's check, watched while the user opens the Guide.
GUIDE_CHECK_SOURCES := tests/guide_check.c tests/bar_scene.c
GUIDE_CHECK_OBJECTS := $(patsubst tests/%,$(BUILD)/tests/%.o,$(basename $(GUIDE_CHECK_SOURCES)))
# The mode changed while a title runs, with the Guide opened over each mode.
LIVE_MODE_OBJECTS := $(BUILD)/tests/probe_live_mode.o $(BUILD)/tests/bar_scene.o
MODE_CHECK_OBJECTS := $(BUILD)/tests/mode_check.o $(BUILD)/tests/bar_scene.o
# XAM's UI over a presenting title, unattended on the console: the title opens the keyboard and ends itself.
UI_CHECK_OBJECTS := $(BUILD)/tests/ui_check.o $(BUILD)/tests/bar_scene.o
# Milestone 51's check with a person at the console, under a title ID and name of its own, and the same title under a
# second, to see each keep its saves apart.
SAVE_CHECK_OBJECTS := $(BUILD)/tests/save_check.o $(BUILD)/tests/bar_scene.o
# Bring-up probes: titles that each answer one question on the console.
PROBES := probe_spin probe_print probe_cp probe_ring probe_interrupt probe_exports probe_engines probe_swap \
	probe_display probe_guide probe_resolve probe_triangle probe_vblank probe_720p probe_constants probe_mip_tail \
	probe_draw_after_resolve probe_pixel_rate probe_unroll probe_hiz probe_net probe_texel_rate probe_draw_cost \
	probe_gpu_draw_cost probe_fault probe_depth_export probe_queries probe_occlusion probe_objects probe_exec probe_query_memory \
	probe_audio probe_byterev probe_exfat_seam probe_exfat_write probe_mass_speed probe_dump_launch probe_hdd_security probe_storage_state probe_xam_exports probe_signin probe_profile_create probe_ui_starve probe_boot_frame probe_splash_fade probe_scaler480 probe_flip480 probe_set_mode probe_lb_seq probe_splash_lb probe_vblank_bits probe_gpu_steps probe_stall probe_downscale
# vulkan4xenon milestone 28's tries at the sample counts, a probe_occlusion_<try>.xex each, in the order to run them
# (results/2026-10-16-vulkan4xenon-milestone-28/builds.sh); outside all.
OCCLUSION_TRIES := registers viz_query reset reset_copy reset_event flush resolve no_counters group_all group_clock \
	group_shader_unit group_backend group_surface group_copy group_raster group_shader_state
# Milestone 40's probe, with its faulting instructions and the bar scene it presents while one faults.
PROBE_FAULT_OBJECTS := $(BUILD)/tests/probe_fault.o $(BUILD)/tests/probe_fault_sites.o $(BUILD)/tests/bar_scene.o
# The probe of where the command processor stops, presenting the bar scene.
PROBE_STALL_OBJECTS := $(BUILD)/tests/probe_stall.o $(BUILD)/tests/bar_scene.o $(BUILD)/tests/mode_from_name.o
PROBE_DOWNSCALE_OBJECTS := $(BUILD)/tests/probe_downscale.o $(BUILD)/tests/mode_from_name.o
# The probe of byte-reversed accesses, with its kernels in assembly.
PROBE_BYTEREV_OBJECTS := $(BUILD)/tests/probe_byterev.o $(BUILD)/tests/probe_byterev_kernels.o
# GCC's -O2 for PowerPC, which unrolls small loops only (gcc:common/config/rs6000/rs6000-common.cc:39-46).
UNROLL_O2_FLAGS := -munroll-only-small-loops -fno-rename-registers
UNROLL_LOOPS_OBJECTS := $(BUILD)/tests/unroll_loops_o2.o $(BUILD)/tests/unroll_loops_unrolled.o

.PHONY: all clean cmake_check cmake_check_break samples sample_breaks occlusion_tries tiles_probe loop_break_probes \
	instancing_probes cpu_probes xam_probes hiz_pass_probes msaa_probes skin_probe drive_probes system_probes launch_probes 	store_probes
# Keep the ELFs and objects that pattern rules build on the way to a .xex.
.SECONDARY:
# Milestone 77: the titles that load and check the exFAT module (docs/scope/77-exfat.md, step 3), and the formatter
# (step 5, and milestone 78's drive).
EXFAT_TITLES := exfat_load exfat_check exfat_check_hdd exfat_corrupt exfat_format

all: $(BUILD)/m55_check.xex $(BUILD)/splash_check.xex $(BUILD)/notify_check.xex $(BUILD)/xsdk_test.xex $(BUILD)/host/libxsc.so $(BUILD)/libxsdk_plugin.a \
	$(BUILD)/audio_check.xex $(BUILD)/pacing_test.xex \
	$(BUILD)/guide_check.xex $(BUILD)/probe_live_mode.xex $(BUILD)/mode_check.xex $(BUILD)/ui_check.xex $(BUILD)/save_check.xex $(BUILD)/save_check_t2.xex $(BUILD)/terminate_check.xex \
	$(BUILD)/launch_check.xex $(BUILD)/launch_target.xex $(PROBES:%=$(BUILD)/%.xex) \
	$(BUILD)/exfat.xex $(EXFAT_TITLES:%=$(BUILD)/%.xex)

# Configures CMake project $(1) in $(2) with this toolchain, afresh when $(2) was configured with another, whose
# compiler a configure would keep.
cmake_configure = cmake \
	$$(grep -qsF '_COMPILER "$(XSDK_TOOLCHAIN)/bin/' $(2)/CMakeFiles/*/CMake*Compiler.cmake || echo --fresh) \
	-S $(1) -B $(2) -G Ninja -DCMAKE_TOOLCHAIN_FILE=$(CURDIR)/cmake/xsdk.cmake -DXSDK_TOOLCHAIN=$(XSDK_TOOLCHAIN)

# A title built through cmake/xsdk.cmake, as CMake projects such as Dusklight build; needs CMake, Ninja and, for its
# HLSL, glslang-xenon (docs/GETTING_STARTED.md, section 4). cmake_check_break builds it into $(BUILD)/cmake_check_brk
# with its HLSL through xost's Windows glslang, Khronos's, which drops b# and i#, so its HLSL check fails.
cmake_check: $(BUILD)/libxsdk.a $(BUILD)/host/libxsc.so
	$(call cmake_configure,tests/cmake,$(BUILD)/cmake_check)
	cmake --build $(BUILD)/cmake_check

cmake_check_break: $(BUILD)/libxsdk.a $(BUILD)/host/libxsc.so
	$(call cmake_configure,tests/cmake,$(BUILD)/cmake_check_brk) \
		-DXSDK_GLSLANG=$(CURDIR)/xenos-toolchain/tools/glslang/bin/glslang.exe
	cmake --build $(BUILD)/cmake_check_brk

# The samples, each a CMake project built as a title's is, into build/samples/<sample>/<sample>.xex; sdl3 is built when
# SDL3_DIR names SDL-xenon's build. sample_breaks builds each one broken on purpose, into build/samples/<sample>_brk.
SAMPLES := hello triangle cube sound sdl3 template
SAMPLE_BREAKS := hello triangle cube sound sdl3
SDL3_DIR ?=
# Only sdl3 reads SDL3_DIR, so the others aren't to warn that they don't.
sample_build = $(call cmake_configure,samples/$(1),$(BUILD)/samples/$(2)) -DCMAKE_BUILD_TYPE=RelWithDebInfo \
	--no-warn-unused-cli $(if $(SDL3_DIR),-DSDL3_DIR=$(SDL3_DIR)) $(3) && cmake --build $(BUILD)/samples/$(2)

samples: $(BUILD)/libxsdk.a $(BUILD)/host/libxsc.so
	for sample in $(SAMPLES); do $(call sample_build,$$sample,$$sample) || exit 1; done

sample_breaks: $(BUILD)/libxsdk.a $(BUILD)/host/libxsc.so
	for sample in $(SAMPLE_BREAKS); do $(call sample_build,$$sample,$${sample}_brk,-DSAMPLE_BREAK=ON) || exit 1; done

$(BUILD)/%.xex: $(BUILD)/%.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py $< $@

$(BUILD)/xsdk_test.elf: $(TEST_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -Wl,-Map,$(BUILD)/xsdk_test.map -o $@ $(TEST_OBJECTS) $(LIBS)
	$(OBJDUMP) -d $@ | $(PYTHON) tools/xenia_scan.py

$(BUILD)/audio_check.elf: $(AUDIO_CHECK_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(AUDIO_CHECK_OBJECTS) $(LIBS)

$(BUILD)/pacing_test.elf: $(PACING_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(PACING_OBJECTS) $(LIBS)

$(BUILD)/guide_check.elf: $(GUIDE_CHECK_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(GUIDE_CHECK_OBJECTS) $(LIBS)

$(BUILD)/probe_live_mode.elf: $(LIVE_MODE_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(LIVE_MODE_OBJECTS) $(LIBS)

$(BUILD)/mode_check.elf: $(MODE_CHECK_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(MODE_CHECK_OBJECTS) $(LIBS)

$(BUILD)/ui_check.elf: $(UI_CHECK_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(UI_CHECK_OBJECTS) $(LIBS)

$(BUILD)/save_check.elf: $(SAVE_CHECK_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(SAVE_CHECK_OBJECTS) $(LIBS)

$(BUILD)/save_check.xex: $(BUILD)/save_check.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py --title-id 0x5853444D --title-name "xsdk save_check" $< $@

$(BUILD)/save_check_t2.xex: $(BUILD)/save_check.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py --title-id 0x5853444E --title-name "xsdk save_check 2" $< $@

# A calibration picture presented as a title presents, to see where the display puts the frame on each output; it
# shows the commit it was built from (CALIBRATION_BUILD names it otherwise). Outside all.
CALIBRATION_BUILD ?= xsdk $(shell git describe --always --dirty 2>/dev/null)
$(BUILD)/tests/calibration.o: CFLAGS += -Isrc -DCALIBRATION_BUILD='"$(CALIBRATION_BUILD)"'
$(BUILD)/tests/calibration.o: .FORCE

$(BUILD)/calibration.elf: $(BUILD)/tests/calibration.o $(BUILD)/tests/mode_from_name.o $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(BUILD)/tests/calibration.o $(BUILD)/tests/mode_from_name.o $(LIBS)

$(BUILD)/calibration.xex: $(BUILD)/calibration.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py --title-id 0x58534443 --title-name "xsdk calibration" $< $@

calibration: $(BUILD)/calibration.xex

.PHONY: calibration .FORCE
.FORCE:

# Milestone 56's launch round trip, each title under a title ID of its own; launch_check launches launch_target beside
# it, and tools/net_http.py serves launch_target for curl_check's.
$(BUILD)/launch_%.elf: $(BUILD)/tests/launch_%.o $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(BUILD)/tests/launch_$*.o $(LIBS)

$(BUILD)/launch_check.xex: $(BUILD)/launch_check.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py --title-id 0x58534452 --title-name "xsdk launch_check" $< $@

$(BUILD)/launch_target.xex: $(BUILD)/launch_target.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py --title-id 0x58534453 --title-name "xsdk launch_target" $< $@

$(BUILD)/probe_%.elf: $(BUILD)/tests/probe_%.o $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(BUILD)/tests/probe_$*.o $(LIBS)

$(BUILD)/probe_unroll.elf: $(BUILD)/tests/probe_unroll.o $(UNROLL_LOOPS_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(BUILD)/tests/probe_unroll.o $(UNROLL_LOOPS_OBJECTS) $(LIBS)

$(BUILD)/probe_ui_starve.elf: $(BUILD)/tests/probe_ui_starve.o $(BUILD)/tests/bar_scene.o $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(BUILD)/tests/probe_ui_starve.o $(BUILD)/tests/bar_scene.o $(LIBS)

$(BUILD)/probe_fault.elf: $(PROBE_FAULT_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(PROBE_FAULT_OBJECTS) $(LIBS)

$(BUILD)/probe_stall.elf: $(PROBE_STALL_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(PROBE_STALL_OBJECTS) $(LIBS)

$(BUILD)/probe_downscale.elf: $(PROBE_DOWNSCALE_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(PROBE_DOWNSCALE_OBJECTS) $(LIBS)

$(BUILD)/tests/probe_stall.o: CFLAGS += -Isrc
$(BUILD)/tests/probe_downscale.o: CFLAGS += -Isrc

$(BUILD)/probe_byterev.elf: $(PROBE_BYTEREV_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(PROBE_BYTEREV_OBJECTS) $(LIBS)

# probe_unroll's loops built both ways, its copy loop kept a loop rather than a call to memcpy.
$(BUILD)/tests/unroll_loops_o2.o: tests/unroll_loops.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(UNROLL_O2_FLAGS) -fno-tree-loop-distribute-patterns -DUNROLL_LOOPS=unroll_loops_o2 -c $< -o $@

$(BUILD)/tests/unroll_loops_unrolled.o: tests/unroll_loops.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -funroll-loops -fno-tree-loop-distribute-patterns -DUNROLL_LOOPS=unroll_loops_unrolled -c $< -o $@

occlusion_tries: $(OCCLUSION_TRIES:%=$(BUILD)/probe_occlusion_%.xex)

# Each try names itself to tests/probe_occlusion.c.
$(OCCLUSION_TRIES:%=$(BUILD)/tests/probe_occlusion_%.o): $(BUILD)/tests/probe_occlusion_%.o: tests/probe_occlusion.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -DOCCLUSION_TRY='"$*"' -c $< -o $@

# Milestone 44 step 1's tiling probe and its break builds, a probe_tiles_<break>.xex each, which must fail the check
# tests/probe_tiles.c names for it; outside all.
TILES_BREAKS := nopred flip nomove

tiles_probe: $(BUILD)/probe_tiles.xex $(TILES_BREAKS:%=$(BUILD)/probe_tiles_%.xex)

$(TILES_BREAKS:%=$(BUILD)/tests/probe_tiles_%.o): $(BUILD)/tests/probe_tiles_%.o: tests/probe_tiles.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -DTILES_BREAK='"$*"' -c $< -o $@

$(BUILD)/libxsdk.a: $(SDK_OBJECTS) | $(BUILD)/check/doloop_check.o $(BUILD)/check/record_form_check.o \
		$(BUILD)/check/vector_lane_check.o
	rm -f $@
	$(AR) rcs $@ $^

$(BUILD)/libxsdk_plugin.a: $(PLUGIN_OBJECTS)
	rm -f $@
	$(AR) rcs $@ $^

$(BUILD)/plugin/%.o: src/%.c
	@mkdir -p $(@D)
	$(CC) $(PLUGIN_CFLAGS) -c $< -o $@

# Milestone 77: the exFAT module, a plugin holding src/exfat.c (docs/scope/77-exfat.md, step 3), at its own base above
# the USB Ethernet plugin's image; the link fails where the image reaches the next system module (docs/GUIDE.md,
# "Plugins"). It links newlib's string routines and libgcc's 64-bit division, neither of which touches floating point;
# tools/check_plugin.py checks what came in.
EXFAT_MODULE_BASE := 0x91580000
EXFAT_MODULE_END := 0x91680000
EXFAT_MODULE_OBJECTS := $(BUILD)/plugin/exfat_module.o $(BUILD)/plugin/exfat.o

$(BUILD)/plugin/exfat_module.o: plugins/exfat/exfat_module.c
	@mkdir -p $(@D)
	$(CC) $(PLUGIN_CFLAGS) -c $< -o $@

$(BUILD)/exfat.elf: $(EXFAT_MODULE_OBJECTS) $(BUILD)/libxsdk_plugin.a src/xsdk_plugin.ld
	$(CC) -static -nostdlib -T src/xsdk_plugin.ld -Wl,--defsym=xsdk_plugin_base=$(EXFAT_MODULE_BASE) \
		-Wl,-Map,$(BUILD)/exfat.map -o $@ $(EXFAT_MODULE_OBJECTS) $(BUILD)/libxsdk_plugin.a -lc -lgcc
	$(OBJDUMP) -d $@ | $(PYTHON) tools/check_plugin.py
	@end=$$($(SIZE) -A -d $@ | awk '$$1 ~ /^\./ && NF == 3 && $$2 + $$3 > end { end = $$2 + $$3 } END { print end }'); \
	if [ "$$end" -ge $$(($(EXFAT_MODULE_END))) ]; then \
		printf 'exfat.elf ends at 0x%X, at or past %s\n' "$$end" $(EXFAT_MODULE_END) >&2; rm -f $@; exit 1; fi; \
	printf 'exfat.elf: image %s to 0x%X, below %s\n' $(EXFAT_MODULE_BASE) "$$end" $(EXFAT_MODULE_END)

$(BUILD)/exfat.xex: $(BUILD)/exfat.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py --dll $(EXFAT_MODULE_BASE) $< $@

# Milestone 77 step 4: the kernel patch that loads the module at boot, an xeBuild add-on for its 17559/bin
# (tools/exfat_patch.py). It checks every patched word against the 17559 kernel image, so it needs one and stays out
# of all: `make exfat_patch KERNEL_IMAGE=<path>`.
KERNEL_IMAGE ?= /mnt/z/networking-xbox/xboxkrnl.17559.exe
$(BUILD)/exfat.bin: plugins/exfat/kernel_patch.S tools/exfat_patch.py
	$(PYTHON) tools/exfat_patch.py --toolchain $(TOOLCHAIN) --kernel $(KERNEL_IMAGE) --build $(BUILD)/patch $< $@
.PHONY: exfat_patch
exfat_patch: $(BUILD)/exfat.bin

$(BUILD)/exfat_%.elf: $(BUILD)/tests/exfat_%.o $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(BUILD)/tests/exfat_$*.o $(LIBS)

# Milestone 78: the same checks on the drive's content partition, hdd:, which the NAND's module mounts.
$(BUILD)/tests/exfat_check_hdd.o: tests/exfat_check.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -DVOL='"hdd:"' -DDEV='"\\Device\\Harddisk0\\Partition1"' -c $< -o $@

# Counted loops end in bdnz only with gcc-xsdk.patch's rs6000_preferred_doloop_mode (milestone 52).
$(BUILD)/check/doloop_check.o: tests/doloop_check.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
	@$(OBJDUMP) -d $@ | grep -qw bdnz || { rm -f $@; echo "$(CC) ends counted loops without bdnz;" \
		"rebuild it with tools/toolchain/build.sh (milestone 52)" >&2; exit 1; }

# 64-bit values are tested whole, by cmpdi, only with gcc-xsdk.patch's *mov<mode>_internal2 (docs/PITFALLS.md).
$(BUILD)/check/record_form_check.o: tests/record_form_check.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
	@$(OBJDUMP) -d $@ | grep -qw cmpdi || { rm -f $@; echo "$(CC) tests 64-bit values by their low word;" \
		"rebuild it with tools/toolchain/build.sh (docs/PITFALLS.md)" >&2; exit 1; }

# Lanes of vectors stay off the stack (r1) only with gcc-xsdk.patch's vec_splat and altivec_dup (docs/PITFALLS.md).
$(BUILD)/check/vector_lane_check.o: tests/vector_lane_check.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
	@! $(OBJDUMP) -d $@ | grep -q 'r1[,)]' || { rm -f $@; echo "$(CC) moves a vector's lanes through the stack;" \
		"rebuild it with tools/toolchain/build.sh (docs/PITFALLS.md)" >&2; exit 1; }

$(IMPORT_SOURCES) &: imports/imports.txt tools/gen_imports.py
	$(PYTHON) tools/gen_imports.py imports/imports.txt $(BUILD)/imports

$(BUILD)/imports/%.o: $(BUILD)/imports/%.S
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/sdk/%.o: src/%.S
	@mkdir -p $(@D)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/sdk/%.o: src/%.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

# memcpy itself, so GCC mustn't turn its loops back into calls to memcpy.
$(BUILD)/sdk/copy.o: CFLAGS += -fno-builtin -fno-tree-loop-distribute-patterns

# xost folds constants in doubles, as Python does; a fused multiply-add rounds once and would differ.
$(XSC_SOURCES:src/%.c=$(BUILD)/sdk/%.o): CFLAGS += -ffp-contract=off
$(BUILD)/sdk/xsc_compile.o $(BUILD)/host/xsc_compile.o: $(XSC_SOURCES) $(XSC_HEADERS)
$(BUILD)/sdk/xsc_compile.o: CFLAGS += -DXSDK_XSC_SOURCE_HASH='"$(XSC_VERSION)"'
$(BUILD)/host/xsc_compile.o: HOST_CFLAGS += -DXSDK_XSC_SOURCE_HASH='"$(XSC_VERSION)"'

# The console probe of xost's compiler, from the shader pack Aurora's tools/build_glsl_pack.py wrote for Dusklight;
# outside all, as the pack is Dusklight's. probe_xsc_break has the fetch layout off, so it must fail.
XSC_PACK ?= ../dusklight-xenon/platforms/xenon/glsl_pack.c
XSC_REFUSED := xenos-toolchain/xsc/testdata/vk_frag_coord_depth.frag.spv \
	xenos-toolchain/xsc/testdata/vk_frag_depth_branch.frag.spv

$(BUILD)/probe/probe_xsc_programs.h: $(XSC_PACK) tools/gen_xsc_probe.py $(BUILD)/host/libxsc.so
	$(PYTHON) tools/gen_xsc_probe.py $(XSC_PACK) $@ $(XSC_REFUSED)

$(BUILD)/tests/probe_xsc.o: CFLAGS += -I$(BUILD)/probe
$(BUILD)/tests/probe_xsc.o: $(BUILD)/probe/probe_xsc_programs.h

$(BUILD)/tests/probe_xsc_break.o: tests/probe_xsc.c $(BUILD)/probe/probe_xsc_programs.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(BUILD)/probe -DXSC_PROBE_BREAK -c $< -o $@

# Milestone 45's probe of what xost's code costs the GPU, from the same pack, so outside all too.
$(BUILD)/probe/probe_shader_cost_programs.h: $(XSC_PACK) tools/gen_shader_cost_probe.py tools/gen_xsc_probe.py \
	tools/gen_triangle_shaders.py
	$(PYTHON) tools/gen_shader_cost_probe.py $(XSC_PACK) $@

$(BUILD)/tests/probe_shader_cost.o: CFLAGS += -I$(BUILD)/probe
$(BUILD)/tests/probe_shader_cost.o: $(BUILD)/probe/probe_shader_cost_programs.h

# Milestone 45 step 4's probe of which reads of constants at a0 the GPU gets wrong; outside all, for one question.
$(BUILD)/probe/probe_relative_constant_cases.h: tools/gen_relative_constant_probe.py tools/gen_xsc_probe.py \
	tools/gen_triangle_shaders.py
	$(PYTHON) tools/gen_relative_constant_probe.py $@

$(BUILD)/tests/probe_relative_constants.o: CFLAGS += -I$(BUILD)/probe
$(BUILD)/tests/probe_relative_constants.o: $(BUILD)/probe/probe_relative_constant_cases.h

# The probe of a0 in a pixel shader's code on the predicate, where vk_dynamic_if.frag hung the GPU; outside all too.
$(BUILD)/probe/probe_a0_predicated_cases.h: tools/gen_a0_predicated_probe.py tools/gen_xsc_probe.py \
	tools/gen_triangle_shaders.py
	$(PYTHON) tools/gen_a0_predicated_probe.py $@

$(BUILD)/tests/probe_a0_predicated.o: CFLAGS += -I$(BUILD)/probe
$(BUILD)/tests/probe_a0_predicated.o: $(BUILD)/probe/probe_a0_predicated_cases.h

# Milestone 48 step 5's probe of what the scalar unit does with mulsc and the other scalar forms; outside all too.
$(BUILD)/probe/probe_scalar_forms_cases.h: tools/gen_scalar_forms_probe.py tools/gen_xsc_probe.py \
	tools/gen_triangle_shaders.py
	$(PYTHON) tools/gen_scalar_forms_probe.py $@

$(BUILD)/tests/probe_scalar_forms.o: CFLAGS += -I$(BUILD)/probe
$(BUILD)/tests/probe_scalar_forms.o: $(BUILD)/probe/probe_scalar_forms_cases.h

# Milestone 46 step 1's probe of hardware loops, and its break builds, a probe_loop_break_<break>.xex each; outside all.
LOOP_BREAKS := nogate invert swap hoist noa0

$(BUILD)/probe/probe_loop_break_cases.h: tools/gen_loop_break_probe.py tools/gen_xsc_probe.py \
	tools/gen_triangle_shaders.py $(BUILD)/host/libxsc.so
	$(PYTHON) tools/gen_loop_break_probe.py $@

$(BUILD)/tests/probe_loop_break.o: CFLAGS += -I$(BUILD)/probe
$(BUILD)/tests/probe_loop_break.o: $(BUILD)/probe/probe_loop_break_cases.h

$(LOOP_BREAKS:%=$(BUILD)/tests/probe_loop_break_%.o): $(BUILD)/tests/probe_loop_break_%.o: tests/probe_loop_break.c \
	$(BUILD)/probe/probe_loop_break_cases.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(BUILD)/probe -DLOOP_BREAK_$(shell echo $* | tr a-z A-Z) -c $< -o $@

loop_break_probes: $(BUILD)/probe_loop_break.xex $(LOOP_BREAKS:%=$(BUILD)/probe_loop_break_%.xex)

# Milestone 47 step 1's probe of instancing, and its break builds, a probe_instancing_<break>.xex each; outside all.
# Step 5's case compiles xost's vk_instance_rate.vert with the PC's build of the compiler.
INSTANCING_BREAKS := nofloor pervtx nostep

$(BUILD)/probe/probe_instancing_cases.h: tools/gen_instancing_probe.py tools/gen_loop_break_probe.py \
	tools/gen_xsc_probe.py tools/gen_triangle_shaders.py xenos-toolchain/xsc/testdata/vk_instance_rate.vert.spv \
	$(BUILD)/host/libxsc.so
	$(PYTHON) tools/gen_instancing_probe.py $@

$(BUILD)/tests/probe_instancing.o: CFLAGS += -I$(BUILD)/probe
$(BUILD)/tests/probe_instancing.o: $(BUILD)/probe/probe_instancing_cases.h

$(INSTANCING_BREAKS:%=$(BUILD)/tests/probe_instancing_%.o): $(BUILD)/tests/probe_instancing_%.o: \
	tests/probe_instancing.c $(BUILD)/probe/probe_instancing_cases.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(BUILD)/probe -DINSTANCING_BREAK_$(shell echo $* | tr a-z A-Z) -c $< -o $@

instancing_probes: $(BUILD)/probe_instancing.xex $(INSTANCING_BREAKS:%=$(BUILD)/probe_instancing_%.xex)

# Milestone 52 step 1's probes of how bdnz counts CTR and of what atomics cost; outside all.
cpu_probes: $(BUILD)/probe_ctr.xex $(BUILD)/probe_atomics.xex

# Milestone 51 step 1's probe of XAM, presenting the bar scene while XAM's calls and dialogs run, and the same title
# under a second title ID, to see whether XAM keeps content apart by title; outside all.
PROBE_XAM_OBJECTS := $(BUILD)/tests/probe_xam.o $(BUILD)/tests/bar_scene.o

$(BUILD)/probe_xam.elf: $(PROBE_XAM_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(PROBE_XAM_OBJECTS) $(LIBS)

$(BUILD)/probe_xam_t2.xex: $(BUILD)/probe_xam.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py --title-id 0x5853444C $< $@

xam_probes: $(BUILD)/probe_xam.xex $(BUILD)/probe_xam_t2.xex

# Milestone 56 step 1's probe of XAM's loader, and the same title under a second title ID, each launching the other;
# outside all, as a launch ends the title making it.
launch_probes: $(BUILD)/probe_launch.xex $(BUILD)/probe_launch_t2.xex

$(BUILD)/probe_launch_t2.xex: $(BUILD)/probe_launch.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py --title-id 0x58534451 --title-name "xsdk probe_launch 2" $< $@

# Milestone 63 step 1's probe: version 1 renames version 2 over its own running .xex and launches it; outside all, as
# a launch ends the title making it.
store_probes: $(BUILD)/probe_replace.xex $(BUILD)/probe_replace_v2.xex

$(BUILD)/probe_replace.xex: $(BUILD)/probe_replace.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py --title-name "xsdk probe_replace 1" --version 0.0.0.1 $< $@

$(BUILD)/probe_replace_v2.xex: $(BUILD)/probe_replace.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py --title-name "xsdk probe_replace 2" --version 0.0.0.2 $< $@

# Milestone 63 step 3's check of tools/store_catalogue.py, on the PC, packing a .xex with a version.
.PHONY: store_catalogue_check
store_catalogue_check: $(BUILD)/probe_replace_v2.xex
	$(PYTHON) tests/check_store_catalogue.py $<

# Milestone 49 step 1's probe of what puts the hierarchical buffer right after a depth clear, with xsdk_test's
# hierarchical depth checks; outside all. xsdk_test_nohizpass leaves the pass out, so must fail "hiz: near and far drawn
# both ways over depth clears, less-than and greater-than, every pixel right", and likely "hiz: draws whose pixel shader
# writes depth are tested and leave depth by what it writes". Each links src/gpu_resolve.c built with the probe's hook
# ahead of libxsdk.a, standing in for the library's.
PROBE_HIZ_PASS_OBJECTS := $(BUILD)/tests/probe_hiz_pass.o $(BUILD)/tests/test_hiz.o \
	$(BUILD)/tests/gpu_resolve_hiz_pass.o

hiz_pass_probes: $(BUILD)/probe_hiz_pass.xex $(BUILD)/xsdk_test_nohizpass.xex

$(BUILD)/tests/gpu_resolve_hiz_pass.o: src/gpu_resolve.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -DXSDK_HIZ_PASS_PROBE=1 -c $< -o $@

$(BUILD)/tests/gpu_resolve_nohizpass.o: src/gpu_resolve.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -DXSDK_HIZ_PASS_PROBE=0 -c $< -o $@

$(BUILD)/probe_hiz_pass.elf: $(PROBE_HIZ_PASS_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(PROBE_HIZ_PASS_OBJECTS) $(LIBS)

$(BUILD)/xsdk_test_nohizpass.elf: $(TEST_OBJECTS) $(BUILD)/tests/gpu_resolve_nohizpass.o $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(TEST_OBJECTS) $(BUILD)/tests/gpu_resolve_nohizpass.o $(LIBS)

# Milestone 44 step 3's probe of multisampled formats, targets, sample places, depth resolves, hierarchical depth and
# rates, and step 4's of alpha to coverage; outside all. It links src/gpu_draw.c built with the probe's hooks ahead of
# libxsdk.a, standing in for the library's.
PROBE_MSAA_OBJECTS := $(BUILD)/tests/probe_msaa.o $(BUILD)/tests/gpu_draw_msaa.o

msaa_probes: $(BUILD)/probe_msaa.xex

$(BUILD)/tests/gpu_draw_msaa.o: src/gpu_draw.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -DXSDK_MSAA_PROBE -c $< -o $@

$(BUILD)/probe_msaa.elf: $(PROBE_MSAA_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(PROBE_MSAA_OBJECTS) $(LIBS)

# Milestone 50 step 5's probe of the skin break the console drew right; outside all. tests/probe_skin.patch goes on a
# copy of src/xsc_lower_block.c, built into the PC's compiler that makes the probe's lanex container and into the
# title, ahead of libxsdk.a, standing in for the library's.
SKIN_PROBE := $(BUILD)/skin_probe

skin_probe: $(BUILD)/probe_skin.xex

$(SKIN_PROBE)/xsc_lower_block.c: src/xsc_lower_block.c tests/probe_skin.patch
	@mkdir -p $(@D)
	patch -p1 --quiet -o $@ src/xsc_lower_block.c < tests/probe_skin.patch

$(SKIN_PROBE)/xsc_lower_block.o: $(SKIN_PROBE)/xsc_lower_block.c
	$(CC) $(CFLAGS) -Isrc -ffp-contract=off -c $< -o $@

$(SKIN_PROBE)/host/xsc_lower_block.o: $(SKIN_PROBE)/xsc_lower_block.c
	@mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc -ffp-contract=off -c $< -o $@

$(SKIN_PROBE)/libxsc.so: $(filter-out %/xsc_lower_block.o,$(XSC_SOURCES:src/%.c=$(BUILD)/host/%.o)) \
	$(SKIN_PROBE)/host/xsc_lower_block.o
	$(HOST_CC) -shared -o $@ $^

$(BUILD)/probe/probe_skin_shaders.h: tools/gen_skin_probe.py $(SKIN_PROBE)/libxsc.so \
	xenos-toolchain/xsc/testdata/hlsl/grid_skin_vs.hlsl.spv
	@mkdir -p $(@D)
	$(PYTHON) tools/gen_skin_probe.py $(SKIN_PROBE)/libxsc.so $@

$(BUILD)/tests/probe_skin.o: CFLAGS += -I$(BUILD)/probe
$(BUILD)/tests/probe_skin.o: $(BUILD)/probe/probe_skin_shaders.h

$(BUILD)/probe_skin.elf: $(BUILD)/tests/probe_skin.o $(SKIN_PROBE)/xsc_lower_block.o $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(BUILD)/tests/probe_skin.o $(SKIN_PROBE)/xsc_lower_block.o $(LIBS)

$(BUILD)/host/libxsc.so: $(XSC_SOURCES:src/%.c=$(BUILD)/host/%.o)
	$(HOST_CC) -shared -o $@ $^

$(BUILD)/host/%.o: src/%.c
	@mkdir -p $(@D)
	$(HOST_CC) $(HOST_CFLAGS) -ffp-contract=off -c $< -o $@

$(BUILD)/tests/%.o: tests/%.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/tests/%.o: tests/%.S
	@mkdir -p $(@D)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/tests/%.o: tests/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD)

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

# M55's bookkeeping on the host with kernel mocks; these do not replace the console checks.
.PHONY: m55_host_check
m55_host_check: $(BUILD)/host/m55_check
	$(BUILD)/host/m55_check

$(BUILD)/host/m55_check: tests/host_m55.c src/mman.c src/semaphore.c src/sbrk.c include/semaphore.h include/sys/mman.h include/xsdk/kernel.h
	@mkdir -p $(@D)
	$(HOST_CC) -std=gnu17 -O2 -g $(WARNINGS) -Iinclude -pthread \
		-Dmmap=xsdk_test_mmap -Dmunmap=xsdk_test_munmap -Dmprotect=xsdk_test_mprotect -Dsbrk=xsdk_test_sbrk \
		tests/host_m55.c src/mman.c src/semaphore.c src/sbrk.c -o $@

# Milestone 77's exFAT core on the host: the command line tests/exfat_host/run.py drives, and the harness itself,
# which needs mkfs.exfat, fsck.exfat, fuse-exfat and loop devices, so it runs as root in WSL.
EXFAT_HOST_SOURCES := tests/exfat_host/exfat_host.c src/exfat.c src/exfat_format.c
$(BUILD)/host/exfat_host: $(EXFAT_HOST_SOURCES) include/xsdk/exfat.h src/exfat_private.h src/exfat_upcase.h
	@mkdir -p $(@D)
	$(HOST_CC) -std=gnu17 -O2 -g $(WARNINGS) -Iinclude $(EXFAT_HOST_SOURCES) -o $@

.PHONY: exfat_check
exfat_check: $(BUILD)/host/exfat_host
	$(PYTHON) tests/exfat_host/run.py $<

# The splash's frames under XAM's notifications, held long enough to see and screenshot on the console.
$(BUILD)/splash_check.elf: $(BUILD)/tests/splash_check.o $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(BUILD)/tests/splash_check.o $(LIBS)

# Where XAM's notifications show over the title's frames, by the overlay's registers.
$(BUILD)/notify_check.elf: $(BUILD)/tests/notify_check.o $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(BUILD)/tests/notify_check.o $(LIBS)

# The same M55 checks without the GPU suite, for quick console and deliberate-break runs.
M55_OBJECTS := $(addprefix $(BUILD)/tests/,m55_check.o test_pthread.o test_objects.o test_thread_control.o \
	test_semaphore.o test_pages.o test_cpp_threads.o jit_pool.o)
$(BUILD)/m55_check.elf: $(M55_OBJECTS) $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(M55_OBJECTS) $(LIBS)

.PHONY: m55_flush_check
m55_flush_check: $(BUILD)/sdk/jit.o
	$(PYTHON) tests/check_jit_flush.py $(OBJDUMP) $<
	$(PYTHON) tests/check_jit_ranges.py $(HOST_CC) src/jit.c

.PHONY: m55_heap_check
m55_heap_check: $(BUILD)/tests/test_pages.o
	$(PYTHON) tests/check_heap_calls.py $(OBJDUMP) $<

# Milestone 54's terminate check and bring-up probes.
$(BUILD)/terminate_check.elf: $(BUILD)/tests/terminate_check.o $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(BUILD)/tests/terminate_check.o $(LIBS)

system_probes: $(BUILD)/probe_terminate.xex $(BUILD)/probe_letterbox.xex

drive_probes: $(BUILD)/probe_drives.xex $(BUILD)/probe_file_growth.xex $(BUILD)/probe_save_writes.xex $(BUILD)/probe_attributes.xex

# The focused query probe also checks the executable image pool.
$(BUILD)/probe_query_memory.elf: $(BUILD)/tests/probe_query_memory.o $(BUILD)/tests/jit_pool.o $(BUILD)/libxsdk.a src/xsdk.ld
	$(CC) $(LDFLAGS) -o $@ $(BUILD)/tests/probe_query_memory.o $(BUILD)/tests/jit_pool.o $(LIBS)
