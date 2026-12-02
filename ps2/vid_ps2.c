/* vid_ps2.c: the video and input of GLQuake on maxsdk: the screen is
   libgl's (libs/libgl): the mode of vid_ps2mode ("auto": the system's,
   MXOS's video.mode; or one MXOS allows on this TV, by name: "480p",
   "1080i", ...), drawn as the system draws (beam racing, colour depth:
   libgl's MXGL_SYSTEM); the Video Options menu sets it. The input pad 0. */

#include <math.h>
#include <mx/mx.h>
#include <mx/pad.h>
#include <mxgl.h>

#include "quakedef.h"

#define WARP_WIDTH 320
#define WARP_HEIGHT 200

unsigned short d_8to16table[256];
unsigned d_8to24table[256];
unsigned char d_15to8table[65536];

/* the mode: "auto" or a mode MXOS allows by name (one it does not allow,
   on another TV, is the system's: kept, it shows a picture at the next
   start) */
cvar_t vid_ps2mode = {"vid_ps2mode", "auto", true};
/* the textures' top levels left out: -1 only while GS memory overflows or
   the swap file is read (MXGL_TEX_AUTO, the default); 0, 1, 2 always */
cvar_t gl_ps2texquality = {"gl_ps2texquality", "-1", true};
/* its limits (mxgl_texture_limits): GS memory high and low (% of the
   room), swap-ins a second */
cvar_t gl_ps2texlimits = {"gl_ps2texlimits", "120 80 30", true};
cvar_t gl_ztrick = {"gl_ztrick", "0"};

int texture_mode = GL_LINEAR;
int texture_extension_number = 1;
float gldepthmin, gldepthmax;

const char *gl_vendor;
const char *gl_renderer;
const char *gl_version;
const char *gl_extensions;

qboolean is8bit = false;
qboolean isPermedia = false;
qboolean gl_mtexable = false;
lpMTexFUNC qglMTexCoord2fSGIS;
lpSelTexFUNC qglSelectTextureSGIS;

static float vid_gamma = 1.0;

extern void (*vid_menudrawfn)(void);
extern void (*vid_menukeyfn)(int key);
void M_Print(int cx, int cy, char *str);
void M_PrintWhite(int cx, int cy, char *str);
void M_DrawCharacter(int cx, int line, int num);
void M_DrawPic(int x, int y, qpic_t *pic);
void M_Menu_Options_f(void);

void D_BeginDirectRect(int x, int y, byte *pbitmap, int width, int height) {}
void D_EndDirectRect(int x, int y, int width, int height) {}

void VID_Shutdown(void) {}
void VID_ShiftPalette(unsigned char *p) {}

/* d_8to24table only: d_15to8table is for 8-bit textures, which are not here */
void VID_SetPalette(unsigned char *palette) {
	byte *pal = palette;
	unsigned *table = d_8to24table;
	for (int i = 0; i < 256; i++, pal += 3)
		*table++ = (255u << 24) + (pal[0] << 0) + (pal[1] << 8) + (pal[2] << 16);
	d_8to24table[255] &= 0xffffff; /* 255 is transparent */
	/* the shared palette (GL_EXT_shared_texture_palette): libgl keeps the
	   textures made of its colours as 8-bit indices */
	if (gl_extensions && strstr(gl_extensions, "GL_EXT_shared_texture_palette")) {
		glColorTableEXT(GL_SHARED_TEXTURE_PALETTE_EXT, GL_RGB, 256, GL_RGB, GL_UNSIGNED_BYTE,
		                palette);
		glEnable(GL_SHARED_TEXTURE_PALETTE_EXT);
	}
}

qboolean VID_Is8bit(void) { return false; }

void GL_Init(void) {
	gl_vendor = (const char *)glGetString(GL_VENDOR);
	Con_Printf("GL_VENDOR: %s\n", gl_vendor);
	gl_renderer = (const char *)glGetString(GL_RENDERER);
	Con_Printf("GL_RENDERER: %s\n", gl_renderer);
	gl_version = (const char *)glGetString(GL_VERSION);
	Con_Printf("GL_VERSION: %s\n", gl_version);
	gl_extensions = (const char *)glGetString(GL_EXTENSIONS);

	glClearColor(1, 0, 0, 0);
	glCullFace(GL_FRONT);
	glEnable(GL_TEXTURE_2D);
	glEnable(GL_ALPHA_TEST);
	glAlphaFunc(GL_GREATER, 0.666);
	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
	glShadeModel(GL_FLAT);
	glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
}

/* the mode of vid_ps2mode ("auto": libgl's MXGL_SD; or one MXOS allows),
   drawn as the system draws (MXGL_SYSTEM): the 2D (console, status bar,
   menus) in the 240-576 line modes in 640 x their lines, in the 720 and
   1080 line modes in 640 x 360 (the size it has at 448 lines); the 3D in
   all of the screen (GL_BeginRendering) */
static int vid_cur = -1;
static void VID_ApplyMode(void) {
	int want = mxgl_mode_by_label(vid_ps2mode.string) | MXGL_SYSTEM;
	if (want == vid_cur)
		return;
	vid_cur = want;
	if (mxgl_set_mode(want) < 0)
		Con_Printf("Beam racing: not enough memory\n");
	int w, h;
	mxgl_screen(&w, &h);
	vid.conwidth = vid.width = 640;
	vid.conheight = vid.height = h > 576 ? 360 : h;
	vid.aspect = ((float)vid.height / (float)vid.width) * (320.0f / 240.0f);
	vid.recalc_refdef = 1;
	Con_CheckResize();
	int flags = mxgl_mode_flags();
	Con_SafePrintf("Video mode %dx%d (%s)%s%s.\n", w, h,
	               mxgl_mode_name(),
	               flags & MXGL_BEAM ? ", beam racing" : "", flags & MXGL_RGB24 ? ", 24-bit colour" : "");
}

/* the menus' screen (menu.c's M_Draw), as GLQuake's 2D (640 x 480 on any
   screen): 480 high and as wide as the picture's aspect gives with square
   pixels, 640 on a 4:3 picture, 854 on a 16:9 one (720p, 1080 lines, or
   the system's video.aspect 16:9; in 1080i a menu pixel 2.25 x 2.25 pixels
   of 1920 x 1080), so a 16:9 picture does not stretch the menu */
void VID_MenuSize(int *w, int *h) {
	*w = mxgl_wide() ? 854 : 640;
	*h = 480;
}

void GL_BeginRendering(int *x, int *y, int *width, int *height) {
	VID_ApplyMode();
	static int q = -2;
	if ((int)gl_ps2texquality.value != q) {
		mxgl_texture_quality(q = (int)gl_ps2texquality.value);
		int hi = 120, lo = 80, sw = 30;
		sscanf(gl_ps2texlimits.string, "%d%*c%d%*c%d", &hi, &lo, &sw);
		mxgl_texture_limits(hi, lo, sw);
	}
	*x = *y = 0;
	mxgl_screen(width, height);
}

/* the Video Options menu: the mode, auto or one MXOS allows (libgl's
   mxgl_modes), chosen by X or left / right on its line and set by Apply,
   as a PC game's video menu. Beam racing and the colour are the system's
   (the shell's video settings) */
static int vid_cursor, vid_open;
static char vid_pick[16]; /* the mode chosen on the menu, not set yet */
#define VID_LINES 2

/* a mode's name for the menu: "auto (1080i)" with the system's */
static const char *VID_ModeText(const char *name) {
	int list[1];
	if (mxgl_mode_by_label(name) != MXGL_SD)
		return mxgl_mode_label(mxgl_mode_by_label(name));
	return va("auto (%s)", mxgl_modes(list, 1) ? mxgl_mode_label(list[0]) : "TV");
}

static void VID_MenuDraw(void) {
	if (!vid_open) {
		vid_open = 1, vid_cursor = 0;
		Q_strncpy(vid_pick, vid_ps2mode.string, sizeof vid_pick - 1);
		vid_pick[sizeof vid_pick - 1] = 0;
	}
	qpic_t *p = Draw_CachePic("gfx/vidmodes.lmp");
	M_DrawPic((320 - p->width) / 2, 4, p);
	int flags = mxgl_mode_flags(), w, h;
	mxgl_screen(&w, &h);
	M_Print(16, 64, "        Video mode");
	M_Print(168, 64, VID_ModeText(vid_pick));
	M_Print(16, 72, "             Apply");
	M_DrawCharacter(152, 64 + 8 * vid_cursor, 12 + ((int)(realtime * 4) & 1));
	M_Print(16, 96, va("Now: %s, %dx%d", mxgl_mode_name(), w, h));
	M_Print(16, 104, va("%s%s", flags & MXGL_BEAM ? "beam racing, " : "", flags & MXGL_RGB24 ? "24-bit" : "16-bit"));
	M_Print(16, 128, "auto: the system's video settings;");
	M_Print(16, 136, "the others: the modes this TV takes");
	M_Print(16, 144, "(the system's settings)");
}

/* the next (dir 1) or the one before (-1) of auto and the modes MXOS allows */
static void VID_MenuStep(int dir) {
	int list[16], n = mxgl_modes(list, 16), at = 0;
	int cur = mxgl_mode_by_label(vid_pick);
	for (int i = 0; i < n; i++)
		if (cur != MXGL_SD && list[i] == cur)
			at = i + 1;
	at = (at + dir + n + 1) % (n + 1);
	Q_strncpy(vid_pick, at ? (char *)mxgl_mode_label(list[at - 1]) : "auto", sizeof vid_pick - 1);
}
static void VID_MenuKey(int key) {
	switch (key) {
	case K_ESCAPE:
		S_LocalSound("misc/menu1.wav");
		vid_open = 0; /* what was chosen and not applied is dropped */
		M_Menu_Options_f();
		break;
	case K_UPARROW:
	case K_DOWNARROW:
		S_LocalSound("misc/menu1.wav");
		vid_cursor = (vid_cursor + 1) % VID_LINES;
		break;
	case K_LEFTARROW:
	case K_RIGHTARROW:
		if (vid_cursor != 0)
			break;
		/* fall through */
	case K_ENTER:
		S_LocalSound("misc/menu2.wav");
		if (vid_cursor == 0)
			VID_MenuStep(key == K_LEFTARROW ? -1 : 1);
		else {
			Cvar_Set("vid_ps2mode", vid_pick);
			VID_ApplyMode();
		}
		break;
	}
}

void GL_EndRendering(void) {
	mxgl_end_frame();
	mxgl_frame_done();
	/* the status bar each frame (gl_vidnt.c's -fullsbar): the frame is
	   cleared, and the view covers the bar when it is full size */
	Sbar_Changed();
}

static void Check_Gamma(unsigned char *pal) {
	int i;
	if ((i = COM_CheckParm("-gamma")) == 0)
		vid_gamma = 0.7f; /* GLQuake's default on non-3dfx hardware */
	else
		vid_gamma = Q_atof(com_argv[i + 1]);
	for (i = 0; i < 768; i++) {
		float f = powf((pal[i] + 1) / 256.0f, vid_gamma);
		float inf = f * 255 + 0.5f;
		pal[i] = inf < 0 ? 0 : inf > 255 ? 255 : (unsigned char)inf;
	}
}

void VID_Init(unsigned char *palette) {
	Cvar_RegisterVariable(&vid_ps2mode);
	Cvar_RegisterVariable(&gl_ps2texquality);
	Cvar_RegisterVariable(&gl_ps2texlimits);
	Cvar_RegisterVariable(&gl_ztrick);

	vid.maxwarpwidth = WARP_WIDTH;
	vid.maxwarpheight = WARP_HEIGHT;
	vid.colormap = host_colormap;
	vid.fullbright = 256 - LittleLong(*((int *)vid.colormap + 2048));
	vid.numpages = 2;

	mxgl_init();
	GL_Init();
	VID_ApplyMode();
	Check_Gamma(palette);
	VID_SetPalette(palette);
	vid_menudrawfn = VID_MenuDraw;
	vid_menukeyfn = VID_MenuKey;
}

/* ---- input: pad 0 ------------------------------------------------------- */

static int pad_ok;
static const struct {
	u32 bit;
	int key;
	int play; /* the key while playing, 0: the same. A console's buttons
	             outside play: X enter, O back (escape) */
} pad_keys[] = {
	{MX_PAD_UP, K_UPARROW},     {MX_PAD_DOWN, K_DOWNARROW}, {MX_PAD_LEFT, K_LEFTARROW},
	{MX_PAD_RIGHT, K_RIGHTARROW}, {MX_PAD_CROSS, K_ENTER},  {MX_PAD_CIRCLE, K_ESCAPE, K_AUX1},
	{MX_PAD_SQUARE, K_AUX2},    {MX_PAD_TRIANGLE, K_AUX3},  {MX_PAD_R1, K_CTRL},
	{MX_PAD_R2, K_AUX4},        {MX_PAD_L1, K_AUX5},        {MX_PAD_L2, K_AUX6},
	{MX_PAD_START, K_ESCAPE},   {MX_PAD_SELECT, K_TAB},
};
static float stick[4]; /* right x, y, left x, y: -1 .. 1 */

/* the sticks (the console or config.cfg change them) */
cvar_t joy_deadzone = {"joy_deadzone", "0.22", true};
cvar_t joy_curve = {"joy_curve", "2", true};
cvar_t joy_yawspeed = {"joy_yawspeed", "215", true};
cvar_t joy_pitchspeed = {"joy_pitchspeed", "145", true};

/* A stick's two axes (-1 .. 1) as a PS4 or PS5 game takes them: a round dead
   zone dz (drift, also diagonal), the rest stretched to 0 .. 1 and raised to
   the power curve (1: linear; 2: finer aim near the middle, full speed
   at the edge), the direction kept */
static void stick_shape(float *x, float *y, float dz, float curve) {
	float m = sqrtf(*x * *x + *y * *y);
	if (m <= dz || m <= 0) {
		*x = *y = 0;
		return;
	}
	float s = (m - dz) / (1 - dz);
	if (s > 1)
		s = 1;
	s = powf(s, curve);
	*x *= s / m;
	*y *= s / m;
}

static float stick_raw(u8 v) {
	float f = ((int)v - 128) / 127.0f;
	return f < -1 ? -1 : f > 1 ? 1 : f;
}

void IN_Init(void) {
	Cvar_RegisterVariable(&joy_deadzone);
	Cvar_RegisterVariable(&joy_curve);
	Cvar_RegisterVariable(&joy_yawspeed);
	Cvar_RegisterVariable(&joy_pitchspeed);
	pad_ok = mx_pad_init() >= 0;
	Con_Printf("pad: %s\n", pad_ok ? "ok" : "no driver");
}

void IN_Shutdown(void) {}

void Sys_SendKeyEvents(void) {
	if (!pad_ok)
		return;
	static u32 last;
	u32 held = mx_pad_buttons(0);
	static int down[sizeof pad_keys / sizeof pad_keys[0]]; /* the key each button pressed: released the same */
	for (unsigned i = 0; i < sizeof pad_keys / sizeof pad_keys[0]; i++) {
		u32 b = pad_keys[i].bit;
		if (!((held ^ last) & b))
			continue;
		if (held & b)
			down[i] = key_dest == key_game && pad_keys[i].play ? pad_keys[i].play : pad_keys[i].key;
		Key_Event(down[i], (held & b) != 0);
	}
	last = held;
	u8 st[4];
	if (mx_pad_sticks(0, st)) {
		for (int k = 0; k < 4; k++)
			stick[k] = stick_raw(st[k]);
		stick_shape(&stick[0], &stick[1], joy_deadzone.value, joy_curve.value); /* look */
		stick_shape(&stick[2], &stick[3], joy_deadzone.value, 1);              /* move */
	}
}

void IN_Commands(void) {}

/* the left stick moves, the right one turns (joy_yawspeed and
   joy_pitchspeed degrees a second at full turn) */
void IN_Move(usercmd_t *cmd) {
	if (key_dest != key_game)
		return;
	/* one speed for both axes, so the move goes where the stick points
	   (cl_sidespeed, 350, against cl_forwardspeed, 200, made a stick a
	   little off straight walk at nearly twice the angle) */
	float speed = cl_forwardspeed.value;
	if (in_speed.state & 1)
		speed *= cl_movespeedkey.value;
	cmd->forwardmove -= stick[3] * speed;
	cmd->sidemove += stick[2] * speed;
	cl.viewangles[YAW] -= stick[0] * joy_yawspeed.value * host_frametime;
	cl.viewangles[PITCH] += stick[1] * joy_pitchspeed.value * host_frametime;
	if (stick[1])
		V_StopPitchDrift();
	if (cl.viewangles[PITCH] > 80)
		cl.viewangles[PITCH] = 80;
	if (cl.viewangles[PITCH] < -70)
		cl.viewangles[PITCH] = -70;
}
