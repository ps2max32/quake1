/* sys_ps2.c: the system layer of GLQuake on maxsdk: main, time, files
   (stdio on host: through ps2_file.c), errors. Sound, CD audio and the
   network are id's null drivers (snd_null.c, cd_null.c, net_none.c). */

#include <mx/mx.h>
#include <mx/frame.h>
#include <mx/hires.h>
#include <mx/prof.h>
#include <mx/sif.h>
#include <mx/vcache.h>
#include <mx/vm.h>
#include <mxgl.h>

#include "quakedef.h"

void mx_exit(int status) __attribute__((noreturn));

/* frames to run before the program ends by itself (0: never) with a
   picture, and more of the command line; set by the Makefile */
#include "runcfg.h"

/* ---- files ------------------------------------------------------------------ */

#define MAX_HANDLES 10
static FILE *sys_handles[MAX_HANDLES];

static int findhandle(void) {
	for (int i = 1; i < MAX_HANDLES; i++)
		if (!sys_handles[i])
			return i;
	Sys_Error("out of handles");
	return -1;
}

static int filelength(FILE *f) {
	int pos = ftell(f);
	fseek(f, 0, SEEK_END);
	int end = ftell(f);
	fseek(f, pos, SEEK_SET);
	return end;
}

int Sys_FileOpenRead(char *path, int *hndl) {
	int i = findhandle();
	FILE *f = fopen(path, "rb");
	if (!f) {
		*hndl = -1;
		return -1;
	}
	sys_handles[i] = f;
	*hndl = i;
	return filelength(f);
}

int Sys_FileOpenWrite(char *path) {
	int i = findhandle();
	FILE *f = fopen(path, "wb");
	if (!f)
		Sys_Error("Error opening %s", path);
	sys_handles[i] = f;
	return i;
}

void Sys_FileClose(int handle) {
	fclose(sys_handles[handle]);
	sys_handles[handle] = NULL;
}
void Sys_FileSeek(int handle, int position) { fseek(sys_handles[handle], position, SEEK_SET); }
int Sys_FileRead(int handle, void *dest, int count) {
	return fread(dest, 1, count, sys_handles[handle]);
}
int Sys_FileWrite(int handle, void *data, int count) {
	return fwrite(data, 1, count, sys_handles[handle]);
}

int Sys_FileTime(char *path) {
	FILE *f = fopen(path, "rb");
	if (f) {
		fclose(f);
		return 1;
	}
	return -1;
}

void Sys_mkdir(char *path) { mx_fio_mkdir(path, 0777); }

/* ---- the system -------------------------------------------------------------- */

void Sys_MakeCodeWriteable(unsigned long startaddr, unsigned long length) {}

void Sys_Error(char *error, ...) {
	va_list ap;
	char text[1024];
	va_start(ap, error);
	vsnprintf(text, sizeof text, error, ap);
	va_end(ap);
	mx_printf("Sys_Error: %s\n", text);
	mx_exit(1);
}

void Sys_Printf(char *fmt, ...) {
	va_list ap;
	char text[2048];
	va_start(ap, fmt);
	vsnprintf(text, sizeof text, fmt, ap);
	va_end(ap);
	/* Quake's high-bit characters (coloured text) as plain ones */
	for (char *p = text; *p; p++)
		*p &= 0x7f;
	mx_printf("%s", text);
}

void Sys_Quit(void) {
	mx_printf("Sys_Quit\n");
	mx_exit(0);
}

static u64 cycles(void) {
	static u32 last, high;
	u32 c = mx_count();
	if (c < last)
		high++;
	last = c;
	return (u64)high << 32 | c;
}

#if PS2_FIXED_FPS
/* FIXEDFPS: each frame 1/PS2_FIXED_FPS of a second (pc/sys_pc.c's time) */
static int frames_run;
double Sys_FloatTime(void) { return (double)frames_run / PS2_FIXED_FPS; }
#else
double Sys_FloatTime(void) {
	static u64 base;
	u64 c = cycles();
	if (!base)
		base = c;
	return (double)(c - base) / MX_EE_HZ;
}
#endif

char *Sys_ConsoleInput(void) { return NULL; }
void Sys_Sleep(void) {}
void Sys_HighFPPrecision(void) {}
void Sys_LowFPPrecision(void) {}


/* ---- the timedemo's memory counters ------------------------------------------- */

/* At a timedemo's end: its TLB refills (all, of code) and swap ins a frame;
   VMHIST=1 (PS2_VMHIST): also each 32 KiB page's refills in host:quake1.hist
   ("<address> <count>" a line, maxsdk's tools/vmhist.py names them by the map) */
static struct mx_vm_stats td_vm;
static struct mx_hires_stats td_hs;
static struct mx_frame_stats td_fs;
static struct mx_vcache_stats td_vc;
static u32 td_ms; /* the clock's ms: the cycle counter's 32 bits last 14.6 s */

static struct mx_vm_stats start_vm; /* at main's start: the load's paging */

static void ps2_timedemo_begin(void) {
	mx_vm_stats(&td_vm);
	/* from the program's start to the timedemo's (the engine, the map) */
	mx_printf("ps2: before the timedemo: %u ms; swap ins %u, outs %u, file ins %u, zero fills %u, drops %u\n",
	          (u32)(Sys_FloatTime() * 1000.0), td_vm.swap_ins - start_vm.swap_ins, td_vm.swap_outs - start_vm.swap_outs,
	          td_vm.file_ins - start_vm.file_ins, td_vm.zero_fills - start_vm.zero_fills, td_vm.drops - start_vm.drops);
	td_hs = mx_hires_stats, td_fs = mx_frame_stats;
	mx_vcache_stats(&td_vc);
	if (PS2_VMHIST)
		mx_vm_refill_hist(NULL, 0);
	td_ms = (u32)(Sys_FloatTime() * 1000.0);
}

static void ps2_timedemo_end(int frames, const char *hist) {
	u32 ms = (u32)(Sys_FloatTime() * 1000.0) - td_ms;
	struct mx_vm_stats s;
	mx_vm_stats(&s);
	if (frames < 1)
		frames = 1;
	u32 r = s.refills - td_vm.refills, ri = s.refills_i - td_vm.refills_i;
	mx_printf("ps2: timedemo %d frames, %u us a frame; TLB refills %u a frame (%u of code), "
	          "about %u%% of the time; swap ins %u, outs %u, file ins %u, zero fills %u, drops %u\n",
	          frames, ms * 1000 / (u32)frames, r / (u32)frames, ri / (u32)frames,
	          ms ? (u32)((unsigned long long)r * MX_VM_REFILL_CYCLES / 2949 / ms) : 0,
	          s.swap_ins - td_vm.swap_ins, s.swap_outs - td_vm.swap_outs, s.file_ins - td_vm.file_ins,
	          s.zero_fills - td_vm.zero_fills, s.drops - td_vm.drops);
	/* the pool's frames: free, pinned memory (libgl's, the heaps) */
	mx_printf("ps2: memory: %u frames, %u free, %u as pinned memory; %u VM pages pinned\n",
	          s.frames, s.free_frames, s.pinned_frames, s.pinned);
	/* the textures: from ps2tex.bin (gl_draw.c) or made here, all along; the
	   texture cache (GS memory): misses (an upload), entries evicted for
	   room, textures placed from their tail as their head was not in memory
	   (drawn coarser until the pager has it) and placed whole again since */
	{
		extern int ps2_tex_found, ps2_tex_made;
		struct mx_vcache_stats v;
		mx_vcache_stats(&v);
		mx_printf("ps2: textures: %d from ps2tex.bin, %d made; %u lookups, %u misses, %u evicted; %u drawn from "
		          "the tail (head not in memory), %u whole again\n",
		          ps2_tex_found, ps2_tex_made, v.hits + v.misses - td_vc.hits - td_vc.misses, v.misses - td_vc.misses,
		          v.evicted - td_vc.evicted, v.proxies - td_vc.proxies, v.upgrades - td_vc.upgrades);
	}
	/* beam racing's passes (mxgl_beam_tune): late (left out), overtaken by
	   the beam (shown half drawn), records shown (at a strip's pass); the
	   EE's waits for a record (the back buffer) and for ring space */
	const struct mx_hires_stats *h = &mx_hires_stats;
	if (h->fields != td_hs.fields)
		mx_printf("ps2: beam %u fields, %u passes: %u late, %u overtaken; %u records shown (%u at a strip); "
		          "waits for a record %u ms, for the ring %u ms\n",
		          h->fields - td_hs.fields, h->passes - td_hs.passes, h->late - td_hs.late, h->over - td_hs.over,
		          h->shown - td_hs.shown, h->shown_mid - td_hs.shown_mid,
		          (mx_frame_stats.wait_buffer - td_fs.wait_buffer) / (MX_EE_HZ / 1000),
		          (mx_frame_stats.wait_ring - td_fs.wait_ring) / (MX_EE_HZ / 1000));
	if (h->fields != td_hs.fields) {
		/* the passes of a field together, from each strip's mean (the
		   VU1 and GS side of a frame: a field is 16.7 ms) */
		u32 field_us = 0, longest = 0;
		for (u32 k = 0; k < mx_hires_passes(); k++) {
			u32 n = h->pass_n[k] - td_hs.pass_n[k];
			field_us += n ? (h->pass_sum_us[k] - td_hs.pass_sum_us[k]) / n : 0;
			longest = h->pass_us[k] > longest ? h->pass_us[k] : longest;
		}
		mx_printf("ps2: beam %u strips, a field's passes %u us on average, the longest pass %u us\n",
		          mx_hires_passes(), field_us, longest);
	}
	if (!PS2_VMHIST)
		return;
	static struct mx_vm_hot hot[256];
	static char text[256 * 24];
	FILE *f = fopen(hist, "w");
	u32 pages = 0;
	for (;;) {
		int k = mx_vm_refill_hist(hot, 256), len = 0;
		if (k <= 0)
			break;
		for (int i = 0; i < k; i++)
			len += sprintf(text + len, "%08x %u\n", (unsigned)hot[i].va, (unsigned)hot[i].count);
		pages += (u32)k;
		if (f)
			fwrite(text, 1, (size_t)len, f);
		if (k < 256)
			break;
	}
	if (f)
		fclose(f);
	mx_printf("ps2: %u pages had TLB refills (%s: each page's)\n", pages, hist);
}

/* ---- main --------------------------------------------------------------------- */


/* a timedemo running, from host_framecount td_first */
static int in_timedemo, td_first;
#define in_timedemo_frames() (in_timedemo ? host_framecount - td_first : 0)

int main(int argc, char **argv) {
	static quakeparms_t parms;
	mx_vm_stats(&start_vm);
	/* the command line: GLQuake's settings for the PS2, then PS2_ARGS */
	/* the textures at full size (up to 256: libgl leaves their top levels
	   out while GS memory refills, MXGL_TEX_AUTO in vid_ps2.c), trilinear;
	   dynamic lights in the lightmaps, not as glow balls */
	static char line[512] = "quake +gl_max_size 256 "
	                        "+gl_texturemode GL_LINEAR_MIPMAP_LINEAR +gl_flashblend 0 "
	                        "+joy_deadzone 0.22 +joy_curve 2 +joy_yawspeed 215 +joy_pitchspeed 145 " PS2_ARGS;
	static char *args[64];
	int n = 0;
	for (char *p = strtok(line, " "); p && n < 63; p = strtok(NULL, " "))
		args[n++] = p;
	/* then the program's own: the shell's args= of game.ini, e.g.
	   "-basedir ../DATA/quake" (the data elsewhere, game.ini's data=);
	   without -basedir the game's directory, "." */
	for (int i = 1; i < argc && n < 63; i++)
		args[n++] = argv[i];

	/* the hunk: 16 MiB as GLQuake on Linux, or -mem <MiB> */
	COM_InitArgv(n, args);
	parms.memsize = 16 * 1024 * 1024;
	int j = COM_CheckParm("-mem");
	if (j && j + 1 < com_argc)
		parms.memsize = (int)(Q_atof(com_argv[j + 1]) * 1024 * 1024);
	parms.membase = malloc(parms.memsize);
	if (!parms.membase)
		Sys_Error("no memory for the hunk");
	parms.basedir = ".";
	parms.argc = com_argc;
	parms.argv = com_argv;
	mx_printf("Quake (GLQuake) on maxsdk: hunk %d MiB, virtual memory %s\n", parms.memsize >> 20,
	          mx_vm_active() ? "on" : "off");
	Host_Init(&parms);

	/* frames: those Host_Frame ran (host_framecount; it skips the calls
	   that come sooner than host_maxfps allows) */
	double oldtime = Sys_FloatTime();
	int last = -1;
	for (;;) {
#if PS2_FIXED_FPS
		frames_run++;
#endif
		double newtime = Sys_FloatTime();
		Host_Frame(newtime - oldtime);
		oldtime = newtime;
		/* a timedemo (ARGS="+timedemo demo1") ends the program when it is
		   done: its result is the console's last line (PROF=1: and its
		   profile) */
		{
			if (cls.timedemo && !in_timedemo) {
				in_timedemo = 1;
				td_first = host_framecount;
				ps2_timedemo_begin();
#if PS2_PROF
				mx_prof_start(2000); /* PROF=1: the profile of the timedemo */
#endif
			} else if (!cls.timedemo && in_timedemo) {
#if PS2_PROF
				mx_prof_stop();
				mx_prof_report(4000);
#endif
				ps2_timedemo_end(host_framecount - td_first, "quake1.hist");
				mx_exit(0);
			}
		}
		/* SHOT=n: the timedemo's frame n, then the end (a timedemo plays a
		   frame of the demo a frame: the same picture in every run) */
		if (PS2_SHOT && in_timedemo_frames() >= PS2_SHOT) {
			int r = mxgl_screenshot("quake1.tga");
			mx_printf("ps2: the timedemo's frame %d, picture quake1.tga: %d\n", in_timedemo_frames(), r);
			mx_exit(0);
		}
		if (host_framecount == last)
			continue;
		last = host_framecount;
		if (last % 60 == 0)
			mx_printf("ps2: frame %d at %d ms\n", last, (int)(newtime * 1000));
#if PS2_PROF
		/* the profile of the second half of the run */
		if (PS2_FRAMES && last == PS2_FRAMES / 2)
			mx_prof_start(2000);
#endif
		if (PS2_FRAMES && last + 1 >= PS2_FRAMES) {
#if PS2_PROF
			mx_prof_stop();
			mx_prof_report(4000);
#endif
			int r = mxgl_screenshot("quake1.tga");
			mx_printf("ps2: %d frames, picture quake1.tga: %d\n", last + 1, r);
			mx_exit(0);
		}
	}
	return 0;
}

/* ---- engine and libc odds ----------------------------------------------------- */

qboolean isDedicated;

/* console.c's log (-condebug) only: no POSIX files here */
int open(const char *path, int flags, ...) { return -1; }
int close(int fd) { return -1; }
int unlink(const char *path) { return -1; }
