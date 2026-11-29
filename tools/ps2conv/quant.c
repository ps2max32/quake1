/* The palette of an image's colours (included by tex.c): the nearest entry,
   Wu's quantizer and k-means rounds, as Quake III's tools/ps2conv/pak.c,
   from which this part is taken unchanged (so the games' textures are made
   the same way). */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define KMEANS 3 /* rounds after Wu's cut */

/* ---- the nearest palette entry (squared distance over ch channels; ties:
   the lowest index, as numpy's argmin) ---- */
struct nn {
  int n, ch;
  u8 pal[256][4];
  u8 order[256]; /* sorted by channel 0 */
  u8 key[256];
  /* a cache of the last answers */
  u32 cv[4096];
  u8 ci[4096];
  u8 cok[4096];
};
static void nn_init(struct nn *t, const u8 (*pal)[4], int n, int ch) {
  t->n = n, t->ch = ch;
  memcpy(t->pal, pal, (size_t)n * 4);
  for (int i = 0; i < n; i++)
    t->order[i] = (u8)i;
  for (int i = 1; i < n; i++) { /* insertion sort by channel 0, then index */
    u8 x = t->order[i];
    int j = i - 1;
    while (j >= 0 && t->pal[t->order[j]][0] > t->pal[x][0])
      t->order[j + 1] = t->order[j], j--;
    t->order[j + 1] = x;
  }
  for (int i = 0; i < n; i++)
    t->key[i] = t->pal[t->order[i]][0];
  memset(t->cok, 0, sizeof t->cok);
}
static int nn_find(struct nn *t, const u8 *p) {
  u32 v = p[0] | p[1] << 8 | p[2] << 16 | (t->ch == 4 ? (u32)p[3] << 24 : 0);
  u32 h = (v * 2654435761u) >> 20;
  if (t->cok[h] && t->cv[h] == v)
    return t->ci[h];
  /* from the entries nearest in channel 0 outwards, while that alone is no farther */
  int lo = 0, hi = t->n;
  while (lo < hi) {
    int m = (lo + hi) / 2;
    if (t->key[m] < p[0])
      lo = m + 1;
    else
      hi = m;
  }
  int best = -1;
  u32 bd = 0xFFFFFFFF;
  int up = lo, down = lo - 1;
  while (up < t->n || down >= 0) {
    int pick;
    u32 d0u = up < t->n ? (u32)(t->key[up] - p[0]) * (t->key[up] - p[0]) : 0xFFFFFFFF;
    u32 d0d = down >= 0 ? (u32)(p[0] - t->key[down]) * (p[0] - t->key[down]) : 0xFFFFFFFF;
    if (d0u <= d0d)
      pick = up++;
    else
      pick = down--;
    u32 d0 = d0u <= d0d ? d0u : d0d;
    if (d0 > bd)
      break;
    int e = t->order[pick];
    const u8 *q = t->pal[e];
    u32 d = d0;
    for (int c = 1; c < t->ch; c++) {
      int x = (int)p[c] - q[c];
      d += (u32)(x * x);
    }
    if (d < bd || (d == bd && e < best))
      bd = d, best = e;
  }
  t->cok[h] = 1, t->cv[h] = v, t->ci[h] = (u8)best;
  return best;
}

/* the squared distance from entry e to its nearest other entry (0xFFFFFFFF
   when it is alone): outwards from it in channel 0's order, as nn_find */
static u32 nn_apart(const struct nn *t, int e) {
  int at = 0;
  while (t->order[at] != e)
    at++;
  const u8 *p = t->pal[e];
  u32 bd = 0xFFFFFFFF;
  for (int dir = -1; dir <= 1; dir += 2)
    for (int j = at + dir; j >= 0 && j < t->n; j += dir) {
      int x = (int)t->key[j] - p[0];
      u32 d = (u32)(x * x);
      if (d >= bd)
        break;
      const u8 *q = t->pal[t->order[j]];
      for (int c = 1; c < t->ch; c++)
        d += (u32)((p[c] - q[c]) * (p[c] - q[c]));
      if (d < bd)
        bd = d;
    }
  return bd;
}

/* ---- Wu's quantizer (Xiaolin Wu, 1991) on RGB ---- */
#define WS 33
typedef struct {
  int r0, r1, g0, g1, b0, b1, vol;
} box;
struct wu {
  int64_t wt[WS * WS * WS], mr[WS * WS * WS], mg[WS * WS * WS], mb[WS * WS * WS], m2[WS * WS * WS];
};
#define IX(r, g, b) ((r) * WS * WS + (g) * WS + (b))
static int64_t vol(const box *c, const int64_t *m) {
  return m[IX(c->r1, c->g1, c->b1)] - m[IX(c->r1, c->g1, c->b0)] - m[IX(c->r1, c->g0, c->b1)] +
         m[IX(c->r1, c->g0, c->b0)] - m[IX(c->r0, c->g1, c->b1)] + m[IX(c->r0, c->g1, c->b0)] +
         m[IX(c->r0, c->g0, c->b1)] - m[IX(c->r0, c->g0, c->b0)];
}
static int64_t bottom(const box *c, int dir, const int64_t *m) {
  switch (dir) {
  case 0:
    return -m[IX(c->r0, c->g1, c->b1)] + m[IX(c->r0, c->g1, c->b0)] + m[IX(c->r0, c->g0, c->b1)] - m[IX(c->r0, c->g0, c->b0)];
  case 1:
    return -m[IX(c->r1, c->g0, c->b1)] + m[IX(c->r1, c->g0, c->b0)] + m[IX(c->r0, c->g0, c->b1)] - m[IX(c->r0, c->g0, c->b0)];
  default:
    return -m[IX(c->r1, c->g1, c->b0)] + m[IX(c->r1, c->g0, c->b0)] + m[IX(c->r0, c->g1, c->b0)] - m[IX(c->r0, c->g0, c->b0)];
  }
}
static int64_t top(const box *c, int dir, int pos, const int64_t *m) {
  switch (dir) {
  case 0:
    return m[IX(pos, c->g1, c->b1)] - m[IX(pos, c->g1, c->b0)] - m[IX(pos, c->g0, c->b1)] + m[IX(pos, c->g0, c->b0)];
  case 1:
    return m[IX(c->r1, pos, c->b1)] - m[IX(c->r1, pos, c->b0)] - m[IX(c->r0, pos, c->b1)] + m[IX(c->r0, pos, c->b0)];
  default:
    return m[IX(c->r1, c->g1, pos)] - m[IX(c->r1, c->g0, pos)] - m[IX(c->r0, c->g1, pos)] + m[IX(c->r0, c->g0, pos)];
  }
}
static u64 sq3(int64_t r, int64_t g, int64_t b) {
  return (u64)(u32)r * (u32)r + (u64)(u32)g * (u32)g + (u64)(u32)b * (u32)b;
}
static double var(const struct wu *w, const box *c) {
  double dr = (double)vol(c, w->mr), dg = (double)vol(c, w->mg), db = (double)vol(c, w->mb);
  double xx = (double)vol(c, w->m2), wt = (double)vol(c, w->wt);
  return wt > 0 ? xx - (dr * dr + dg * dg + db * db) / wt : 0;
}
static double maximize(const struct wu *w, const box *c, int dir, int first, int last, int *cut, int64_t wr,
                       int64_t wg, int64_t wb, int64_t ww) {
  int64_t br = bottom(c, dir, w->mr), bg = bottom(c, dir, w->mg), bb = bottom(c, dir, w->mb), bw = bottom(c, dir, w->wt);
  double max = 0;
  *cut = -1;
  for (int i = first; i < last; i++) {
    int64_t hr = br + top(c, dir, i, w->mr), hg = bg + top(c, dir, i, w->mg), hb = bb + top(c, dir, i, w->mb);
    int64_t hw = bw + top(c, dir, i, w->wt);
    if (!hw)
      continue;
    /* the sums are below 2^32 and their squares' sum below 2^53: in
       integers, exact, as the doubles were (the EE has no double FPU) */
    double t = (double)sq3(hr, hg, hb) / (double)hw;
    hr = wr - hr, hg = wg - hg, hb = wb - hb, hw = ww - hw;
    if (!hw)
      continue;
    t += (double)sq3(hr, hg, hb) / (double)hw;
    if (t > max)
      max = t, *cut = i;
  }
  return max;
}
static int wu_cut(const struct wu *w, box *s1, box *s2) {
  int64_t wr = vol(s1, w->mr), wg = vol(s1, w->mg), wb = vol(s1, w->mb), ww = vol(s1, w->wt);
  int cr, cg, cb;
  double mr = maximize(w, s1, 0, s1->r0 + 1, s1->r1, &cr, wr, wg, wb, ww);
  double mg = maximize(w, s1, 1, s1->g0 + 1, s1->g1, &cg, wr, wg, wb, ww);
  double mb = maximize(w, s1, 2, s1->b0 + 1, s1->b1, &cb, wr, wg, wb, ww);
  int dir;
  if (mr >= mg && mr >= mb) {
    dir = 0;
    if (cr < 0)
      return 0;
  } else
    dir = mg >= mr && mg >= mb ? 1 : 2;
  s2->r1 = s1->r1, s2->g1 = s1->g1, s2->b1 = s1->b1;
  if (dir == 0)
    s2->r0 = s1->r1 = cr, s2->g0 = s1->g0, s2->b0 = s1->b0;
  else if (dir == 1)
    s2->g0 = s1->g1 = cg, s2->r0 = s1->r0, s2->b0 = s1->b0;
  else
    s2->b0 = s1->b1 = cb, s2->r0 = s1->r0, s2->g0 = s1->g0;
  s1->vol = (s1->r1 - s1->r0) * (s1->g1 - s1->g0) * (s1->b1 - s1->b0);
  s2->vol = (s2->r1 - s2->r0) * (s2->g1 - s2->g0) * (s2->b1 - s2->b0);
  return 1;
}

/* k colours (RGB, alpha 128) for the texels: Wu's cut, then k-means; the
   number made in *got. The texels as their distinct colours, each with its
   count (and the first texel that has it): the sums are the same */
struct uc {
  u8 c[4];
  u32 n, first;
};
static struct wu wu_mem; /* 1.4 MB: one at a time */
static void wu_palette(const struct uc *px, u32 npx, int k, u8 (*pal)[4], int *got) {
  struct wu *w = &wu_mem;
  memset(w, 0, sizeof *w);
  for (u32 i = 0; i < npx; i++) {
    const u8 *p = px[i].c;
    int64_t n = px[i].n;
    int ix = IX((p[0] >> 3) + 1, (p[1] >> 3) + 1, (p[2] >> 3) + 1);
    w->wt[ix] += n, w->mr[ix] += p[0] * n, w->mg[ix] += p[1] * n, w->mb[ix] += p[2] * n;
    w->m2[ix] += (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]) * n;
  }
  /* the cumulative moments */
  for (int r = 1; r < WS; r++) {
    int64_t a[WS] = {0}, ar[WS] = {0}, ag[WS] = {0}, ab[WS] = {0}, a2[WS] = {0};
    for (int g = 1; g < WS; g++) {
      int64_t l = 0, lr = 0, lg = 0, lb = 0, l2 = 0;
      for (int b = 1; b < WS; b++) {
        int i1 = IX(r, g, b), i2 = IX(r - 1, g, b);
        l += w->wt[i1], lr += w->mr[i1], lg += w->mg[i1], lb += w->mb[i1], l2 += w->m2[i1];
        a[b] += l, ar[b] += lr, ag[b] += lg, ab[b] += lb, a2[b] += l2;
        w->wt[i1] = w->wt[i2] + a[b], w->mr[i1] = w->mr[i2] + ar[b], w->mg[i1] = w->mg[i2] + ag[b];
        w->mb[i1] = w->mb[i2] + ab[b], w->m2[i1] = w->m2[i2] + a2[b];
      }
    }
  }
  box cube[256];
  double vv[256];
  cube[0] = (box){0, 32, 0, 32, 0, 32, 32 * 32 * 32};
  int next = 0, n = k;
  for (int i = 1; i < k; i++) {
    if (wu_cut(w, &cube[next], &cube[i])) {
      vv[next] = cube[next].vol > 1 ? var(w, &cube[next]) : 0;
      vv[i] = cube[i].vol > 1 ? var(w, &cube[i]) : 0;
    } else {
      vv[next] = 0;
      i--;
    }
    next = 0;
    double t = vv[0];
    for (int j = 1; j <= i; j++)
      if (vv[j] > t)
        t = vv[j], next = j;
    if (t <= 0) {
      n = i + 1;
      break;
    }
  }
  int m = 0;
  for (int i = 0; i < n; i++) {
    int64_t wt = vol(&cube[i], w->wt);
    if (!wt)
      continue;
    pal[m][0] = (u8)((vol(&cube[i], w->mr) + wt / 2) / wt), pal[m][1] = (u8)((vol(&cube[i], w->mg) + wt / 2) / wt);
    pal[m][2] = (u8)((vol(&cube[i], w->mb) + wt / 2) / wt), pal[m][3] = 128;
    m++;
  }
  *got = m;
}

/* k-means rounds over ch channels: each entry the mean of its texels */
static struct nn nn_mem;
static u32 dist2(const u8 *p, const u8 *q, int ch) {
  u32 d = 0;
  for (int c = 0; c < ch; c++)
    d += (u32)((p[c] - q[c]) * (p[c] - q[c]));
  return d;
}
static void kmeans(const struct uc *px, u32 npx, u8 (*pal)[4], int n, int ch, int rounds) {
  static int64_t sum[256][4];
  static u32 cnt[256], apart[256];
  /* each colour's entry of the round before: still its only nearest when
     four times its distance is below the entry's distance to its nearest
     other one, squared (the triangle inequality), so no search */
  s16 *was = malloc((size_t)(npx ? npx : 1) * sizeof *was);
  for (u32 i = 0; i < npx; i++)
    was[i] = -1;
  for (int it = 0; it < rounds; it++) {
    nn_init(&nn_mem, (const u8(*)[4])pal, n, ch);
    for (int e = 0; e < n; e++)
      apart[e] = nn_apart(&nn_mem, e);
    memset(sum, 0, sizeof sum), memset(cnt, 0, sizeof cnt);
    for (u32 i = 0; i < npx; i++) {
      int e = was[i];
      if (e < 0 || (u64)dist2(px[i].c, pal[e], ch) * 4 >= apart[e])
        e = was[i] = (s16)nn_find(&nn_mem, px[i].c);
      for (int c = 0; c < ch; c++)
        sum[e][c] += (int64_t)px[i].c[c] * px[i].n;
      cnt[e] += px[i].n;
    }
    for (int e = 0; e < n; e++)
      if (cnt[e])
        for (int c = 0; c < ch; c++)
          pal[e][c] = (u8)((sum[e][c] + cnt[e] / 2) / cnt[e]);
  }
  free(was);
}

/* n colours for the texels (w x h x 4): Wu and k-means in RGB; with alpha,
   the entries left to the texels farthest from the ones there are and
   k-means in RGBA (as the Python tool after libimagequant). The count in *got */
static void palette(const struct uc *a, u32 npx, int alpha, int n, u8 (*pal)[4], int *got) {
  int m;
  wu_palette(a, npx, n, pal, &m);
  kmeans(a, npx, pal, m, 3, KMEANS);
  if (alpha && m < n) {
    /* each texel's distance to its nearest entry, brought down by each
       entry added: one pass an entry, no search */
    /* the farthest texel: the first in the image of those as far */
    u32 *dist = malloc((size_t)npx * sizeof *dist);
    nn_init(&nn_mem, (const u8(*)[4])pal, m, 4);
    u32 bd = 0, bi = 0;
    for (u32 i = 0; i < npx; i++) {
      const u8 *p = a[i].c, *q = pal[nn_find(&nn_mem, p)];
      u32 d = 0;
      for (int c = 0; c < 4; c++)
        d += (u32)((p[c] - q[c]) * (p[c] - q[c]));
      dist[i] = d;
      if (d > bd || (d == bd && d && a[i].first < a[bi].first))
        bd = d, bi = i;
    }
    while (m < n && bd) {
      u8 q[4];
      memcpy(q, a[bi].c, 4);
      memcpy(pal[m++], q, 4);
      bd = 0, bi = 0;
      for (u32 i = 0; i < npx; i++) {
        const u8 *p = a[i].c;
        int d0 = p[0] - q[0], d1 = p[1] - q[1], d2 = p[2] - q[2], d3 = p[3] - q[3];
        u32 d = (u32)(d0 * d0 + d1 * d1 + d2 * d2 + d3 * d3);
        if (d < dist[i])
          dist[i] = d;
        d = dist[i];
        if (d > bd || (d == bd && d && a[i].first < a[bi].first))
          bd = d, bi = i;
      }
    }
    free(dist);
  }
  if (alpha)
    kmeans(a, npx, pal, m, 4, 12);
  *got = m;
}

