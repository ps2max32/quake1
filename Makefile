# Quake (id's GLQuake, WinQuake/) on maxsdk: the PS2 port.
#
#   make [OUT=<dir>] [FRAMES=n] [ARGS="+map e1m1"]   $(OUT)/quake1.elf
#   make run             quake1.elf in PCSX2 with the game data in
#                        build/pcsx2-test/id1 (Q1DATA: the retail ID1
#                        directory, copied there once)
#
# The engine draws through libs/libgl (an OpenGL 1.1 subset on the GS);
# ps2/ has the system, video, input and sound layers (sound: maxsdk's
# mx/snd.h stream). CD audio and the network are id's null drivers.

HERE     := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
PS2MAX   ?= $(abspath $(HERE)/../..)
MAXSDK   ?= $(PS2MAX)/libs/maxsdk
MXGL     ?= $(PS2MAX)/libs/libgl
OUT      ?= $(PS2MAX)/build/games/quake1
all: $(OUT)/quake1.elf
include $(MXGL)/mk/mxgl.mk
# an MXOS program: in VM (ld/maxsdk-vm.ld), started by the kernel (apps/mxos)
include $(MAXSDK)/mk/maxsdk.mk
# in VM: Quake in VM, libgl in core
MX_FAST_OBJS = $(MXGL_OBJS)

PICOLIBC ?= $(PS2MAX)/build/libs/picolibc/install
LIBC_LIBS = $(MAXSDK_OUT)/libc/glue.c.o $(MAXSDK_OUT)/libmxc.a $(PICOLIBC)/lib/libc.a \
            $(MX_LIB) $(MAXSDK_OUT)/librt.a

W        := $(HERE)/WinQuake
P        := $(HERE)/ps2
# 1996 C (gnu89: implicit declarations); unsuffixed literals and the
# math.h functions are float (ps2/ps2_math.h): the FPU has no doubles
Q1CFLAGS  = $(filter-out -fno-common -ffreestanding -Wall -Wextra -Wno-unused-parameter -std=gnu11,$(CFLAGS)) \
            -std=gnu89 -w -MMD -fcommon -fno-strict-aliasing -ffast-math -fapprox-func \
            -cl-single-precision-constant -nostdlibinc -isystem $(PICOLIBC)/include \
            -DGLQUAKE -D__PS2__ -DNDEBUG -DGL_GLEXT_PROTOTYPES -I$(W) -I$(P) -I$(OUT)/ps2 -I$(MXGL_INC) $(MXGL_DEFS) \
            -include $(P)/ps2_stdio.h -include $(P)/ps2_math.h

ENGINE   := cl_demo cl_input cl_main cl_parse cl_tent chase cmd common console crc cvar \
            gl_draw gl_mesh gl_model gl_refrag gl_rlight gl_rmain gl_rmisc gl_rsurf \
            gl_screen gl_test gl_warp host host_cmd keys menu mathlib net_loop net_main \
            net_vcr net_none pr_cmds pr_edict pr_exec r_part sbar sv_main sv_phys sv_move \
            sv_user zone view wad world cd_null snd_dma snd_mem snd_mix
PS2SRC   := sys_ps2 vid_ps2 ps2_file snd_ps2

OBJS     := $(patsubst %,$(OUT)/q1/%.o,$(ENGINE)) $(patsubst %,$(OUT)/ps2/%.o,$(PS2SRC))
# the SPU2's sound (ps2/snd_ps2.c) is new code: C11 (loop variables, _Static_assert)
$(OUT)/ps2/snd_ps2.o: Q1CFLAGS += -std=gnu11

$(OUT)/q1/%.o: $(W)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(Q1CFLAGS) -c $< -o $@
$(OUT)/ps2/%.o: $(P)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(Q1CFLAGS) -c $< -o $@

# FRAMES: end after that many frames with a picture (host:quake1.tga);
# FIXEDFPS=n: the game's time 1/n s a frame, not the clock's (the same
# picture as pc/'s build at the same frame, whatever the speed);
# VMHIST=1: a timedemo's TLB refills by page in host:quake1.hist (maxsdk's tools/vmhist.py);
# SHOT=n: with a timedemo, its frame n's picture (host:quake1.tga), then the
# end: the same picture in every run (a timedemo plays a frame of the demo
# a frame), to compare two builds;
# ARGS: more of the command line. In $(OUT)/ps2/runcfg.h, rewritten only
# when they change.
RUNCFG := $(OUT)/ps2/runcfg.h
$(shell mkdir -p $(OUT)/ps2; printf '#define PS2_FRAMES %s\n#define PS2_ARGS "%s"\n#define PS2_PROF %s\n#define PS2_FIXED_FPS %s\n#define PS2_VMHIST %s\n#define PS2_SHOT %s\n' \
  '$(or $(FRAMES),0)' '$(ARGS)' '$(or $(PROF),0)' '$(or $(FIXEDFPS),0)' '$(or $(VMHIST),0)' '$(or $(SHOT),0)' > $(RUNCFG).new; \
  cmp -s $(RUNCFG).new $(RUNCFG) || mv $(RUNCFG).new $(RUNCFG); rm -f $(RUNCFG).new)

$(OUT)/quake1.elf: $(OBJS) $(MXGL_OBJS) $(HLSL_OBJS) $(MX_LIB) $(MX_CRT0) $(MX_LD) $(LIBC_LIBS)
	$(call link,$@,--defsym=__mx_stack_size=0x100000 $(MX_CRT0) $(OBJS) $(MXGL_OBJS) $(HLSL_OBJS) $(LIBC_LIBS))

# The store's package (ps2max32/store docs/index-format.md, "The package"):
# quake1/ with the program, CONVERT.ELF (its setup=: the sounds made for the
# SPU2 at the first start) and its game.ini (ps2/game.ini: where its data
# is), no game data. The CI releases it on a tag v*
package: $(OUT)/quake1-ps2max.zip
$(OUT)/quake1-ps2max.zip: $(OUT)/quake1.elf $(OUT)/CONVERT.ELF $(HERE)/ps2/game.ini
	rm -rf $(OUT)/pkg && mkdir -p $(OUT)/pkg/quake1
	$(LLVM)/llvm-strip -o $(OUT)/pkg/quake1/quake1.elf $<
	cp $(OUT)/CONVERT.ELF $(HERE)/ps2/game.ini $(OUT)/pkg/quake1/
	cd $(OUT)/pkg && python3 -c 'import sys, os, zipfile; z = zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED); [z.write(os.path.join(d, f)) for d, _, fs in sorted(os.walk(sys.argv[2])) for f in sorted(fs)]; z.close()' $@ quake1

# ---- running --------------------------------------------------------------------
Q1DATA   ?= /mnt/truenas_data_exthdd/spellen/PC/Quake I/ID1
RUNDIR   := $(PS2MAX)/build/pcsx2-test
run: $(OUT)/quake1.elf
	@mkdir -p $(RUNDIR)/id1
	@for f in pak0 pak1; do [ -f $(RUNDIR)/id1/$$f.pak ] || \
	  cp -v "$(Q1DATA)/$$(echo $$f | tr a-z A-Z).PAK" $(RUNDIR)/id1/$$f.pak; done
	cp $(OUT)/quake1.elf $(RUNDIR)/quake1.elf
	MXLOAD="host:quake1.elf" PCSX2_EE=interp $(PCSX2_RUN) $(MX_LOADER) $(or $(TIMEOUT),1800)

# The sounds made for the SPU2 and the textures made for the GS by
# tools/ps2conv on the PC (C: the same code CONVERT.ELF runs on the PS2):
# $(RUNDIR)/id1/ps2snd.bin and ps2tex.bin beside the paks, where the game
# finds them (ps2/snd_ps2.c, WinQuake/gl_draw.c). Without them the game
# mixes and makes its textures as before.
PS2CONV := $(PS2MAX)/build/games/quake1/ps2conv/ps2conv
$(PS2CONV): $(wildcard $(HERE)/tools/ps2conv/*.[ch])
	$(MAKE) -C $(HERE)/tools/ps2conv OUT=$(dir $(PS2CONV))
pak: $(RUNDIR)/id1/ps2snd.bin $(RUNDIR)/id1/ps2tex.bin
$(RUNDIR)/id1/ps2snd.bin $(RUNDIR)/id1/ps2tex.bin: $(PS2CONV)
	@mkdir -p $(RUNDIR)/id1
	@for f in pak0 pak1; do [ -f $(RUNDIR)/id1/$$f.pak ] || \
	  cp -v "$(Q1DATA)/$$(echo $$f | tr a-z A-Z).PAK" $(RUNDIR)/id1/$$f.pak; done
	$(PS2CONV) $(if $(findstring ps2snd,$@),snd,tex) $@ $(RUNDIR)/id1

# CONVERT.ELF: the same converter on the PS2, without a screen, the game's
# setup= (game.ini): the user's data made there after its download or when
# Play finds it not made; MXSHELL shows its progress (its downloader's port: the
# message is in its src/dl.h, the only thing of the shell this uses)
MXSHELL ?= $(PS2MAX)/apps/mxshell
# Its version, in the stamp it writes: a hash of the sources that decide
# what it makes (not ps2.c and io.c: its progress and its files), so that any
# change to them makes the data again at the game's next start
CONV_MADE := $(addprefix $(HERE)/tools/ps2conv/,conv.h pak.c snd.c tex.c quant.c)
CONV_HASH := $(OUT)/ps2conv/hash.c
$(CONV_HASH): FORCE
	@mkdir -p $(dir $@)
	@line="const char cv_hash[] = \"$$(cat $(CONV_MADE) | sha256sum | cut -c1-16)\";"; \
	  [ "$$(cat $@ 2>/dev/null)" = "$$line" ] || echo "$$line" > $@
FORCE:
CONV_SRCS := $(addprefix $(HERE)/tools/ps2conv/,ps2.c io.c pak.c snd.c tex.c)
CONV_OBJS := $(patsubst %.c,$(OUT)/convert/%.o,$(notdir $(CONV_SRCS))) $(OUT)/convert/hash.o
CONV_CFLAGS = $(filter-out -ffreestanding,$(CFLAGS)) -MMD -nostdlibinc -isystem $(PICOLIBC)/include \
              -DCV_PS2 -DCV_TEX -DCV_BASE=\"id1\" -I$(HERE)/tools/ps2conv -I$(MXSHELL)/src -Wno-unused-parameter
$(OUT)/convert/%.o: $(HERE)/tools/ps2conv/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CONV_CFLAGS) -c $< -o $@
$(OUT)/convert/hash.o: $(CONV_HASH)
	@mkdir -p $(dir $@)
	$(CC) $(CONV_CFLAGS) -c $< -o $@
convert: $(OUT)/CONVERT.ELF
$(OUT)/CONVERT.ELF: $(CONV_OBJS) $(MX_LIB) $(MX_CRT0) $(MX_LD) $(LIBC_LIBS)
	$(call link,$(OUT)/convert/convert.elf,$(MX_CRT0) $(CONV_OBJS) $(LIBC_LIBS))
	$(LLVM)/llvm-strip -o $@ $(OUT)/convert/convert.elf

clean:
	rm -rf $(OUT)

.PHONY: all run clean pak convert FORCE

-include $(shell find $(OUT) -name '*.d' 2>/dev/null)
