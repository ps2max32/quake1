# Quake on maxsdk (PS2)

id's GLQuake (`WinQuake/`, GPL) built for the PS2 with `libs/maxsdk` (clang, R5900) by
`Makefile`. The port is in `ps2/`; the engine is id's, its changes under `#ifdef __PS2__`
(among them `mathlib.c`: no `double sqrt` declaration; `snd_dma.c`, `snd_mem.c`,
`sound.h`: the SPU2's sound, below).

```
make [FRAMES=n] [ARGS="+map e1m1"]     $(OUT)/quake1.elf (build/games/quake1)
make run                               copies the retail ID1/PAK0, PAK1 (Q1DATA) to
                                       build/pcsx2-test/id1 and runs it in PCSX2
make -C pc [FRAMES=n] [ARGS=...] run   the same engine on the PC's OpenGL (below)
make pak                               build/pcsx2-test/id1/ps2snd.bin: the sounds as SPU
                                       ADPCM, ps2tex.bin: the images as paletted
                                       textures (tools/ps2conv, C, on the PC)
make convert                           CONVERT.ELF: the same converter on the PS2 (the
                                       game.ini's setup=: the user's data made there
                                       after its download or when Play finds it not made,
                                       without a screen: the shell shows the progress;
                                       ps2/<game>/ beside the game)
```

`FRAMES=n` ends the program after n drawn frames with a picture (`host:quake1.tga`) and
the test end marker; `ARGS` is added to the command line. Without `ARGS` the demos play.
`FIXEDFPS=50` makes the game's time 1/50 s a frame instead of the clock's, so the picture
at frame n does not depend on the speed (lightstyles, sky, water, animations).
`ARGS="+timedemo demo1"` ends the program when the timedemo is done, its result the last
console line (`PROF=1`: with a profile of the timedemo), then a `ps2: timedemo` line (time
and TLB refills a frame, swap) and with beam racing a `ps2: beam` line (passes late or
overtaken by the beam, frames shown at a strip, a field's passes); `VMHIST=1` writes each
32 KiB page's TLB refills of the timedemo to `host:quake1.hist`
(`libs/maxsdk/tools/vmhist.py <map> <hist>` names them by object).

The PC build (`pc/`) is the reference for libgl: the same `WinQuake/` sources (id's GL
paths, not the `__PS2__` ones), vid_ps2.c's GL state and command line, 640 x 512, drawn
off screen through EGL (Mesa's llvmpipe), time 1/50 s a frame. Its `quake1-pc.tga` and the
PS2 build's `quake1.tga` (with `FIXEDFPS=50`) at the same `FRAMES` and `ARGS` show the
same view; what differs is libgl's.

| Part | How |
|---|---|
| Textures | `ps2tex.bin` (`tools/ps2conv/tex.c`, `make pak` or CONVERT.ELF, as Quake 2's): every image of the paks the game gives `GL_LoadTexture` (the maps' walls but the sky, the models' skins after `Mod_LoadAllSkins`' flood fill, the sprites' frames, the pictures of `gfx.wad` and `gfx/`, the charset), made as `GL_Upload8` and `GL_Upload32` make it (the sides made powers of two by `GL_ResampleTexture`, at most 256, the levels by `GL_MipMap`), as T8: the opaque ones as the game's palette's indices (exact), those with transparent texels with a palette of their own (exact; libgl made them CT16, the charset about a fifth too bright). The game maps it and finds a texture there by a hash of what `GL_LoadTexture` is given (`WinQuake/gl_draw.c`'s `PS2_LoadTex`, libgl's `mxgl_TexImageMapped`): nothing is scaled or mipmapped as a map loads, and a texture's upper levels are read from the file, given up without a write when memory is short. A picture whose sides are not powers of two is not scaled, with the file or without it, but drawn from the top left of a larger texture (`conback` 320 x 200 as it is, where the game made it 256 x 256; `glpic_t`'s `sh`, `th`). `timedemo demo1` in 1080i: 80.2 fps (80.3 without it), its first frames 0.65 s sooner |
| Renderer | GLQuake's on `libs/libgl` (OpenGL 1.1 subset on the GS); its lightmaps are `GL_LUMINANCE` with blend `ZERO, ONE_MINUS_SRC_COLOR`, which libgl draws as `Cd * As`; `gl_keeptjunctions 1` (id's 0 drops the points on the polygons' edges: the T-junctions left showed as red dots and stripes, the clear colour, along the edges) |
| Video | `ps2/vid_ps2.c`: the TV's mode, NTSC 640 x 448 or PAL 640 x 512 (the console's), or 1080i, with or without beam racing, 16 or 24-bit colour (below); `gl_max_size 256`, trilinear, the textures' top levels left out only while GS memory overflows or the swap file is read (`gl_ps2texquality -1`, libgl's `MXGL_TEX_AUTO`; 0, 1, 2: that many levels always; `gl_ps2texlimits 120,80,30`); dynamic lights in the lightmaps (`gl_flashblend 0`); the status bar every frame |
| Files | stdio on the IOP file server (`host:`), `ps2/ps2_file.c`; `-basedir host:` |
| Input | pad 0: d-pad arrows, left stick moves, right stick turns, R1 attack (CTRL), X enter/jump, O back in the menus and the console, START menu, L3 + R3 (both sticks pressed) the counters on/off, SELECT scores; in play O, square, triangle, R2, L1, L2 are AUX1..6 (bind them) |
| Memory | maxsdk's virtual memory: `malloc` in up to 128 MiB, paged to the system's swap file; the hunk 16 MiB (`-mem <MiB>`); `Hunk_TempAlloc` (the files a load reads) from a heap of pages of its own, whose freed pages go back without a write to the swap file (as Quake III's temp memory), and the hunk's freed memory not cleared when freed (it is when handed out: no pages of the old map touched again at a map change); built into VM (an MXOS program, started by the kernel), only maxsdk, libc and libgl in physical memory; libgl's pinned memory (what the GS reads by DMA) taken from the frames as needed, the textures' larger levels pageable; stack 1 MiB. In PCSX2 only on the EE interpreter (`PCSX2_EE=interp`: the recompiler raises no TLB misses) |
| Sound | the SPU2's voices (`ps2/snd_ps2.c`, as Quake 2's and Quake III's): `snd_dma.c` keeps its channels and they go to maxsdk's sound channels (`mx/snd.h`, mxsnd on the IOP) once a frame, in place of the mixer: a dynamic channel started since the last frame is played, the ambient and static sounds, which loop, as a loop a sound with the volumes of all its channels. A sound is SPU ADPCM at its own rate (16 bytes for 28 samples): `ps2snd.bin`'s, which the game maps (its pages read from the file when first touched and given up without a write), copied into SPU RAM (1.8 MiB) when it first plays (the short ones while the level loads, the others by a thread beside the game), those used longest ago leaving it when it is full; its `sfxcache_t` is the sound's own (`sound.h`), not in the cache (`zone.c`'s `Cache_Move` found the owner of so small a block 0). `make pak` or CONVERT.ELF makes `ps2snd.bin` (`tools/ps2conv`: every .wav of the paks); the game takes `ps2/<game>/ps2snd.bin` next to it, else `<basedir>/<game>/ps2snd.bin`. Without it id's mixer (`snd_dma.c`, `snd_mix.c`) at 22050 Hz 16-bit stereo into a ring, sent to mxsnd's PCM stream; `-ps2spu`: the SPU2's voices all the same (each sound encoded as the level loads), `-ps2mixer`: the mixer. `timedemo demo1` in 1080i: 79.5 fps with the SPU2's voices, 78.0 with the mixer |
| Math | float literals (`-cl-single-precision-constant`) and float math.h (`ps2/ps2_math.h`): the FPU has no doubles |

Not done: CD audio (id's null driver), network play (loopback only).

## Video mode

Options, Video Options chooses the mode and Apply sets it (`vid_ps2mode`, kept in the config): `auto`
(the default) is the system's, MXOS's `video.mode`; the others are the modes MXOS allows on
this TV (`video.allowed`: `480i`, `480p`, `720p`, `1080i`, ...), by name. Every mode is drawn
as the system draws (libgl's `MXGL_SYSTEM`: the shell's `video.beam`, `video.depth`,
`video.deflicker`). In the 720 and 1080 line modes the 3D is drawn on all of the screen, the
2D (console, status bar, menus) is laid out in 640 x 360.

- Beam racing (libgl's `MXGL_BEAM`): one buffer of a field's lines, drawn in strips just
  ahead of the beam every field. It leaves GS memory for twice the textures in the TV's mode
  (3.6 MiB instead of 1.8, PAL 1.5). A frame is shown from the next strip on (libgl's
  `mxgl_beam_tune`), so the game is not held to a frame a field: `timedemo demo1` in
  1080i 77.9 fps (SCPH-90006, 2026-11-29; 59.0 with a frame a field).
- 24-bit colour (`MXGL_RGB24`) with beam racing in the TV's modes (3.3 MiB for textures);
  16-bit (dithered) otherwise.

Beam racing takes 2 MiB more of pinned memory while it is on. When the world's buffer object
does not fit, the world is drawn from its polygons' own vertices.

On the PS2 (2026-10-31, the 1080i-only build before the switch): the demo loop at 59 to 61
fps, the `start` map at 60; no pass late. World polygons are drawn with `mxgl_DrawPolygon`
(`WinQuake/gl_rsurf.c`), alias models with `mxgl_MultiDraw`, the lightmaps buffer is a
byte a texel (GL_LUMINANCE only), and the palette goes to libgl (`mxgl_Palette`:
8-bit textures). `make PROF=1` profiles the second half of a `FRAMES` run
(`libs/maxsdk/tools/prof.py <elf> <log>`).
