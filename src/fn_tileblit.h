/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/*
 * Drawing a tile of the tile cache into the level
 */

#ifndef FN_TILEBLIT_H
#define FN_TILEBLIT_H

#include <SDL.h>

/**
 * SDL_BlitSurface for the actors', the hero's, the bots' and the
 * shots' tiles. On a machine without a BLiTTER a keyed 16x16 tile
 * drawn 8 pixels off the target's 16-pixel groups is drawn from a
 * copy shifted by those 8 pixels, kept in a small cache: the CPU then
 * merges it in place instead of shifting it, 1.4ms a tile on a plain
 * ST against 3.1. Anything else is SDL_BlitSurface itself.
 *
 * @return what SDL_BlitSurface returns.
 */
int fn_tile_blit(SDL_Surface * src, SDL_Rect * srcrect,
    SDL_Surface * dst, SDL_Rect * dstrect);

#endif /* FN_TILEBLIT_H */
