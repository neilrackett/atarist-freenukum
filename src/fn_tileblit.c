/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/*
 * Drawing a tile of the tile cache into the level
 *
 * Everything moves in steps of half a tile, and the level stripe is
 * anchored on the tile grid, so a sprite's tile lands either on the
 * stripe's 16-pixel groups or 8 pixels off them. Off them, a keyed
 * blit goes through STDL's shift chain, which on a plain ST costs three
 * times the in-place merge (1.07ms a keyed 16x16 tile in place, 3.12
 * shifted, 1.41 for a 32x16 copy of it shifted by 8 in place: Hatari,
 * cycle-exact). So those tiles are drawn from such a copy instead,
 * made the first time a tile is wanted there and kept in a small
 * cache. A machine with a BLiTTER shifts on the chip and keeps the
 * plain blit.
 */

#include "fn_tileblit.h"
#include "fn.h"

/* --------------------------------------------------------------- */

/* a few frames' worth of sprites: the hero's four tiles and the
 * visible actors' */
#define FN_TILEBLIT_CACHE 32

typedef struct fn_tileblit_entry_t {
  const Uint8 * key;      /* the tile's pixel data */
  SDL_Surface * shifted;  /* 32x16, keyed: the tile 8 pixels in */
  Uint32 used;            /* when it was last wanted */
} fn_tileblit_entry_t;

static fn_tileblit_entry_t fn_tileblit_cache[FN_TILEBLIT_CACHE];
static Uint32 fn_tileblit_clock;
static int fn_tileblit_on = -1;     /* -1: not asked yet */

/* --------------------------------------------------------------- */

/* the tile shifted 8 pixels right in a 32x16 keyed surface, from the
 * cache or made in its least recently wanted slot; NULL without the
 * memory for one */
static SDL_Surface * fn_tileblit_shifted(SDL_Surface * tile)
{
  fn_tileblit_entry_t * e;
  int i, victim = 0;
  SDL_Rect r;

  fn_tileblit_clock++;
  for (i = 0; i < FN_TILEBLIT_CACHE; i++) {
    if (fn_tileblit_cache[i].key == tile->pixels) {
      fn_tileblit_cache[i].used = fn_tileblit_clock;
      return fn_tileblit_cache[i].shifted;
    }
    if (fn_tileblit_cache[i].used < fn_tileblit_cache[victim].used) {
      victim = i;
    }
  }

  e = &fn_tileblit_cache[victim];
  if (e->shifted == NULL) {
    e->shifted = STDL_CreateSurface(32, 16);
    if (e->shifted == NULL) {
      return NULL;
    }
    /* keyed by its mask, which the fills and the blit below make */
    STDL_SetColourKey(e->shifted, 1, STDL_TRANSPARENT);
  }
  STDL_FillRect(e->shifted, NULL, STDL_TRANSPARENT);
  r.x = 8;
  r.y = 0;
  r.w = 16;
  r.h = 16;
  STDL_BlitSurface(tile, NULL, e->shifted, &r);
  e->key = tile->pixels;
  e->used = fn_tileblit_clock;
  return e->shifted;
}

/* --------------------------------------------------------------- */

#ifdef FN_RENDER_CHECK
/* The render check (fn_level.c): every tile drawn from a shifted copy
 * is also drawn the plain way, each onto a scratch surface with the
 * same patterned background, and the two compared byte for byte.
 * fn_prof[19] counts the bytes that differed, [18]... is the level's;
 * [27] the tiles compared. */
extern volatile Uint32 fn_prof[32];
static void fn_tileblit_check(SDL_Surface * tile, SDL_Surface * shifted)
{
  static SDL_Surface * a, * b;
  SDL_Rect r;
  int i, y;
  if (a == NULL) {
    a = STDL_CreateSurface(48, 16);
    b = STDL_CreateSurface(48, 16);
    if (a == NULL || b == NULL) {
      return;
    }
  }
  for (y = 0; y < 16; y++) {
    for (i = 0; i < 48; i++) {
      STDL_PutPixel(a, i, y, (Uint8)((i * 3 + y * 5) & 15));
      STDL_PutPixel(b, i, y, (Uint8)((i * 3 + y * 5) & 15));
    }
  }
  r.x = 24;
  r.y = 0;
  SDL_BlitSurface(tile, NULL, a, &r);
  r.x = 16;
  r.y = 0;
  SDL_BlitSurface(shifted, NULL, b, &r);
  for (y = 0; y < 16; y++) {
    for (i = 0; i < 24; i++) {
      if (a->pixels[y * a->pitch + i] != b->pixels[y * b->pitch + i]) {
        fn_prof[19]++;
      }
    }
  }
  fn_prof[27]++;
}
#endif

int fn_tile_blit(SDL_Surface * src, SDL_Rect * srcrect,
    SDL_Surface * dst, SDL_Rect * dstrect)
{
  if (fn_tileblit_on < 0) {
    fn_tileblit_on = !(STDL_GetMachineInfo()->has_blitter
        && STDL_UseBlitter(-1));
  }
  if (fn_tileblit_on && srcrect == NULL && dstrect != NULL
      && src->w == 16 && src->h == 16 && src->mask != NULL
      && (src->flags & STDL_SRCKEY)
      && ((dstrect->x - dst->org_x) & 15) == 8) {
    SDL_Surface * shifted = fn_tileblit_shifted(src);
    if (shifted != NULL) {
      SDL_Rect r = *dstrect;
      int res;
#ifdef FN_RENDER_CHECK
      fn_tileblit_check(src, shifted);
#endif
      r.x -= 8;
      res = SDL_BlitSurface(shifted, NULL, dst, &r);
      /* write back what blitting the tile itself gives: its 16
       * pixels where any of it showed, the rows as clipped */
      dstrect->y = r.y;
      dstrect->h = r.h;
      dstrect->w = (r.w != 0) ? 16 : 0;
      return res;
    }
  }
  return SDL_BlitSurface(src, srcrect, dst, dstrect);
}
