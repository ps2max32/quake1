/* Quake's images as the GS's paletted textures, made before: every image
   of the paks the game gives GL_LoadTexture (WinQuake/gl_draw.c), into one
   file the game maps (gl_draw.c's GL_LoadTexture takes a texture from it
   before it uploads one): nothing is scaled or mipmapped when a level loads,
   and the pages are read from the file when first touched and given up
   without a write when memory is short. The same as Quake 2's tex.c, with
   Quake's ways of making a texture.

   Found by its contents: the game names the pictures "" and the maps' walls
   alike in every map, so a texture's key is a hash (FNV-1a, 64 bits) of
   what GL_LoadTexture is given: its width and height (16 bits each), its
   mipmap and alpha (8 bits each) and its w x h indices. The images are the
   ones the game loads so:
     - a map's walls (the maps' .bsp, the textures lump; not the sky, R_InitSky):
       mipmapped, opaque;
     - a model's skins (progs/, .mdl), after Mod_LoadAllSkins' flood fill of
       its first skin (which it does before each skin's load, to the first
       one: so here too): mipmapped, opaque;
     - a sprite's frames (progs/, .spr): mipmapped, alpha;
     - the pictures of gfx.wad (64 or more on a side: the smaller go into
       the scrap) and gfx/ (Draw_CachePic), and gfx.wad's conchars as the
       charset (0 made 255): not mipmapped, alpha. Not gfx/conback.lmp (the
       game writes its version into it first).

   Each texture is made as GL_LoadTexture, GL_Upload8 and GL_Upload32 make
   it (gl_max_size 256, the PS2's, gl_picmip 0): the indices as RGBA
   (d_8to24table: 255 has alpha 0), alpha only when asked for and an index
   is 255; the sides the next powers of two (at most 256) by
   GL_ResampleTexture (the nearest texel); each level GL_MipMap of the one
   before (the 2 x 2 mean; its ways at a side of 1 kept). A picture whose
   sides are not powers of two is not scaled (the game made 320 x 24 into
   512 x 32): its texels as they are at the top left of a texture of the
   next powers of two (up to 1024), its last column and row repeated into
   the rest, and the game draws that part of it (gl_draw.c does the same
   for the pictures not here).

   As T8 textures (libgl's paletted textures):
     - opaque: the game's palette's indices (exact, as libgl keeps them
       now), its levels the nearest entries of the means;
     - with alpha: its own palette of level 0's colours (exact: 256 or
       fewer), its levels the nearest entries of the means (the texture
       libgl made was CT16).
   Left out (the game loads them as before): the textures with a side under
   8 (libgl takes those as RGBA).

   ps2tex.bin (little-endian):

     head (32 bytes): char magic[4] "PTEX"; u32 version 1; u32 count;
         u32 off_index; u32 size (of the file); u32 pad[3]
     each texture: its CLUT (1 KiB, unless the game's palette) and its
         levels, 64-byte aligned, from offset 64
     index (at off_index): count entries of 128 bytes, sorted by key:
         char name[64]                  where it is from ("maps/e1m1.bsp
                                        wbrick1_5"), for its log
         u32  off_clut                  256 entries of R, G, B, A in index
                                        order; 0: the game's palette
         u32  off_level[7]              the levels, each as long as
                                        maxsdk's mx_tex_level_bytes says
                                        (libgl reads the upper ones from here
                                        as they lie)
         u16  w, h                      level 0's texels (powers of two, 8 or
                                        more)
         u16  pic_w, pic_h              the image's own size
         u8   levels                    w x h down, at most 7
         u8   flags                     1: alpha (some entry below 255);
                                        2: the game's palette (no CLUT here);
                                        16: a picture at the top left of a
                                        larger texture (the game draws
                                        pic_w / w, pic_h / h of it)
         u8   type                      0 wall, 1 skin, 2 sprite, 3 picture
         u8   pad
         u16  colours                   the CLUT's entries used
         u16  pad
         u64  key                       the hash of what the game gives
         u64  pad */
#include "conv.h"

#include <stdio.h>

/* its nearest entry (quant.c as Quake 2's and Quake III's; the quantizer
   is not needed: an image here has 256 colours at most) */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "quant.c"
#pragma GCC diagnostic pop

enum { IT_WALL, IT_SKIN, IT_SPRITE, IT_PIC };
#define MAX_LEVELS 7
#define MAX_SIZE 256 /* gl_max_size */
#define F_ALPHA 1
#define F_SHARED 2
#define F_PADDED 16

static u8 game_pal[256][4]; /* d_8to24table: gfx/palette.lmp, entry 255 alpha 0 */

static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static void put16(u8 *p, u32 v) { p[0] = (u8)v, p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) { p[0] = (u8)v, p[1] = (u8)(v >> 8), p[2] = (u8)(v >> 16), p[3] = (u8)(v >> 24); }

/* the key: as gl_draw.c's PS2_TexKey */
static u64 tex_key(int w, int h, int mip, int alpha, const u8 *d) {
  u64 k = 0xcbf29ce484222325ull;
  u8 head[6] = {(u8)w, (u8)(w >> 8), (u8)h, (u8)(h >> 8), (u8)!!mip, (u8)!!alpha};
  for (int i = 0; i < 6; i++)
    k = (k ^ head[i]) * 0x100000001b3ull;
  for (u32 i = 0, n = (u32)w * (u32)h; i < n; i++)
    k = (k ^ d[i]) * 0x100000001b3ull;
  return k;
}

/* ---- the game's steps ---- */

/* Mod_FloodFillSkin: the background (the first texel's colour, from the
   corner) filled with its neighbours' colours; the opaque black it looks
   for first is never found (it compares with 255 << 0): colour 0 */
static void flood_fill_skin(u8 *skin, int w, int h) {
  enum { FIFO = 0x1000 };
  u8 fill = skin[0];
  int filled = 0;
  if (fill == filled || fill == 255)
    return;
  static short fx[FIFO], fy[FIFO];
  int in = 0, out = 0;
  fx[in] = 0, fy[in] = 0, in = (in + 1) & (FIFO - 1);
  while (out != in) {
    int x = fx[out], y = fy[out], fdc = filled;
    u8 *pos = &skin[x + w * y];
    out = (out + 1) & (FIFO - 1);
#define STEP(off, dx, dy)                                                                                              \
  do {                                                                                                                 \
    if (pos[off] == fill) {                                                                                            \
      pos[off] = 255;                                                                                                  \
      fx[in] = (short)(x + (dx)), fy[in] = (short)(y + (dy));                                                          \
      in = (in + 1) & (FIFO - 1);                                                                                      \
    } else if (pos[off] != 255)                                                                                        \
      fdc = pos[off];                                                                                                  \
  } while (0)
    if (x > 0)
      STEP(-1, -1, 0);
    if (x < w - 1)
      STEP(1, 1, 0);
    if (y > 0)
      STEP(-w, 0, -1);
    if (y < h - 1)
      STEP(w, 0, 1);
#undef STEP
    skin[x + w * y] = (u8)fdc;
  }
}

/* GL_ResampleTexture: the nearest texel (outwidth a multiple of 4) */
static void resample(const u32 *in, int iw, int ih, u32 *out, int ow, int oh) {
  u32 step = (u32)iw * 0x10000 / (u32)ow;
  for (int i = 0; i < oh; i++, out += ow) {
    const u32 *row = in + iw * (i * ih / oh);
    u32 frac = step >> 1;
    for (int j = 0; j < ow; j++, frac += step)
      out[j] = row[frac >> 16];
  }
}

/* GL_MipMap, in place, as it is: the 2 x 2 mean of rows 2i and 2i + 1;
   with a height of 1 it does nothing (the level is the start of the one
   before), with a width of 1 it reads on into the next rows */
static void mipmap(u8 *in, int width, int height) {
  u8 *out = in;
  width <<= 2;
  height >>= 1;
  for (int i = 0; i < height; i++, in += width)
    for (int j = 0; j < width; j += 8, out += 4, in += 8)
      for (int c = 0; c < 4; c++)
        out[c] = (u8)((in[c] + in[4 + c] + in[width + c] + in[width + 4 + c]) >> 2);
}

/* ---- one texture ---- */

static int cmp(const void *a, const void *b) {
  u32 x = *(const u32 *)a, y = *(const u32 *)b;
  return x < y ? -1 : x > y;
}

struct made {
  u8 levels, flags, type;
  u16 w, h, pic_w, pic_h, colours;
  u8 clut[256][4];
  u8 *level[MAX_LEVELS];
  u32 level_bytes[MAX_LEVELS];
};

static void made_free(struct made *m) {
  for (int l = 0; l < MAX_LEVELS; l++)
    free(m->level[l]), m->level[l] = 0;
}

/* the texture GL_LoadTexture makes of w x h indices; 0, or -1 when it is
   not made here */
static int make(struct made *m, int type, const u8 *idx, int w, int h, int mip, int alpha) {
  memset(m, 0, sizeof *m);
  m->type = (u8)type, m->pic_w = (u16)w, m->pic_h = (u16)h;
  u32 s = (u32)w * (u32)h;
  /* GL_Upload8: alpha only with a transparent texel */
  if (alpha) {
    alpha = 0;
    for (u32 i = 0; i < s && !alpha; i++)
      alpha = idx[i] == 255;
  }
  /* GL_Upload32's size */
  int pw = 1, ph = 1;
  while (pw < w)
    pw <<= 1;
  while (ph < h)
    ph <<= 1;
  int pad = !mip && (pw != w || ph != h), sw = pw, sh = ph;
  if (!pad)
    sw = sw > MAX_SIZE ? MAX_SIZE : sw, sh = sh > MAX_SIZE ? MAX_SIZE : sh;
  if (sw > 1024 || sh > 1024 || sw < 8 || sh < 8)
    return -1;
  int scaled = !pad && (sw != w || sh != h);
  u32 n0 = (u32)sw * sh;
  /* level 0's indices (GL_ResampleTexture takes the nearest texel: the
     indices scaled are the RGBA scaled) */
  u8 *lv0 = malloc(n0);
  if (pad) {
    for (int y = 0; y < sh; y++)
      for (int x = 0; x < sw; x++)
        lv0[y * sw + x] = idx[(y < h ? y : h - 1) * w + (x < w ? x : w - 1)];
  } else if (scaled) {
    u32 *a = malloc(s * 4), *b = malloc(n0 * 4);
    for (u32 i = 0; i < s; i++)
      a[i] = idx[i];
    resample(a, w, h, b, sw, sh);
    for (u32 i = 0; i < n0; i++)
      lv0[i] = (u8)b[i];
    free(a), free(b);
  } else
    memcpy(lv0, idx, n0);
  m->flags = (u8)((alpha ? F_ALPHA : 0) | (pad ? F_PADDED : 0));
  m->w = (u16)sw, m->h = (u16)sh;
  /* the levels in RGBA: GL_Upload32's in place */
  u8 *rgba = malloc((size_t)n0 * 4);
  for (u32 i = 0; i < n0; i++)
    memcpy(rgba + 4 * i, game_pal[lv0[i]], 4);
  u8 *lv[MAX_LEVELS];
  int lw[MAX_LEVELS], lh[MAX_LEVELS], nlev = 1;
  lw[0] = sw, lh[0] = sh;
  lv[0] = 0;
  if (mip) {
    int cw = sw, ch = sh;
    while (nlev < MAX_LEVELS && (cw > 1 || ch > 1)) {
      mipmap(rgba, cw, ch);
      cw = cw > 1 ? cw >> 1 : 1, ch = ch > 1 ? ch >> 1 : 1;
      u32 k = (u32)cw * ch;
      lv[nlev] = malloc((size_t)k * 4);
      memcpy(lv[nlev], rgba, (size_t)k * 4);
      lw[nlev] = cw, lh[nlev] = ch, nlev++;
    }
  }
  m->levels = (u8)nlev;
  int np, chans = alpha ? 4 : 3;
  if (!alpha) {
    /* the game's palette (its 255 opaque: the game's RGB textures) */
    for (int i = 0; i < 256; i++)
      memcpy(m->clut[i], game_pal[i], 4), m->clut[i][3] = 255;
    np = 256;
    m->flags |= F_SHARED;
  } else {
    /* level 0's colours (index 255 the transparent one), each its entry */
    u32 keys[256], nu = 0;
    u8 seen[256] = {0};
    for (u32 i = 0; i < n0; i++)
      seen[lv0[i]] = 1;
    for (int i = 0; i < 256; i++)
      if (seen[i]) {
        const u8 *p = game_pal[i];
        keys[nu++] = (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
      }
    qsort(keys, nu, sizeof *keys, cmp);
    np = 0;
    for (u32 i = 0; i < nu; i++)
      if (!np || keys[i] != keys[i - 1]) {
        m->clut[np][0] = (u8)(keys[i] >> 24), m->clut[np][1] = (u8)(keys[i] >> 16);
        m->clut[np][2] = (u8)(keys[i] >> 8), m->clut[np][3] = (u8)keys[i];
        np++;
      }
  }
  m->colours = (u16)np;
  static struct nn t;
  nn_init(&t, (const u8(*)[4])m->clut, np, chans);
  for (int l = 0; l < nlev; l++) {
    /* as long as maxsdk's mx_tex_level_bytes (64-byte multiples) */
    u32 k = (u32)lw[l] * lh[l], bytes = (k + 63) & ~63u;
    u8 *o = calloc(1, bytes);
    for (u32 i = 0; i < k; i++)
      o[i] = (u8)(l == 0 ? (alpha ? nn_find(&t, game_pal[lv0[i]]) : lv0[i]) : nn_find(&t, lv[l] + 4 * i));
    m->level[l] = o, m->level_bytes[l] = bytes;
    free(lv[l]);
  }
  free(rgba), free(lv0);
  return 0;
}

/* ---- the file being written ---- */

static struct {
  cv_file *o;
  u8 *index;    /* made entries */
  u32 n, room;  /* entries made, room */
  u64 *seen;    /* the keys made, an open table (0: free) */
  u32 seen_mask;
  u32 at;       /* where the next texture goes */
  u32 kinds[4], shared, src;
  int r;
} w;

static int seen_add(u64 key) {
  if (!key)
    key = 1;
  u32 h = (u32)(key ^ key >> 32) & w.seen_mask;
  while (w.seen[h]) {
    if (w.seen[h] == key)
      return 0;
    h = (h + 1) & w.seen_mask;
  }
  w.seen[h] = key;
  return 1;
}

/* one image the game loads so: made and written, unless made before */
static void add(const char *from, const char *name, int type, const u8 *idx, int iw, int ih, int mip, int alpha) {
  if (w.r || iw <= 0 || ih <= 0 || iw > 1024 || ih > 1024)
    return;
  u64 key = tex_key(iw, ih, mip, alpha, idx);
  if (!seen_add(key))
    return;
  static struct made m;
  if (make(&m, type, idx, iw, ih, mip, alpha))
    return;
  if (w.n == w.room) {
    u32 room = w.room ? 2 * w.room : 1024;
    u8 *x = realloc(w.index, (size_t)room * 128);
    if (!x) {
      w.r = -1;
      made_free(&m);
      return;
    }
    memset(x + (size_t)w.room * 128, 0, (size_t)(room - w.room) * 128);
    w.index = x, w.room = room;
  }
  u8 *x = w.index + 128 * w.n++;
  snprintf((char *)x, 64, "%s%s%s", from, name[0] ? " " : "", name);
  if (!(m.flags & F_SHARED)) {
    put32(x + 64, w.at);
    w.r = cv_write(w.o, m.clut, 1024);
    w.at += 1024;
  }
  for (int l = 0; l < m.levels && !w.r; l++) {
    put32(x + 68 + 4 * l, w.at);
    w.r = cv_write(w.o, m.level[l], m.level_bytes[l]);
    w.at += m.level_bytes[l];
  }
  put16(x + 96, m.w), put16(x + 98, m.h), put16(x + 100, m.pic_w), put16(x + 102, m.pic_h);
  x[104] = m.levels, x[105] = m.flags, x[106] = m.type;
  put16(x + 108, m.colours);
  put32(x + 112, (u32)key), put32(x + 116, (u32)(key >> 32));
  w.kinds[m.type]++, w.shared += !!(m.flags & F_SHARED);
  made_free(&m);
}

static int cmp_key(const void *a, const void *b) {
  const u8 *p = a, *q = b;
  u64 x = rd32(p + 112) | (u64)rd32(p + 116) << 32, y = rd32(q + 112) | (u64)rd32(q + 116) << 32;
  return x < y ? -1 : x > y;
}

/* ---- the game's files ---- */

/* Mod_LoadTextures: the walls of the textures lump */
static void from_bsp(const char *nm, const u8 *d, u32 n) {
  if (n < 4 + 15 * 8 || rd32(d) != 29)
    return;
  u32 lo = rd32(d + 4 + 2 * 8), ll = rd32(d + 4 + 2 * 8 + 4);
  if (!ll || lo > n || ll > n - lo || ll < 4)
    return;
  const u8 *m = d + lo;
  u32 count = rd32(m);
  if (count > (ll - 4) / 4)
    return;
  for (u32 i = 0; i < count; i++) {
    u32 ofs = rd32(m + 4 + 4 * i);
    if (ofs == 0xffffffffu || ofs > ll || ll - ofs < 40)
      continue;
    const u8 *mt = m + ofs;
    char name[17];
    memcpy(name, mt, 16), name[16] = 0;
    u32 tw = rd32(mt + 16), th = rd32(mt + 20);
    if (!strncmp(name, "sky", 3) || !tw || !th || (tw & 15) || (th & 15) || tw > 1024 || th > 1024 ||
        (u64)tw * th / 64 * 85 > ll - ofs - 40)
      continue;
    add(nm, name, IT_WALL, mt + 40, (int)tw, (int)th, 1, 0);
  }
}

/* Mod_LoadAllSkins (the buffer is the game's: its flood fill changes it) */
static void from_mdl(const char *nm, u8 *d, u32 n) {
  if (n < 84 || memcmp(d, "IDPO", 4) || rd32(d + 4) != 6)
    return;
  int numskins = (int)rd32(d + 48), sw = (int)rd32(d + 52), sh = (int)rd32(d + 56);
  if (numskins < 1 || numskins > 32 || sw <= 0 || sh <= 0 || sh > 480 || sw > 1024)
    return;
  u32 s = (u32)sw * (u32)sh;
  u8 *skin = d + 84 + 4, *end = d + n, *p = d + 84;
  if (skin + s > end)
    return;
  for (int i = 0; i < numskins; i++) {
    if (p + 4 > end)
      return;
    if (rd32(p) == 0) { /* ALIAS_SKIN_SINGLE */
      if (p + 4 + s > end)
        return;
      flood_fill_skin(skin, sw, sh);
      add(nm, "", IT_SKIN, p + 4, sw, sh, 1, 0);
      p += 4 + s;
    } else {
      if (p + 8 > end)
        return;
      u32 g = rd32(p + 4);
      if (g < 1 || g > 64)
        return;
      p += 8 + 4 * g;
      for (u32 j = 0; j < g; j++) {
        if (p + s > end)
          return;
        flood_fill_skin(skin, sw, sh);
        add(nm, "", IT_SKIN, p, sw, sh, 1, 0);
        p += s;
      }
    }
  }
}

/* Mod_LoadSpriteModel: its frames, single or in groups */
static void from_spr(const char *nm, const u8 *d, u32 n) {
  if (n < 36 || memcmp(d, "IDSP", 4) || rd32(d + 4) != 1)
    return;
  u32 frames = rd32(d + 24);
  const u8 *p = d + 36, *end = d + n;
  for (u32 i = 0; i < frames && i < 1024; i++) {
    if (p + 4 > end)
      return;
    u32 g = 1, type = rd32(p);
    p += 4;
    if (type) {
      if (p + 4 > end)
        return;
      g = rd32(p);
      if (g < 1 || g > 1024)
        return;
      p += 4 + 4 * g;
    }
    for (u32 j = 0; j < g; j++) {
      if (p + 16 > end)
        return;
      int fw = (int)rd32(p + 8), fh = (int)rd32(p + 12);
      if (fw <= 0 || fh <= 0 || fw > 1024 || fh > 1024 || (u64)fw * fh > (u64)(end - p - 16))
        return;
      add(nm, "", IT_SPRITE, p + 16, fw, fh, 1, 1);
      p += 16 + (u32)fw * (u32)fh;
    }
  }
}

/* a picture (qpic_t: width, height, the indices) as GL_LoadPicTexture gets it */
static void from_qpic(const char *nm, const char *name, const u8 *d, u32 n) {
  if (n < 8)
    return;
  u32 pw = rd32(d), ph = rd32(d + 4);
  if (!pw || !ph || pw > 1024 || ph > 1024 || 8 + pw * ph > n)
    return;
  add(nm, name, IT_PIC, d + 8, (int)pw, (int)ph, 0, 1);
}

/* gfx.wad: its pictures (TYP_QPIC) not in the scrap, and conchars */
static void from_wad(const char *nm, const u8 *d, u32 n) {
  if (n < 12 || memcmp(d, "WAD2", 4))
    return;
  u32 count = rd32(d + 4), info = rd32(d + 8);
  if (info > n || count > (n - info) / 32)
    return;
  for (u32 i = 0; i < count; i++) {
    const u8 *l = d + info + 32 * i;
    u32 pos = rd32(l), size = rd32(l + 4);
    char name[17];
    for (int k = 0; k < 16; k++)
      name[k] = (char)(l[16 + k] >= 'A' && l[16 + k] <= 'Z' ? l[16 + k] + 32 : l[16 + k]);
    name[16] = 0;
    if (pos > n || size > n - pos)
      continue;
    if (!strcmp(name, "conchars") && size >= 128 * 128) {
      /* Draw_Init: 0 is transparent */
      u8 *c = malloc(128 * 128);
      for (int k = 0; k < 128 * 128; k++)
        c[k] = d[pos + k] ? d[pos + k] : 255;
      add(nm, "charset", IT_PIC, c, 128, 128, 0, 1);
      free(c);
    } else if (l[12] == 0x42 && size >= 8) { /* TYP_QPIC */
      u32 pw = rd32(d + pos), ph = rd32(d + pos + 4);
      if (pw < 64 && ph < 64) /* Draw_PicFromWad's scrap */
        continue;
      from_qpic(nm, name, d + pos, size);
    }
  }
}

static int ends(const char *s, const char *e) {
  size_t a = strlen(s), b = strlen(e);
  return a >= b && !strcmp(s + a - b, e);
}

/* the files of the paks it reads */
static int wanted(const char *n) {
  if (!strncmp(n, "maps/", 5) && ends(n, ".bsp"))
    return 1;
  if (!strncmp(n, "progs/", 6) && (ends(n, ".mdl") || ends(n, ".spr")))
    return 1;
  if (!strcmp(n, "gfx.wad"))
    return 1;
  return !strncmp(n, "gfx/", 4) && ends(n, ".lmp") && strcmp(n, "gfx/conback.lmp") &&
         strcmp(n, "gfx/palette.lmp") && strcmp(n, "gfx/colormap.lmp");
}

int cv_tex(const char *out, const char *gamedir) {
  pak_set *s = pak_open(gamedir);
  if (!s)
    return -1;
  /* the game's palette: id1's gfx/palette.lmp, or the mod's own */
  int pi = -1;
  for (int i = 0; i < pak_count(s) && pi < 0; i++)
    if (!strcmp(pak_name(s, i), "gfx/palette.lmp"))
      pi = i;
  u32 n = 0;
  u8 *d = pi >= 0 ? pak_read(s, pi, &n) : 0;
  if (!d || n < 768) {
    cv_log("no gfx/palette.lmp in %s", gamedir);
    free(d);
    pak_close(s);
    return -1;
  }
  for (int i = 0; i < 256; i++)
    game_pal[i][0] = d[3 * i], game_pal[i][1] = d[3 * i + 1], game_pal[i][2] = d[3 * i + 2], game_pal[i][3] = 255;
  game_pal[255][3] = 0;
  free(d);

  int total = 0;
  for (int i = 0; i < pak_count(s); i++)
    total += wanted(pak_name(s, i));
  /* written as made, a texture at a time (the whole file does not fit the
     PS2's memory): the head as zeros, the textures, the index, the head */
  memset(&w, 0, sizeof w);
  w.seen_mask = 65535;
  w.seen = calloc(w.seen_mask + 1, sizeof *w.seen);
  w.o = w.seen ? cv_open(out, 1) : 0;
  w.r = w.o ? 0 : -1;
  static const u8 zero[64];
  if (!w.r)
    w.r = cv_write(w.o, zero, 64);
  w.at = 64;
  int done = 0;
  for (int i = 0; i < pak_count(s) && !w.r; i++) {
    const char *nm = pak_name(s, i);
    if (!wanted(nm))
      continue;
    if (cv_cancel) {
      w.r = -1;
      break;
    }
    cv_progress("textures", (u32)done++, (u32)total);
    d = pak_read(s, i, &n);
    if (!d)
      continue;
    w.src += n;
    if (!strncmp(nm, "maps/", 5))
      from_bsp(nm, d, n);
    else if (ends(nm, ".mdl"))
      from_mdl(nm, d, n);
    else if (ends(nm, ".spr"))
      from_spr(nm, d, n);
    else if (!strcmp(nm, "gfx.wad"))
      from_wad(nm, d, n);
    else
      from_qpic(nm, "", d, n);
    free(d);
    if (w.n >= 60000) /* the table of keys */
      break;
  }
  cv_progress("textures", (u32)total, (u32)total);
  pak_close(s);
  /* the index, sorted by key */
  if (!w.r && w.n)
    qsort(w.index, w.n, 128, cmp_key);
  u32 off_index = w.at;
  if (!w.r && w.n)
    w.r = cv_write(w.o, w.index, w.n * 128);
  if (!w.r) {
    u8 head[32] = {0};
    memcpy(head, "PTEX", 4);
    put32(head + 4, 1), put32(head + 8, w.n), put32(head + 12, off_index), put32(head + 16, off_index + w.n * 128);
    w.r = cv_seek(w.o, 0) || cv_write(w.o, head, 32) ? -1 : 0;
  }
  int r = w.r;
  if (w.o)
    cv_close(w.o);
  if (r)
    cv_remove(out);
  else
    cv_log("%u textures (%u walls, %u skins, %u sprites, %u pictures; %u of the game's palette): "
           "%u KB of files, %u KB made",
           w.n, w.kinds[IT_WALL], w.kinds[IT_SKIN], w.kinds[IT_SPRITE], w.kinds[IT_PIC], w.shared, w.src / 1024,
           (off_index + w.n * 128) / 1024);
  free(w.index), free(w.seen);
  return r;
}
