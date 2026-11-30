/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/*******************************************************************
 *
 * Project: FreeNukum 2D Jump'n Run
 * File:    Level functions
 *
 * *****************************************************************
 *
 * Copyright 2007-2008 Wolfgang Silbermayr
 *
 * *****************************************************************
 *
 * This file is part of Freenukum.
 * 
 * Freenukum is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 * 
 * Freenukum is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 *******************************************************************/

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* --------------------------------------------------------------- */

#include "fn_level.h"
#include "fn_sound.h"
#include "fn_actor.h"
#include "fn_hero.h"
#include "fn_object.h"
#include "fn_collision.h"

/* --------------------------------------------------------------- */

fn_level_t * fn_level_load(int fd,
    fn_environment_t * env)
{
  size_t i = 0;
  fn_level_t * lv;
  Uint16 tilenr;
  Uint8 uppertile;
  Uint8 lowertile;

  /* The level is composed in a stripe that follows the camera
   * (STDL_SetSurfaceOrigin); a full-level surface would need
   * almost 3MB, which does not fit small machines. Every cell of
   * the stripe is painted - backdrop, black or a tile - so it is
   * opaque, and asking for no colour key saves the transparency
   * mask a surface this size would otherwise carry (and blits it
   * to the screen faster).
   *
   * A stripe as wide as the level never has to move sideways, so
   * horizontal scrolling reuses everything already composed. That
   * costs 224K, which a 1MB ST does not have once the tile cache
   * is loaded, so below FN_LEVEL_STRIPE_RESERVE of headroom the
   * stripe is narrow and gets re-anchored as the camera travels.
   *
   * Either way it is claimed first: it is by far the biggest block
   * the game asks for, and it has to come out of the one
   * contiguous run that is still large enough for it. */
  int stripe_tiles = FN_LEVEL_WIDTH;
  SDL_Surface * surface;
  {
    unsigned long full = (unsigned long)FN_LEVEL_WIDTH
      * FN_TILE_WIDTH / 2
      * FN_TILE_HEIGHT * (FN_LEVELWINDOW_HEIGHT + 4);

    if (fn_heap_largest_free() < full + FN_LEVEL_STRIPE_RESERVE) {
      stripe_tiles = FN_LEVEL_STRIPE_TILES;
    }
  }
  surface = fn_environment_create_opaque_surface(
      env,
      FN_TILE_WIDTH * stripe_tiles,
      FN_TILE_HEIGHT * (FN_LEVELWINDOW_HEIGHT + 4));
  if (surface == NULL && stripe_tiles != FN_LEVEL_STRIPE_TILES) {
    stripe_tiles = FN_LEVEL_STRIPE_TILES;
    surface = fn_environment_create_opaque_surface(
        env,
        FN_TILE_WIDTH * stripe_tiles,
        FN_TILE_HEIGHT * (FN_LEVELWINDOW_HEIGHT + 4));
  }
  if (surface == NULL) {
    fprintf(stderr, "Not enough memory for the level surface.\n");
    return NULL;
  }

  fn_heap_report("level stripe done");

  lv = malloc(sizeof(fn_level_t));
  if (lv == NULL) {
    SDL_FreeSurface(surface);
    return NULL;
  }
  memset(lv, 0, sizeof(fn_level_t));
  lv->surface_fixed = NULL;
  lv->surface = surface;
  lv->stripe_tiles = (Uint16)stripe_tiles;
  lv->stripe_x = 0;

  lv->environment = env;

  lv->animated_frames = 0;

  lv->levelpassed = 0;

  lv->num_shots = 0;

  lv->actors = NULL;
  lv->bots = NULL;
  lv->shots = NULL;
  lv->interactor = NULL;

  lv->laserbeams_off = 0;

  lv->prev_valid = 0;
  lv->screen_refresh = 0;
  lv->num_carry_dirty = 0;

  lv->do_play = 1;

  /* Stream the level map through a small buffer. Two 1-byte reads
   * per tile cost a system call each and alone took seconds per
   * level, but holding the whole 23K map in one block while the
   * level is being built is more than a 1MB machine can spare. */
  Uint8 levelmap[512];
  size_t mapfill = 0;
  size_t mappos = 0;

  while (i != FN_LEVEL_HEIGHT * FN_LEVEL_WIDTH)
  {
    size_t x = i%FN_LEVEL_WIDTH;
    size_t y = i/FN_LEVEL_WIDTH;

    /* we don't only want to run on big-endian systems,
     * so we load the bytes separately.
     */
    if (mappos + 2 > mapfill) {
      ssize_t n;
      mapfill = 0;
      mappos = 0;
      n = read(fd, levelmap, sizeof(levelmap));
      if (n > 0) {
        mapfill = (size_t)n;
      }
    }
    if (mappos + 2 <= mapfill) {
      lowertile = levelmap[mappos];
      uppertile = levelmap[mappos + 1];
      mappos += 2;
    } else {
      lowertile = 0;
      uppertile = 0;
    }
    tilenr = (uppertile << 8) | lowertile;

    if ((tilenr >= 4) && (tilenr <= 0x2fe0)) {
      lv->tiles[y][x] = tilenr / 0x20;
      lv->solid[y][x] = (tilenr >= 0x1800);
    }

    fn_hero_t * hero = fn_environment_get_hero(env);

    switch(tilenr) {
      case 0x0080: /* written text on black screen */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_TEXT_ON_SCREEN_BACKGROUND, x, y);
        break;
      case 0x0100: /* blue high voltage flash */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_HIGH_VOLTAGE_FLASH_BACKGROUND, x, y);
        break;
      case 0x0180: /* red flash light */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_RED_FLASHLIGHT_BACKGROUND, x, y);
        break;
      case 0x0200: /* blue high voltage flash */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BLUE_FLASHLIGHT_BACKGROUND, x, y);
        break;
      case 0x0280: /* key panel on the wall */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_KEYPANEL_BACKGROUND, x, y);
        break;
      case 0x0300: /* red rotation light */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_RED_ROTATIONLIGHT_BACKGROUND, x, y);
        break;
      case 0x0380: /* flashing up arrow */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_UPARROW_BACKGROUND, x, y);
        break;
      case 0x0400: /* background blinking blue box */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BLUE_LIGHT_BACKGROUND1, x, y);
        break;
      case 0x0420: /* background blinking blue box */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BLUE_LIGHT_BACKGROUND2, x, y);
        break;
      case 0x0440: /* background blinking blue box */
        fn_level_add_initial_actor(lv,
          FN_ACTOR_BLUE_LIGHT_BACKGROUND3, x, y);
        break;
      case 0x0460: /* background blinking blue box */
        fn_level_add_initial_actor(lv,
          FN_ACTOR_BLUE_LIGHT_BACKGROUND4, x, y);
        break;
      case 0x0480: /* background green poison liquid */
        fn_level_add_initial_actor(lv,
          FN_ACTOR_GREEN_POISON_BACKGROUND, x, y);
        break;
      case 0x0500: /* background lava */
        fn_level_add_initial_actor(lv,
          FN_ACTOR_LAVA_BACKGROUND, x, y);
        break;
      case 0x1800: /* solid wall which can be shot */
        lv->tiles[y][x] = 0x17E0/0x20;
        fn_level_add_initial_actor(lv,
          FN_ACTOR_SHOOTABLE_WALL, x, y);
        break;
      case 0x1C00: /* center conveyor */
        lv->tiles[y][x] = SOLID_BLACK; 
        lv->solid[y][x] = 1;

        /*
        fn_level_add_initial_actor(lv,
          FN_ACTOR_CONVEYOR_RIGHTMOVING_CENTER, x, y);
          */
        break;
      case 0x3000: /* grey box, empty */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
          FN_ACTOR_BOX_GREY_EMPTY, x, y);
        break;
      case 0x3001: /* lift */
        lv->solid[y][x] = 1;
        fn_level_add_initial_actor(lv,
          FN_ACTOR_LIFT, x, y);
        break;
      case 0x3002: /* left end of left-moving conveyor */
        lv->tiles[y][x] = SOLID_CONVEYORBELT_LEFTEND;
        lv->solid[y][x] = 1;
        break;
      case 0x3003: /* right end of left-moving conveyor */
        lv->tiles[y][x] = SOLID_BLACK; 
        lv->solid[y][x] = 1;
        fn_level_add_initial_actor(lv,
            FN_ACTOR_CONVEYOR_LEFTMOVING_RIGHTEND, x, y);
        break;
      case 0x3004: /* left end of right-moving conveyor */
        lv->tiles[y][x] = SOLID_CONVEYORBELT_LEFTEND;
        lv->solid[y][x] = 1;
        break;
      case 0x3005: /* right end of right-moving conveyor */
        lv->tiles[y][x] = SOLID_BLACK; 
        lv->solid[y][x] = 1;
        fn_level_add_initial_actor(lv,
            FN_ACTOR_CONVEYOR_RIGHTMOVING_RIGHTEND, x, y);
        break;
      case 0x3006: /* grey box with boots inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_GREY_BOOTS, x, y);
        break;
      case 0x3007: /* rocket which gets started if shot
                    * and leaves a blue box with a balloon */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_ROCKET, x, y);
        break;
      case 0x3008: /* grey box with clamps inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_GREY_CLAMPS, x, y);
        break;
      case 0x3009: /* fire burning to the right */
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_FIRE_RIGHT, x, y);
        break;
      case 0x300A: /* fire burning to the left */
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_FIRE_LEFT, x, y);
        break;
      case 0x300b: /* flying techbot */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_FLYINGBOT, x, y);
        break;
      case 0x300c: /* footbot */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        lv->bots = fn_list_append(lv->bots, fn_bot_create(
              FN_BOT_TYPE_FOOTBOT, hero, env,
              x*2, y*2));
        break;
      case 0x300d: /* tankbot */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_TANKBOT, x, y);
        break;
      case 0x300e: /* fire wheel bot */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_FIREWHEELBOT, x, y);
        break;
      case 0x300F: /* grey box with gun inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_GREY_GUN, x, y);
        break;
      case 0x3010: /* robot */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_ROBOT, x, y);
        break;
      case 0x3011: /* exit door */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_EXITDOOR, x, y-1);
        break;
      case 0x3012: /* grey box with bomb inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_GREY_BOMB, x, y);
        break;
      case 0x3013: /* bot consisting of several white-blue balls */
        {
          /* the snake is a chain of ten balls trailing each
           * other along a shared path */
          int ball;
          for (ball = 0; ball < 10; ball++) {
            fn_level_add_initial_actor(lv,
                FN_ACTOR_SNAKEBOT, x, y);
          }
        }
        break;
      case 0x3014: /* water mirroring everything that is above */
        /* the mirror effect is not implemented (it never was),
         * but the surface must be solid to stand on */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        lv->solid[y][x] = 1;
        break;
      case 0x3015: /* red box with soda inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_RED_SODA, x, y);
        break;
      case 0x3016: /* crab bot crawling along wall left of him */
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_WALLCRAWLERBOT_LEFT, x, y);
        break;
      case 0x3017: /* crab bot crawling along wall right of him */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_WALLCRAWLERBOT_RIGHT, x, y);
        break;
      case 0x3018: /* red box with chicken inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_RED_CHICKEN, x, y);
        break;
      case 0x3019: /* floor that breaks on second jump onto it */
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_UNSTABLEFLOOR, x, y);
        break;
      case 0x301a: /* horizontal laser beam which gets deactivated when mill is shot */
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_LASERBEAM, x, y);
        break;
      case 0x301b: /* fan wheel mounted on right wall blowing to the left */
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_FAN_LEFT, x, y);
        break;
      case 0x301c: /* fan wheel mounted on left wall blowing to the right*/
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_FAN_RIGHT, x, y);
        break;
      case 0x301d: /* blue box with football insdie */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_BLUE_FOOTBALL, x, y);
        break;
      case 0x301e: /* blue box with joystick inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_BLUE_JOYSTICK, x, y);
        break;
      case 0x301f: /* blue box with disk inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_BLUE_DISK, x, y);
        break;
      case 0x3020: /* grey box with glove inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_GREY_GLOVE, x, y);
        break;
      case 0x3021: /* laser beam which is deactivated by access card */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        lv->solid[y][x] = 1;
        fn_level_add_initial_actor(lv,
            FN_ACTOR_ACCESS_CARD_DOOR, x, y);
        break;
      case 0x3022: /* helicopter */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_HELICOPTERBOT, x, y);
        break;
      case 0x3023: /* blue box with balloon inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_BLUE_BALLOON, x, y);
        break;
      case 0x3024: /* camera */
        /*
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_CAMERA, x, y);
        break;
      case 0x3025: /* broken wall background */
        /* take the part from one above */
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BROKENWALL_BACKGROUND, x, y);
        break;
      case 0x3026: /* left end of background stone wall */
        /* TODO */
        break;
      case 0x3027: /* right end of background stone wall */
        /* TODO */
        break;
      case 0x3028: /* window inside background stone wall */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_STONEWINDOW_BACKGROUND, x, y);
        break;
      case 0x3029: /* grey box with full life */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_GREY_FULL_LIFE, x, y);
        break;
      case 0x302a: /* "ACME" brick that comes falling down */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        lv->solid[y][x] = 1;
        fn_level_add_initial_actor(lv,
            FN_ACTOR_ACME, x, y);
        break;
      case 0x302b: /* rotating mill that can kill duke on touch */
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_MILL, x, y);
        break;
      case 0x302c: /* single spike standing out of the floor */
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_SPIKE, x, y);
        break;
      case 0x302d: /* blue box with flag inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_BLUE_FLAG, x, y);
        break;
      case 0x302e: /* blue box with radio inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_BLUE_RADIO, x, y);
        break;
      case 0x302f: /* teleporter station */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_TELEPORTER1, x, y);
        break;
      case 0x3030: /* teleporter station */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_TELEPORTER2, x, y);
        break;
      case 0x3031: /* jumping mines */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_REDBALL_JUMPING, x, y);
        break;
      case 0x3032: /* we found our hero! */
        fn_hero_enterlevel(hero,
            x * FN_TILE_WIDTH, (y - 1) * FN_TILE_HEIGHT);
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        break;
      case 0x3033: /* grey box with the access card inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_GREY_ACCESS_CARD, x, y);
        break;
      case 0x3034: /* slot for access card */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_ACCESS_CARD_SLOT, x, y);
        break;
      case 0x3035: /* slot for glove */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_GLOVE_SLOT, x, y);
        break;
      case 0x3036: /* floor which expands to right by access of glove slot */
        fn_level_set_solid(lv, x, y, 1);
        fn_level_add_initial_actor(lv,
            FN_ACTOR_EXPANDINGFLOOR, x, y);
        break;
      case 0x3037: /* grey box with a D inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_GREY_LETTER_D, x, y);
        break;
      case 0x3038: /* grey box with a U inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_GREY_LETTER_U, x, y);
        break;
      case 0x3039: /* grey box with a K inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
              FN_ACTOR_BOX_GREY_LETTER_K, x, y);
        break;
      case 0x303a: /* grey box with a E inside */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_BOX_GREY_LETTER_E, x, y);
        break;
      case 0x303b: /* bunny bot */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_RABBITOIDBOT, x, y);
        break;
      case 0x303c: /* fire gnome */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_FLAMEGNOMEBOT, x, y);
        break;
      case 0x303d: /* fence with backdrop 1 behind it */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_FENCE_BACKGROUND, x, y);
        break;
      case 0x303e: /* window - left part */
        lv->tiles[y][x] = 0;
        fn_level_add_initial_actor(lv,
            FN_ACTOR_WINDOWLEFT_BACKGROUND, x, y);
        break;
      case 0x303f: /* window - right part */
        lv->tiles[y][x] = 0;
        fn_level_add_initial_actor(lv,
            FN_ACTOR_WINDOWRIGHT_BACKGROUND, x, y);
        break;
      case 0x3040: /* the notebook */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_NOTEBOOK, x, y);
        break;
      case 0x3041: /* the surveillance screen */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_SURVEILLANCESCREEN, x, y);
        break;
      case 0x3043: /* dr proton -the final opponent */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_DRPROTON, x, y);
        break;
      case 0x3044: /* red key */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_KEY_RED, x, y);
        break;
      case 0x3045: /* green key */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_KEY_GREEN, x, y);
        break;
      case 0x3046: /* blue key */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_KEY_BLUE, x, y);
        break;
      case 0x3047: /* pink key */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_KEY_PINK, x, y);
        break;
      case 0x3048: /* red keyhole */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_KEYHOLE_RED, x, y);
        break;
      case 0x3049: /* green keyhole */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_KEYHOLE_GREEN, x, y);
        break;
      case 0x304a: /* blue keyhole */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_KEYHOLE_BLUE, x, y);
        break;
      case 0x304b: /* pink keyhole */
        fn_level_add_initial_actor(lv,
            FN_ACTOR_KEYHOLE_PINK, x, y);
        break;
      case 0x304c: /* red door */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        lv->solid[y][x] = 1;
        fn_level_add_initial_actor(lv,
            FN_ACTOR_DOOR_RED, x, y);
        break;
      case 0x304d: /* green door */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        lv->solid[y][x] = 1;
        fn_level_add_initial_actor(lv,
            FN_ACTOR_DOOR_GREEN, x, y);
        break;
      case 0x304e: /* blue door */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        lv->solid[y][x] = 1;
        fn_level_add_initial_actor(lv,
            FN_ACTOR_DOOR_BLUE, x, y);
        break;
      case 0x304f: /* pink door */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        lv->solid[y][x] = 1;
        fn_level_add_initial_actor(lv,
            FN_ACTOR_DOOR_PINK, x, y);
        break;
      case 0x3050: /* football on its own */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_FOOTBALL, x, y);
        break;
      case 0x3051: /* single chicken on its own */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_CHICKEN_SINGLE, x, y);
        break;
      case 0x3052: /* soda on its own */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_SODA, x, y);
        break;
      case 0x3053: /* a disk on its own */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_DISK, x, y);
        break;
      case 0x3054: /* a joystick on its own */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_JOYSTICK, x, y);
        break;
      case 0x3055: /* a flag on its own */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_FLAG, x, y);
        break;
      case 0x3056: /* a radio on its own */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_RADIO, x, y);
        break;
      case 0x3057: /* the red mine lying on the ground */
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_REDBALL_LYING, x, y);
        break;
      case 0x3058: /* spikes showing up */
        if (y > 0) {
          lv->tiles[y][x] = lv->tiles[y-1][x];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_SPIKES_UP, x, y);
        break;
      case 0x3059: /* spikes showing down */
        if (x > 0) {
          lv->tiles[y][x] = lv->tiles[y][x-1];
        }
        fn_level_add_initial_actor(lv,
            FN_ACTOR_SPIKES_DOWN, x, y);
        break;
      default:
        if (tilenr / 0x20 >= SOLID_END) {
          fprintf(stderr, "Unknown tile 0x%04x at x: %d, y: %d\n",
              tilenr, (int)x, (int)y);
          lv->tiles[y][x] = 2;
        }
        break;
    }

    i++;
  }

  /* Put the correct tile behind the cameras. */
  fn_list_t * cameras =
    fn_level_get_items_of_type(lv,
        FN_ACTOR_CAMERA);
  fn_list_t * iter = NULL;
  for (iter = fn_list_first(cameras);
      iter != fn_list_last(cameras);
      iter = fn_list_next(iter)) {
    fn_actor_t * camera = iter->data;
    Uint16 cameray = camera->position.y / FN_TILE_HEIGHT;
    Uint16 camerax = camera->position.x / FN_TILE_WIDTH;
    lv->tiles[cameray][camerax] =
      lv->tiles[cameray+1][camerax];
  }
  fn_list_free(cameras);

  return lv;
}

/* --------------------------------------------------------------- */

void fn_level_free(fn_level_t * lv)
{
  fn_list_t * iter = NULL;

  for (iter = fn_list_first(lv->bots);
      iter != fn_list_last(lv->bots);
      iter = fn_list_next(iter)) {
    fn_bot_free((fn_bot_t *)iter->data);
  }
  fn_list_free(lv->bots);

  for (iter = fn_list_first(lv->shots);
      iter != fn_list_last(lv->shots);
      iter = fn_list_next(iter)) {
    if (iter->data != NULL) {
      fn_shot_free((fn_shot_t *)iter->data);
    }
  }
  fn_list_free(lv->shots);

  for (iter = fn_list_first(lv->actors);
      iter != fn_list_last(lv->actors);
      iter = fn_list_next(iter)) {
    if (iter->data != NULL) {
      fn_actor_free((fn_actor_t *)iter->data);
      iter->data = NULL;
    }
  }
  fn_list_free(lv->actors);

  SDL_FreeSurface(lv->surface);
  SDL_FreeSurface(lv->surface_fixed);

  free(lv);
}

/* --------------------------------------------------------------- */

void fn_level_set_tile(
    fn_level_t * lv,
    size_t x,
    size_t y,
    Uint16 tile)
{
  if (x > FN_LEVEL_WIDTH || y > FN_LEVEL_HEIGHT) {
    return;
  }
  lv->tiles[y][x] = tile;
}

/* --------------------------------------------------------------- */

Uint16 fn_level_get_tile(fn_level_t * lv, size_t x, size_t y)
{
  if (x > FN_LEVEL_WIDTH || y > FN_LEVEL_HEIGHT) {
    return 0;
  }
  return lv->tiles[y][x];
}

/* --------------------------------------------------------------- */

Uint8 fn_level_is_solid(fn_level_t * lv, int x, int y)
{
  if (x < 0 || y < 0 || x > FN_LEVEL_WIDTH || y > FN_LEVEL_HEIGHT) {
    return 1;
  }
  return lv->solid[y][x];
}

/* --------------------------------------------------------------- */

void fn_level_set_solid(fn_level_t * lv, int x, int y, Uint8 solid)
{
  if (x < 0 || y < 0 || x > FN_LEVEL_WIDTH || y > FN_LEVEL_HEIGHT) {
    return;
  }
  lv->solid[y][x] = solid;
}

/* --------------------------------------------------------------- */

#ifdef FN_ATARI_PROFILE
extern volatile Uint32 fn_prof[32];
#ifdef FN_BLIT_STATS
extern unsigned long stdl_blit_calls, stdl_blit_shift, stdl_blit_merge,
  stdl_blit_inline, stdl_blit_memcpy, stdl_blit_rows, stdl_blit_blitter;
/* [20..25] the compose's blits, [26..31] the actors': calls, rows
 * shifted, rows merged (masked or edged), rows copied whole, rows on
 * the BLiTTER, all rows */
static void fn_level_stats(int base, const unsigned long * before)
{
  fn_prof[base + 0] += stdl_blit_calls - before[0];
  fn_prof[base + 1] += stdl_blit_shift - before[1];
  fn_prof[base + 2] += stdl_blit_merge - before[2];
  fn_prof[base + 3] += (stdl_blit_inline + stdl_blit_memcpy) - before[3];
  fn_prof[base + 4] += stdl_blit_blitter - before[4];
  fn_prof[base + 5] += stdl_blit_rows - before[5];
}
static void fn_level_stats_snap(unsigned long * s)
{
  s[0] = stdl_blit_calls;
  s[1] = stdl_blit_shift;
  s[2] = stdl_blit_merge;
  s[3] = stdl_blit_inline + stdl_blit_memcpy;
  s[4] = stdl_blit_blitter;
  s[5] = stdl_blit_rows;
}
#endif
#define FN_HZ200 (*(volatile Uint32 *)0x4baUL)
#endif

/* Tile arithmetic without a divide. A 32-bit divide is a library
 * call on the 68000 (__divsi3, __modsi3: several hundred cycles),
 * and aligning the dirty rects alone made six of them a rect, which
 * cost a plain ST milliseconds a frame. The tile is 16 pixels at a
 * pixel size of 1, the only one an ST's screen fits, so that case
 * shifts and masks; any other divides. The coordinates are never
 * negative. */
static __inline__ Sint32 fn_level_tile_of(Sint32 v, Uint16 tilesize)
{
  if (tilesize == 16) {
    return v >> 4;
  }
  return v / tilesize;
}

static __inline__ Sint32 fn_level_tile_floor(Sint32 v, Uint16 tilesize)
{
  if (tilesize == 16) {
    return v & ~(Sint32)15;
  }
  return v - v % tilesize;
}

#ifdef FN_RENDER_CHECK
/* The render check's reference compose (fn_level_check_base): the
 * renderer's own compose before the cell grid, kept as a second,
 * independent way to compose the window.
 *
 * Compose backdrop + static tiles for the cells under rect d.
 * Backdrop only gets painted where it can show through, and runs
 * of see-through cells are batched into one blit per row. With
 * skip_opaque set, cells whose tile is fully opaque are left
 * entirely untouched - used after horizontal scrolls, where those
 * cells are still valid in the level-anchored stripe and only
 * cells showing the window-anchored backdrop need repainting. */
static void fn_level_compose_cells(fn_level_t * lv,
    fn_environment_t * env,
    SDL_Surface * backdrop1,
    const SDL_Rect * sourcerect,
    Uint16 tilesize,
    SDL_Rect d,
    int skip_opaque)
{
  int tx, ty;
  int tx0, tx1, ty1;
  if (d.w == 0) {
    return;
  }
  tx0 = fn_level_tile_of(d.x, tilesize);
  tx1 = fn_level_tile_of(d.x + d.w - 1, tilesize);
  if (tx1 >= FN_LEVEL_WIDTH) {
    tx1 = FN_LEVEL_WIDTH - 1;
  }
  ty1 = fn_level_tile_of(d.y + d.h - 1, tilesize);
  if (ty1 >= FN_LEVEL_HEIGHT) {
    ty1 = FN_LEVEL_HEIGHT - 1;
  }
  for (ty = fn_level_tile_of(d.y, tilesize); ty <= ty1; ty++) {
    int run_start = -1;
    for (tx = tx0; tx <= tx1 + 1; tx++) {
      SDL_Surface * tile = NULL;
      int opaque = 0;
      if (tx <= tx1) {
        Uint16 tilenr = fn_level_get_tile(lv, tx, ty);
        if (tilenr > 1 && tilenr < (48 * 8)) {
          tile = fn_environment_get_tile(env, tilenr);
          opaque = STDL_SurfaceIsOpaque(tile);
        }
      }
      /* backdrop shows through where there is no tile or the
       * tile has transparent pixels */
      if (tx <= tx1 && !opaque && run_start < 0) {
        run_start = tx;
      }
      /* flush the pending backdrop run when the see-through
       * stretch ends, or up to and including this cell when a
       * transparent tile needs backdrop beneath it now */
      if (run_start >= 0 && (tx > tx1 || opaque || tile != NULL)) {
        int run_end = (tx > tx1 || opaque) ? tx - 1 : tx;
        SDL_Rect bdst;
        bdst.x = run_start * tilesize;
        bdst.y = ty * tilesize;
        bdst.w = (run_end + 1 - run_start) * tilesize;
        bdst.h = tilesize;
        if (backdrop1 != NULL) {
          SDL_Rect bsrc;
          bsrc.x = bdst.x - sourcerect->x;
          bsrc.y = bdst.y - sourcerect->y;
          bsrc.w = bdst.w;
          bsrc.h = bdst.h;
          SDL_BlitSurface(backdrop1, &bsrc, lv->surface, &bdst);
        } else {
          SDL_FillRect(lv->surface, &bdst, 0);
        }
        run_start = -1;
      }
      if (tile != NULL && !(skip_opaque && opaque)) {
        SDL_Rect tr;
        tr.x = tx * tilesize;
        tr.y = ty * tilesize;
        tr.w = tilesize;
        tr.h = tilesize;
        SDL_BlitSurface(tile, NULL, lv->surface, &tr);
      }
    }
  }
}

/* A diagnostic build (EXTRA_CFLAGS=-DFN_ATARI_PROFILE,-DFN_RENDER_CHECK
 * or the like) that holds the incremental compose to a full one: once
 * the base layer is composed, before any actor is drawn, the whole
 * window is composed again into a surface of its own and the two are
 * compared byte for byte over the window's pixels. In this build every
 * actor's area is recomposed, the never-changing ones too, so the
 * stripe holds nothing but the base layer at that point. Counts land
 * in fn_prof: [13] frames that differed, [14] bytes that differed,
 * [15] frames checked. */
static SDL_Surface * fn_level_check_ref;

static void fn_level_check_base(fn_level_t * lv,
    fn_environment_t * env, SDL_Surface * backdrop1,
    const SDL_Rect * win, Uint16 tilesize)
{
  SDL_Surface * stripe = lv->surface;
  SDL_Surface * ref = fn_level_check_ref;
  Sint32 phase = (win->x - lv->stripe_x) & 15;
  Sint32 org_x = win->x - phase;
  int groups = (int)((phase + win->w + 15) >> 4);
  Uint32 bad = 0;
  int y, i;

  if (ref == NULL) {
    ref = fn_environment_create_opaque_surface(env,
        win->w + 32, win->h);
    if (ref == NULL) {
      return;
    }
    fn_level_check_ref = ref;
  }
  STDL_SetSurfaceOrigin(ref, org_x, win->y);
  lv->surface = ref;
  fn_level_compose_cells(lv, env, backdrop1, win, tilesize, *win, 0);
  lv->surface = stripe;

  for (y = 0; y < win->h; y++) {
    const Uint8 * a = stripe->pixels
      + (Uint32)(Uint16)(win->y - lv->stripe_y + y) * stripe->pitch
      + (((win->x - lv->stripe_x) >> 4) << 3);
    const Uint8 * b = ref->pixels + (Uint32)(Uint16)y * ref->pitch;
    if (memcmp(a, b, (size_t)groups * 8) == 0) {
      continue;
    }
    for (i = 0; i < groups * 8; i++) {
      /* each plane word's high byte is its left 8 pixels: off a
       * group at either end, only the window's half counts */
      int lo = i & 1;
      if (i < 8 && phase == 8 && !lo) {
        continue;
      }
      if (i >= (groups - 1) * 8
          && ((phase + win->w) & 15) == 8 && lo) {
        continue;
      }
      if (a[i] != b[i]) {
        bad++;
      }
    }
  }
  fn_prof[15]++;
  if (bad != 0) {
    fn_prof[13]++;
    fn_prof[14] += bad;
  }
}
#endif

#ifdef FN_RENDER_CHECK
/* The second half of the render check: once the frame is on the
 * screen, the window there must be the stripe's window byte for byte,
 * sprites and all, or a changed cell was not copied. [16] frames that
 * differed, [17] bytes. */
static void fn_level_check_screen(fn_level_t * lv,
    SDL_Surface * target, const SDL_Rect * targetrect,
    const SDL_Rect * win)
{
  SDL_Surface * stripe = lv->surface;
  int groups = (int)((win->w + 15) >> 4);
  Sint32 sph = (win->x - lv->stripe_x) & 15;
  Uint32 bad = 0;
  int y, i;

  /* the screen's window is on its groups; the stripe's is on them or
   * 8 pixels in, when each screen byte is the next stripe byte of its
   * plane: a group's left 8 pixels the stripe group's right 8, its
   * right 8 the next stripe group's left */
  if ((targetrect->x & 15) != 0 || (sph != 0 && sph != 8)) {
    return;
  }
  for (y = 0; y < win->h; y++) {
    const Uint8 * a = stripe->pixels
      + (Uint32)(Uint16)(win->y - lv->stripe_y + y) * stripe->pitch
      + (((win->x - lv->stripe_x) >> 4) << 3);
    const Uint8 * b = target->pixels
      + (Uint32)(Uint16)(targetrect->y + y) * target->pitch
      + ((targetrect->x >> 4) << 3);
    if (sph == 0) {
      if (memcmp(a, b, (size_t)groups * 8) == 0) {
        continue;
      }
      for (i = 0; i < groups * 8; i++) {
        if (a[i] != b[i]) {
          bad++;
        }
      }
    } else {
      for (i = 0; i < groups * 8; i++) {
        /* byte i: group i >> 3, plane (i & 7) >> 1, half i & 1 */
        int g = i >> 3, pl = (i & 7) & ~1;
        Uint8 want = (i & 1)
          ? a[(g + 1) * 8 + pl]           /* right half: next's left */
          : a[g * 8 + pl + 1];            /* left half: this right */
        if (b[i] != want) {
          bad++;
        }
      }
    }
  }
  if (sph == 8) {
    fn_prof[18]++;              /* frames checked off the tile grid */
  }
  if (bad != 0) {
    fn_prof[16]++;
    fn_prof[17] += bad;
  }
}
#endif

/* Whether the camera moved little enough since the last frame for
 * the scroll path: what the stripe holds for the part of the window
 * still in view is reused, which beyond two tiles a step is not
 * worth the bookkeeping. */
static int fn_level_scroll_fits(const fn_level_t * lv,
    const SDL_Rect * win, Uint16 tilesize)
{
  Sint32 dx = win->x - lv->prev_sourcerect.x;
  Sint32 dy = win->y - lv->prev_sourcerect.y;
  Sint32 far = 2 * (Sint32)tilesize;
  return dx >= -far && dx <= far && dy >= -far && dy <= far;
}

/* The stripe is about to be re-anchored with its top left corner at
 * (nx, ny) in the level: move what the last frame composed for the
 * part of the window that stays in view to where the new anchor
 * puts it. That part lies inside the stripe under both anchors, and
 * the two places are in one 16-pixel phase (both anchors are on the
 * tile grid sideways), so it is a plain copy within one surface,
 * made in whichever order the overlap needs. A step too far for the
 * scroll path composes everything afresh instead. */
static void fn_level_carry(fn_level_t * lv, const SDL_Rect * win,
    Sint32 nx, Sint32 ny, Uint16 tilesize)
{
  const SDL_Rect * prev = &lv->prev_sourcerect;
  Sint32 x0 = prev->x > win->x ? prev->x : win->x;
  Sint32 y0 = prev->y > win->y ? prev->y : win->y;
  Sint32 x1 = prev->x + prev->w;
  Sint32 y1 = prev->y + prev->h;
  SDL_Rect src, dst;

  if (x1 > win->x + win->w) {
    x1 = win->x + win->w;
  }
  if (y1 > win->y + win->h) {
    y1 = win->y + win->h;
  }
  if (x1 <= x0 || y1 <= y0 || !fn_level_scroll_fits(lv, win, tilesize)) {
    lv->prev_valid = 0;
    return;
  }
  src.x = x0 - lv->stripe_x;
  src.y = y0 - lv->stripe_y;
  src.w = x1 - x0;
  src.h = y1 - y0;
  dst.x = x0 - nx;
  dst.y = y0 - ny;
  dst.w = src.w;
  dst.h = src.h;
#if defined(FN_ATARI_PROFILE) && !defined(FN_RENDER_CHECK)
  Uint32 prof_c0 = FN_HZ200;
#endif
  STDL_SetSurfaceOrigin(lv->surface, 0, 0);
  SDL_BlitSurface(lv->surface, &src, lv->surface, &dst);
#ifdef FN_ATARI_PROFILE
  fn_prof[12]++;
#ifndef FN_RENDER_CHECK
  fn_prof[13] += FN_HZ200 - prof_c0;
  fn_prof[14] += (Uint32)src.h;
#endif
#endif
}

/* Which of the window's cells need composing this frame, and copying
 * to the screen unless the whole window goes: a bit a column in a word
 * a row. The window is FN_LEVELWINDOW_WIDTH tiles wide and
 * FN_LEVELWINDOW_HEIGHT high, one more each way when the camera is off
 * the tile grid. Rects marked into it are clipped to the window and
 * rounded out to whole cells, so a cell is composed and copied once
 * however many rects cover it, and none outside the window counts. */
#define FN_LEVEL_GRID_COLS (FN_LEVELWINDOW_WIDTH + 1)
#define FN_LEVEL_GRID_ROWS (FN_LEVELWINDOW_HEIGHT + 1)

typedef struct fn_level_grid_t {
  Sint32 tx0, ty0;                   /* tile of cell (0, 0) */
  int cols, rows;
  Uint16 row[FN_LEVEL_GRID_ROWS];
} fn_level_grid_t;

static void fn_level_grid_init(fn_level_grid_t * g,
    const SDL_Rect * win, Uint16 tilesize, int all)
{
  int r;
  g->tx0 = fn_level_tile_of(win->x, tilesize);
  g->ty0 = fn_level_tile_of(win->y, tilesize);
  g->cols = (int)(fn_level_tile_of(win->x + win->w - 1, tilesize)
      - g->tx0 + 1);
  g->rows = (int)(fn_level_tile_of(win->y + win->h - 1, tilesize)
      - g->ty0 + 1);
  for (r = 0; r < FN_LEVEL_GRID_ROWS; r++) {
    g->row[r] = all && r < g->rows
      ? (Uint16)((1UL << g->cols) - 1) : 0;
  }
}

/* The cells under r inside the window, as a column mask and a row
 * range; 0 when r misses the window */
static Uint16 fn_level_grid_span(const fn_level_grid_t * g,
    const SDL_Rect * r, const SDL_Rect * win, Uint16 tilesize,
    int * r0, int * r1)
{
  Sint32 x0 = r->x, y0 = r->y;
  Sint32 x1 = x0 + r->w, y1 = y0 + r->h;
  int c0, c1;
  if (x0 < win->x) x0 = win->x;
  if (y0 < win->y) y0 = win->y;
  if (x1 > win->x + win->w) x1 = win->x + win->w;
  if (y1 > win->y + win->h) y1 = win->y + win->h;
  if (x1 <= x0 || y1 <= y0) {
    return 0;
  }
  c0 = (int)(fn_level_tile_of(x0, tilesize) - g->tx0);
  c1 = (int)(fn_level_tile_of(x1 - 1, tilesize) - g->tx0);
  *r0 = (int)(fn_level_tile_of(y0, tilesize) - g->ty0);
  *r1 = (int)(fn_level_tile_of(y1 - 1, tilesize) - g->ty0);
  return (Uint16)(((1UL << (c1 + 1)) - 1) & ~((1UL << c0) - 1));
}

static void fn_level_grid_mark(fn_level_grid_t * g, const SDL_Rect * r,
    const SDL_Rect * win, Uint16 tilesize)
{
  int r0, r1;
  Uint16 bits = fn_level_grid_span(g, r, win, tilesize, &r0, &r1);
  if (bits != 0) {
    for (; r0 <= r1; r0++) {
      g->row[r0] |= bits;
    }
  }
}

/* r padded by a tile right and down: blits anchored at their top
 * left can paint up to a tile beyond their position rect */
static void fn_level_grid_mark_padded(fn_level_grid_t * g,
    const SDL_Rect * r, const SDL_Rect * win, Uint16 tilesize)
{
  SDL_Rect pad = *r;
  pad.w += tilesize;
  pad.h += tilesize;
  fn_level_grid_mark(g, &pad, win, tilesize);
}

/* Does r touch a marked cell? Decides whether a never-changing
 * decoration actor must be redrawn. */
static int fn_level_grid_touched(const fn_level_grid_t * g,
    const SDL_Rect * r, const SDL_Rect * win, Uint16 tilesize)
{
  int r0, r1;
  Uint16 bits = fn_level_grid_span(g, r, win, tilesize, &r0, &r1);
  if (bits != 0) {
    for (; r0 <= r1; r0++) {
      if (g->row[r0] & bits) {
        return 1;
      }
    }
  }
  return 0;
}

/* Compose backdrop and static tiles for the marked cells, and after a
 * scroll for every cell the backdrop shows through as well: the
 * stripe is anchored to the level and the backdrop to the window, so
 * a camera move leaves fully opaque cells valid and no other.
 * Backdrop is painted only where it can show through, and runs of
 * see-through cells in a row are batched into one blit. */
static void fn_level_grid_compose(fn_level_t * lv,
    fn_environment_t * env, SDL_Surface * backdrop1,
    const SDL_Rect * win, Uint16 tilesize,
    const fn_level_grid_t * g, int scroll)
{
  int r, c;
  for (r = 0; r < g->rows; r++) {
    Uint16 need = g->row[r];
    Sint32 ty = g->ty0 + r;
    int run_start = -1;
    if (need == 0 && !scroll) {
      continue;
    }
    for (c = 0; c <= g->cols; c++) {
      SDL_Surface * tile = NULL;
      int opaque = 0;
      int want = 0;
      if (c < g->cols) {
        Uint16 tilenr = fn_level_get_tile(lv, (int)(g->tx0 + c), (int)ty);
        if (tilenr > 1 && tilenr < (48 * 8)) {
          tile = fn_environment_get_tile(env, tilenr);
          opaque = STDL_SurfaceIsOpaque(tile);
        }
        want = ((need >> c) & 1) || (scroll && !opaque);
      }
      /* backdrop shows through where there is no tile or the tile
       * has transparent pixels */
      if (want && !opaque && run_start < 0) {
        run_start = c;
      }
      /* flush the pending backdrop run when the see-through stretch
       * ends, or up to and including this cell when a transparent
       * tile needs backdrop beneath it now */
      if (run_start >= 0 && (!want || opaque || tile != NULL)) {
        int run_end = (!want || opaque) ? c - 1 : c;
        SDL_Rect bdst;
        bdst.x = (Sint16)((g->tx0 + run_start) * tilesize);
        bdst.y = (Sint16)(ty * tilesize);
        bdst.w = (Uint16)((run_end + 1 - run_start) * tilesize);
        bdst.h = tilesize;
        if (backdrop1 != NULL) {
          SDL_Rect bsrc;
          bsrc.x = bdst.x - win->x;
          bsrc.y = bdst.y - win->y;
          bsrc.w = bdst.w;
          bsrc.h = bdst.h;
          SDL_BlitSurface(backdrop1, &bsrc, lv->surface, &bdst);
        } else {
          SDL_FillRect(lv->surface, &bdst, 0);
        }
        run_start = -1;
      }
      if (want && tile != NULL) {
        SDL_Rect tr;
        tr.x = (Sint16)((g->tx0 + c) * tilesize);
        tr.y = (Sint16)(ty * tilesize);
        tr.w = tilesize;
        tr.h = tilesize;
        SDL_BlitSurface(tile, NULL, lv->surface, &tr);
      }
    }
  }
}

/* Copy the marked cells from the stripe to the screen, as few
 * rectangles as a greedy merge finds: a run of cells in a row, grown
 * down while the rows below have the same run marked. Each is rounded
 * out to whole 16-pixel groups of the screen, which the window's own
 * edges are on: with the camera half a tile off the tile grid the
 * cells fall 8 pixels off the screen's groups, and a copy onto whole
 * groups is one STDL can make in a single BLiTTER pass (shifted
 * through its bounce buffer) rather than a plane at a time with the
 * beam watching. Clamped to the window, so nothing touches the HUD. */
static void fn_level_grid_present(fn_level_t * lv,
    const fn_level_grid_t * g, const SDL_Rect * win,
    SDL_Surface * target, const SDL_Rect * targetrect, Uint16 tilesize)
{
  Uint16 left[FN_LEVEL_GRID_ROWS];
  int r, r1, c0, c1;
  for (r = 0; r < g->rows; r++) {
    left[r] = g->row[r];
  }
  for (r = 0; r < g->rows; r++) {
    while (left[r] != 0) {
      Uint16 bits;
      SDL_Rect src, dst;
      Sint32 x0, y0, x1, y1;
      for (c0 = 0; !((left[r] >> c0) & 1); c0++) {
      }
      for (c1 = c0; c1 + 1 < g->cols && ((left[r] >> (c1 + 1)) & 1);
          c1++) {
      }
      bits = (Uint16)(((1UL << (c1 + 1)) - 1) & ~((1UL << c0) - 1));
      for (r1 = r; r1 + 1 < g->rows && (left[r1 + 1] & bits) == bits;
          r1++) {
      }
      {
        int k;
        for (k = r; k <= r1; k++) {
          left[k] &= (Uint16)~bits;
        }
      }
      /* in screen pixels from the window's left edge, rounded out to
       * the screen's groups */
      x0 = (g->tx0 + c0) * tilesize - win->x + (targetrect->x & 15);
      x1 = (g->tx0 + c1 + 1) * tilesize - win->x + (targetrect->x & 15);
      x0 = (x0 & ~(Sint32)15) - (targetrect->x & 15) + win->x;
      x1 = ((x1 + 15) & ~(Sint32)15) - (targetrect->x & 15) + win->x;
      y0 = (g->ty0 + r) * tilesize;
      y1 = (g->ty0 + r1 + 1) * tilesize;
      if (x0 < win->x) x0 = win->x;
      if (y0 < win->y) y0 = win->y;
      if (x1 > win->x + win->w) x1 = win->x + win->w;
      if (y1 > win->y + win->h) y1 = win->y + win->h;
      src.x = (Sint16)x0;
      src.y = (Sint16)y0;
      src.w = (Uint16)(x1 - x0);
      src.h = (Uint16)(y1 - y0);
      dst.x = (Sint16)(targetrect->x + (x0 - win->x));
      dst.y = (Sint16)(targetrect->y + (y0 - win->y));
      dst.w = src.w;
      dst.h = src.h;
      SDL_BlitSurface(lv->surface, &src, target, &dst);
    }
  }
}

void fn_level_blit_to_surface(fn_level_t * lv,
    SDL_Surface * target,
    SDL_Rect * targetrect,
    SDL_Rect * sourcerect,
    SDL_Surface * backdrop1,
    SDL_Surface * backdrop2)
{
  int x_start = 0;
  int x_end = FN_LEVEL_WIDTH;
  int y_start = 0;
  int y_end = FN_LEVEL_HEIGHT;
  fn_list_t * iter = NULL;

  /* only the cells of the window that changed get recomposed and
   * copied to the screen (fn_level_grid_t) */
  fn_level_grid_t grid;
  /* the actors near enough to draw this frame, in level order */
#define FN_LEVEL_MAXDRAW 64
  fn_actor_t * drawlist[FN_LEVEL_MAXDRAW];
  int ndraw = 0;
  int draw_walk = 0;          /* more than that: walk the list */
  int full_compose;
  int full_blit;
  int scroll = 0;
  int i;

  fn_environment_t * env = fn_level_get_environment(lv);
  Uint8 pixelsize = fn_environment_get_pixelsize(env);
  Uint16 tilesize = FN_TILE_WIDTH * pixelsize;
  fn_hero_t * hero = fn_environment_get_hero(env);
  SDL_Rect herorect;

  if (sourcerect == NULL) {
    return;
  }
#if defined(FN_ATARI_PROFILE) && !defined(FN_RENDER_CHECK)
  Uint32 prof_e0 = FN_HZ200;
#endif

  /* Keep the stripe covering the camera window. It is anchored to
   * the level, not to the window, so what is composed in it stays
   * valid while the camera moves, and it is re-anchored only when
   * the window reaches one of its edges.
   *
   * Sideways, a stripe as wide as the level has nowhere to move to;
   * a narrow one re-centres on the tile grid. Vertically it has
   * (FN_LEVELWINDOW_HEIGHT + 4) tiles for the window's 10, and is
   * placed with three quarters of the spare rows on the side the
   * camera is moving towards, so a long fall or climb re-anchors
   * every 48 pixels.
   *
   * A re-anchor carries what the last frame composed for the part
   * of the window still in view to its new place in the stripe
   * (fn_level_carry), so only what the scroll uncovers is composed
   * again, as when the stripe stays put. */
  {
    Sint32 stripe_w = (Sint32)lv->stripe_tiles * tilesize;
    Sint32 stripe_h = lv->surface->h;
    Sint32 max_x = (Sint32)FN_LEVEL_WIDTH * tilesize - stripe_w;
    Sint32 want_x = lv->stripe_x;
    Sint32 want_y = lv->stripe_y;

    if (sourcerect->x < lv->stripe_x
        || sourcerect->x + sourcerect->w > lv->stripe_x + stripe_w) {
      want_x = sourcerect->x + sourcerect->w / 2 - stripe_w / 2;
      if (want_x > max_x) {
        want_x = max_x;
      }
      if (want_x < 0) {
        want_x = 0;
      }
      /* stay on the tile grid, so cells composed in the stripe stay
       * in one 16-pixel phase whatever the anchor */
      want_x &= ~((Sint32)tilesize - 1);
    }
    if (sourcerect->y < lv->stripe_y
        || sourcerect->y + sourcerect->h > lv->stripe_y + stripe_h) {
      Sint32 spare = stripe_h - sourcerect->h;
      Sint32 behind = spare / 2;
      if (lv->prev_valid && sourcerect->y > lv->prev_sourcerect.y) {
        behind = spare / 4;                     /* going down */
      } else if (lv->prev_valid
          && sourcerect->y < lv->prev_sourcerect.y) {
        behind = spare - spare / 4;             /* going up */
      }
      want_y = sourcerect->y - behind;
    }
    if (want_x != lv->stripe_x || want_y != lv->stripe_y) {
      if (lv->prev_valid) {
        fn_level_carry(lv, sourcerect, want_x, want_y, tilesize);
      }
      lv->stripe_x = (Sint16)want_x;
      lv->stripe_y = (Sint16)want_y;
    }
  }

  STDL_SetSurfaceOrigin(lv->surface, lv->stripe_x, lv->stripe_y);

  /* a camera step of up to two tiles either way takes the scroll
   * path: the cells already composed in the stripe stay valid, and
   * only what scrolled into view and the cells the window-anchored
   * backdrop shows through need composing */
  full_compose = !lv->prev_valid;
#ifdef FN_ATARI_PROFILE
  if (!lv->prev_valid) fn_prof[10]++;
  else if (sourcerect->y != lv->prev_sourcerect.y) fn_prof[11]++;
#endif
  if (!full_compose && (sourcerect->x != lv->prev_sourcerect.x
        || sourcerect->y != lv->prev_sourcerect.y)) {
    if (fn_level_scroll_fits(lv, sourcerect, tilesize)) {
      scroll = 1;
    } else {
      full_compose = 1;
    }
  }
  full_blit = full_compose || scroll || lv->screen_refresh;

  /* fn_hero_blit paints a 2x2 tile grid stepped by w and h, so
   * the drawn area is twice the position size in each direction */
  herorect.x = pixelsize *
    (fn_hero_get_x(hero) - FN_HALFTILE_WIDTH);
  herorect.y = pixelsize * fn_hero_get_y(hero);
  herorect.w = pixelsize * fn_hero_get_w(hero) * 2;
  herorect.h = pixelsize * fn_hero_get_h(hero) * 2;

  /* visibility bounds in tiles (with margin) for the actor loops */
  x_start = fn_level_tile_of(sourcerect->x, tilesize) - 2;
  if (x_start < 0) {
    x_start = 0;
  }
  x_end = fn_level_tile_of(sourcerect->x + sourcerect->w, tilesize) + 3;
  if (x_end > FN_LEVEL_WIDTH) {
    x_end = FN_LEVEL_WIDTH;
  }
  y_start = fn_level_tile_of(sourcerect->y, tilesize) - 2;
  if (y_start < 0) {
    y_start = 0;
  }
  y_end = fn_level_tile_of(sourcerect->y + sourcerect->h, tilesize) + 3;
  if (y_end > FN_LEVEL_HEIGHT) {
    y_end = FN_LEVEL_HEIGHT;
  }

  fn_level_grid_init(&grid, sourcerect, tilesize, full_compose);
  if (!full_compose) {
    /* mark everything that may have changed */
    if (scroll) {
      /* the column and the row of cells that just scrolled into
       * the window */
      SDL_Rect strip;
      Sint32 dx = sourcerect->x - lv->prev_sourcerect.x;
      Sint32 dy = sourcerect->y - lv->prev_sourcerect.y;
      if (dx != 0) {
        strip.y = sourcerect->y;
        strip.h = sourcerect->h;
        if (dx > 0) {
          strip.x = sourcerect->x + sourcerect->w - dx;
          strip.w = dx;
        } else {
          strip.x = sourcerect->x;
          strip.w = -dx;
        }
        fn_level_grid_mark(&grid, &strip, sourcerect, tilesize);
      }
      if (dy != 0) {
        strip.x = sourcerect->x;
        strip.w = sourcerect->w;
        if (dy > 0) {
          strip.y = sourcerect->y + sourcerect->h - dy;
          strip.h = dy;
        } else {
          strip.y = sourcerect->y;
          strip.h = -dy;
        }
        fn_level_grid_mark(&grid, &strip, sourcerect, tilesize);
      }
    }

    /* carried rects are lastdrawn rects of removed actors and shots;
     * pad them like the live ones */
    for (i = 0; i < lv->num_carry_dirty; i++) {
      fn_level_grid_mark_padded(&grid, &lv->carry_dirty[i],
          sourcerect, tilesize);
    }

    fn_level_grid_mark(&grid, &lv->prev_herorect, sourcerect, tilesize);
    fn_level_grid_mark(&grid, &herorect, sourcerect, tilesize);

    for (iter = fn_list_first(lv->shots);
        iter != NULL;
        iter = fn_list_next(iter)) {
      fn_shot_t * shot = (fn_shot_t *)iter->data;
      if (shot != NULL) {
        fn_level_grid_mark_padded(&grid, &shot->lastdrawn,
            sourcerect, tilesize);
        fn_level_grid_mark_padded(&grid, &shot->position,
            sourcerect, tilesize);
      }
    }

    for (iter = fn_list_first(lv->bots);
        iter != NULL;
        iter = fn_list_next(iter)) {
      fn_bot_t * bot = (fn_bot_t *)iter->data;
      if (bot != NULL) {
        /* bots draw up to 2x2 tiles, one tile above their anchor
         * (footbot), so cover that whole area */
        SDL_Rect botrect;
        botrect.x = fn_bot_get_x(bot) * pixelsize
          * FN_HALFTILE_WIDTH;
        botrect.y = (fn_bot_get_y(bot) - 2) * pixelsize
          * FN_HALFTILE_HEIGHT;
        botrect.w = 2 * FN_TILE_WIDTH * pixelsize;
        botrect.h = 2 * FN_TILE_HEIGHT * pixelsize;
        fn_level_grid_mark(&grid, &bot->lastdrawn, sourcerect, tilesize);
        fn_level_grid_mark(&grid, &botrect, sourcerect, tilesize);
      }
    }
  }
  lv->num_carry_dirty = 0;

  /* One walk over every actor in the level, which on a 68000 costs
   * milliseconds a frame however little each step does (a plain ST
   * walked the 260 of level 1 twice a frame, about 8ms each): which
   * are near enough to draw - the window and two tiles round it -
   * listed in level order for the draw below; and unless the whole
   * window is being composed, the cells of what was drawn last frame
   * and of what is about to be. The cheapest test comes first, as most
   * of the level is off to one side. */
  for (iter = fn_list_first(lv->actors);
      iter != NULL;
      iter = fn_list_next(iter)) {
    fn_actor_t * actor = (fn_actor_t *)iter->data;
    Uint16 xl, xr, yt, yb;
    int vis = 0;

    if (actor == NULL) {
      continue;
    }
    xl = (Uint16)actor->position.x / FN_TILE_WIDTH;
    if (xl < x_end) {
      xr = xl + actor->position.w / FN_TILE_WIDTH;
      if (xr > x_start) {
        yt = (Uint16)actor->position.y / FN_TILE_HEIGHT;
        yb = yt + actor->position.h / FN_TILE_HEIGHT;
        vis = yb > y_start && yt < y_end;
      }
    }
    if (!full_compose && (vis || actor->is_visible)) {
      /* most actors just animate in place, so one rect covers both
       * the erase and the redraw */
      int moved = actor->lastdrawn.x != actor->position.x
        || actor->lastdrawn.y != actor->position.y
        || actor->lastdrawn.w != actor->position.w
        || actor->lastdrawn.h != actor->position.h;
#ifndef FN_RENDER_CHECK
      if (!(actor->appearance_static && !moved && actor->is_visible))
#endif
      {
        /* some blit functions paint up to a tile beyond their
         * position rect (multi-tile sprites anchored at the top
         * left), so cover that too; one coming into range is drawn
         * where it is */
        if (actor->is_visible) {
          fn_level_grid_mark_padded(&grid, &actor->lastdrawn,
              sourcerect, tilesize);
        }
        if (moved || !actor->is_visible) {
          fn_level_grid_mark_padded(&grid, &actor->position,
              sourcerect, tilesize);
        }
      }
    }
    actor->is_visible = (Uint8)vis;
    if (vis) {
      if (ndraw < FN_LEVEL_MAXDRAW) {
        drawlist[ndraw++] = actor;
      } else {
        draw_walk = 1;
      }
    }
  }

#ifdef FN_ATARI_PROFILE
  Uint32 prof_t0 = FN_HZ200;
#ifndef FN_RENDER_CHECK
  fn_prof[15] += prof_t0 - prof_e0;
#endif
  Uint32 prof_t1, prof_t2;
  if (full_compose) fn_prof[8]++;
  if (scroll) fn_prof[9]++;
#endif
#ifdef FN_BLIT_STATS
  unsigned long stats0[6];
  fn_level_stats_snap(stats0);
#endif

  /* recompose the base (backdrop + static tiles) under the marked
   * cells, and after a scroll every cell the backdrop shows through */
  fn_level_grid_compose(lv, env, backdrop1, sourcerect, tilesize,
      &grid, scroll && !full_compose);

#ifdef FN_RENDER_CHECK
  fn_level_check_base(lv, env, backdrop1, sourcerect, tilesize);
#endif

#ifdef FN_ATARI_PROFILE
  prof_t1 = FN_HZ200;
  fn_prof[5] += prof_t1 - prof_t0;
#endif
#ifdef FN_BLIT_STATS
  fn_level_stats(20, stats0);
  fn_level_stats_snap(stats0);
#endif

  /* blit the actors near enough to show, in level order. The (rare)
   * foreground actors are stashed and drawn after the hero to keep the
   * original layering. */
  {
    fn_actor_t * foreground[24];
    int num_foreground = 0;
    int k;

    iter = draw_walk ? fn_list_first(lv->actors) : NULL;
    for (k = 0; draw_walk ? iter != NULL : k < ndraw; k++) {
      fn_actor_t * actor;

      if (draw_walk) {
        /* more of them than the list holds */
        actor = (fn_actor_t *)iter->data;
        iter = fn_list_next(iter);
        if (actor == NULL || !actor->is_visible) {
          continue;
        }
      } else {
        actor = drawlist[k];
      }
      /* a never-changing decoration only needs redrawing when
       * something repainted the area underneath */
      if (actor->appearance_static
          && !full_compose && !scroll
          && actor->lastdrawn.x == actor->position.x
          && actor->lastdrawn.y == actor->position.y
          && actor->lastdrawn.w == actor->position.w
          && actor->lastdrawn.h == actor->position.h
          && !fn_level_grid_touched(&grid, &actor->position,
              sourcerect, tilesize)) {
        /* untouched since last frame */
      } else if (actor->is_in_foreground
          && num_foreground < 24) {
        foreground[num_foreground++] = actor;
        actor->lastdrawn = actor->position;
      } else {
        fn_actor_blit(actor);
        actor->lastdrawn = actor->position;
      }
    }

    /* blit the hero */
    fn_hero_blit(hero,
        lv->surface,
        lv);
    lv->prev_herorect = herorect;

    /* the foreground actors go over the hero */
    for (i = 0; i < num_foreground; i++) {
      fn_actor_blit(foreground[i]);
    }
  }

  /* blit the bots */
  for (iter = fn_list_first(lv->bots);
      iter != NULL;
      iter = fn_list_next(iter)) {
    fn_bot_t * bot = (fn_bot_t *)iter->data;
    int x = fn_bot_get_x(bot) / 2;
    int y = fn_bot_get_y(bot) / 2;
    if (x > x_start && y > y_start && x < x_end && y < y_end) {
      fn_bot_blit(bot, lv->surface);
    }
    bot->lastdrawn.x = fn_bot_get_x(bot) * pixelsize
      * FN_HALFTILE_WIDTH;
    bot->lastdrawn.y = (fn_bot_get_y(bot) - 2) * pixelsize
      * FN_HALFTILE_HEIGHT;
    bot->lastdrawn.w = 2 * FN_TILE_WIDTH * pixelsize;
    bot->lastdrawn.h = 2 * FN_TILE_HEIGHT * pixelsize;
  }

  /* blit the shots */
  for (iter = fn_list_first(lv->shots);
      iter != NULL;
      iter = fn_list_next(iter)) {
    fn_shot_t * shot = (fn_shot_t *)iter->data;

    if (shot != NULL) {
      Uint16 x = fn_shot_get_x(shot) / FN_TILE_WIDTH;
      Uint16 y = fn_shot_get_y(shot) / FN_TILE_HEIGHT;
      if (x > x_start && y > y_start && x < x_end && y < y_end) {
        fn_shot_blit(shot);
      } else {
        fn_shot_gets_out_of_sight(shot);
      }
      shot->lastdrawn = shot->position;
    }
  }

#ifdef FN_ATARI_PROFILE
  prof_t2 = FN_HZ200;
  fn_prof[6] += prof_t2 - prof_t1;
#endif
#ifdef FN_BLIT_STATS
  fn_level_stats(26, stats0);
#endif

  /* bring the composed image to the screen; the stripe is created
   * without a colour key, so this is the fast opaque blit */
  if (full_blit) {
    SDL_Rect src = *sourcerect;
    SDL_Rect dst = *targetrect;
    SDL_BlitSurface(lv->surface, &src, target, &dst);
  } else {
    fn_level_grid_present(lv, &grid, sourcerect, target, targetrect,
        tilesize);
  }

#ifdef FN_RENDER_CHECK
  fn_level_check_screen(lv, target, targetrect, sourcerect);
#endif

  lv->surface->flags |= SDL_SRCCOLORKEY;

#ifdef FN_ATARI_PROFILE
  fn_prof[7] += FN_HZ200 - prof_t2;
#endif

  lv->prev_sourcerect = *sourcerect;
  lv->prev_valid = 1;
  lv->screen_refresh = 0;
}

/* --------------------------------------------------------------- */

SDL_Surface * fn_level_get_surface(fn_level_t * lv)
{
  return lv->surface;
}

/* --------------------------------------------------------------- */

/* TODO this is deprecated! remove it. */
fn_tilecache_t * fn_level_get_tilecache(fn_level_t * lv)
{
  return fn_environment_get_tilecache(lv->environment);
}

/* --------------------------------------------------------------- */

/* TODO this is deprecated! remove it. */
Uint8 fn_level_get_pixelsize(fn_level_t * lv)
{
  return fn_environment_get_pixelsize(lv->environment);
}

/* --------------------------------------------------------------- */

void fn_level_request_refresh(fn_level_t * lv)
{
  lv->screen_refresh = 1;
}

/* --------------------------------------------------------------- */

int fn_level_keep_on_playing(fn_level_t * lv) {
  return lv->do_play;
}

/* --------------------------------------------------------------- */

fn_hero_t * fn_level_get_hero(fn_level_t * lv) {
  return fn_environment_get_hero(lv->environment);
}

/* --------------------------------------------------------------- */

int fn_level_act(fn_level_t * lv) {
  fn_list_t * iter = NULL;
  int res = 0;
  int cleanup = 0;

  fn_hero_t * hero = fn_environment_get_hero(lv->environment);

  lv->animated_frames ++;
  lv->animated_frames %= 1;
  if (lv->animated_frames == 0) {
    /* do some action, not just animation */
    fn_hero_act(hero, lv);
  }

  for (iter = fn_list_first(lv->shots);
      iter != NULL;
      iter = fn_list_next(iter)) {
    fn_shot_t * shot = (fn_shot_t *)iter->data;

    if (shot != NULL) {
      res = fn_shot_act(shot);
      if (res == 0) {
        /* set the cleanup flag and free the memory */
        cleanup = 1;
        iter->data = 0;
        if (lv->num_carry_dirty < FN_LEVEL_MAXCARRY) {
          lv->carry_dirty[lv->num_carry_dirty++] = shot->lastdrawn;
        } else {
          lv->prev_valid = 0;
        }
        fn_shot_free(shot); shot = NULL;
        lv->num_shots--;
      }
    }
  }

  if (cleanup) {
    /* clean up the shots that are finished */
    cleanup = 0;
    lv->shots = fn_list_remove_all(lv->shots, NULL);
  }

  int sum = 0;

  for (iter = fn_list_first(lv->actors);
      iter != NULL;
      iter = fn_list_next(iter)) {
    fn_actor_t * actor = (fn_actor_t *)iter->data;

    /* one actor's act function can kill another, which leaves a
     * NULL entry behind until the sweep below */
    if (actor == NULL) {
      continue;
    }

    if  (actor->acts_while_invisible || actor->is_visible) {
      sum++;
      res = fn_actor_act(actor);
      if (res == 0) {
        /* set the cleanup flag and free the memory */
        cleanup = 1;
        iter->data = NULL;
        if (lv->num_carry_dirty < FN_LEVEL_MAXCARRY) {
          lv->carry_dirty[lv->num_carry_dirty++] = actor->lastdrawn;
        } else {
          lv->prev_valid = 0;
        }
        fn_actor_free(actor); actor = NULL;
      }
    }
  }

  if (cleanup) {
    /* clean up the actors that are finished */
    cleanup = 0;
    lv->actors = fn_list_remove_all(lv->actors, NULL);
  }

  fn_hero_next_animationframe(hero);
  fn_hero_update_animation(hero);

  return 1;
};

/* --------------------------------------------------------------- */

void fn_level_hero_interact_stop(fn_level_t * lv)
{
  if (lv->interactor != NULL) {
    fn_actor_hero_interact_stop(lv->interactor);
  }
  lv->interactor = NULL;
}

/* --------------------------------------------------------------- */

int fn_level_hero_interact_start(fn_level_t * lv)
{
  fn_list_t * iter = NULL;
  for (iter = fn_list_first(lv->actors);
      iter != NULL;
      iter = fn_list_next(iter)) {
    fn_actor_t * actor = (fn_actor_t *)iter->data;

    if (actor != NULL && fn_actor_hero_can_interact(actor)) {

      fn_hero_t * hero = fn_level_get_hero(lv);
      SDL_Rect * heropos = fn_hero_get_position(hero);

      if (fn_collision_touch_rect_rect(heropos,
            fn_actor_get_position(actor)))
      {
        fn_level_hero_interact_stop(lv);

        lv->interactor = actor;
        fn_actor_hero_interact_start(actor);
        return 1;
      }
    }
  }
  return 0;
}

/* --------------------------------------------------------------- */

fn_actor_t * fn_level_add_actor(fn_level_t * lv,
    fn_actor_type_e type,
    Uint16 x,
    Uint16 y)
{
  fn_actor_t * actor = fn_actor_create(lv, type, x, y);
  lv->actors = fn_list_append(lv->actors, actor);

  return actor;
}

/* --------------------------------------------------------------- */

fn_actor_t * fn_level_add_initial_actor(fn_level_t * lv,
    fn_actor_type_e type,
    Uint16 x,
    Uint16 y)
{
  fn_actor_t * actor = fn_level_add_actor(
      lv,
      type,
      x * FN_TILE_WIDTH,
      y * FN_TILE_HEIGHT);
  return actor;
}

/* --------------------------------------------------------------- */

fn_shot_t * fn_level_add_shot(fn_level_t * lv,
    fn_horizontal_direction_e direction,
    Uint16 x,
    Uint16 y)
{
  fn_shot_t * shot = fn_shot_create(lv,
      x, y, direction);

  int addition = (direction == fn_horizontal_direction_right ?
      1 : -1);

  lv->shots = fn_list_append(lv->shots, shot);

  fn_shot_push(shot, addition * FN_HALFTILE_WIDTH);

  Uint8 draw_collision_bounds =
    fn_environment_get_draw_collision_bounds(lv->environment);

  fn_shot_set_draw_collision_bounds(shot,
      draw_collision_bounds);
  return shot;
}

/* --------------------------------------------------------------- */

void fn_level_add_particle_firework(fn_level_t * lv,
    Uint16 x, Uint16 y, Uint8 num_particles)
{
  Uint8 i;
  for (i = 0; i < num_particles; i++) {
    switch(i % 4) {
      case 0:
        fn_level_add_actor(lv, FN_ACTOR_PARTICLE_PINK,
            x, y);
        break;
      case 1:
        fn_level_add_actor(lv, FN_ACTOR_PARTICLE_BLUE,
            x, y);
        break;
      case 2:
        fn_level_add_actor(lv, FN_ACTOR_PARTICLE_WHITE,
            x, y);
        break;
      case 3:
        fn_level_add_actor(lv, FN_ACTOR_PARTICLE_GREEN,
            x, y);
        break;
      default:
        /* Do nothing, cannot be entered. */
        break;
    }
  }
}

/* --------------------------------------------------------------- */

void fn_level_fire_shot(fn_level_t * lv)
{
  fn_hero_t * hero = fn_level_get_hero(lv);

  if (lv->num_shots < fn_hero_get_firepower(hero)) {
    SDL_Rect * position = fn_hero_get_position(hero);

    fn_level_add_shot(lv, hero->direction, position->x, position->y);
    lv->num_shots++;
    fn_sound_play(FN_SOUND_PLAYERGUN);
  }
}

/* --------------------------------------------------------------- */

fn_list_t * fn_level_get_items_of_type(fn_level_t * lv,
    fn_actor_type_e type)
{
  fn_list_t * ret = NULL;
  fn_list_t * iter = NULL;
  for (iter = fn_list_first(lv->actors);
      iter != fn_list_last(lv->actors);
      iter = fn_list_next(iter)) {
    fn_actor_t * actor = iter->data;
    if (actor != NULL && actor->type == type) {
      ret = fn_list_append(ret, actor);
    }
  }
  return ret;
}

/* --------------------------------------------------------------- */

Uint8 fn_level_solid_collides(fn_level_t * lv,
    SDL_Rect * rect)
{
  Uint16 i = 0;
  Uint16 j = 0;
  SDL_Rect solidrect;
  solidrect.w = FN_TILE_WIDTH;
  solidrect.h = FN_TILE_HEIGHT;

  for (i = rect->x / FN_TILE_WIDTH;
      i < (rect->x + rect->w) / FN_TILE_WIDTH + 1;
      i++) {
    for (j = rect->y / FN_TILE_WIDTH;
        j < (rect->y + rect->h) / FN_TILE_HEIGHT + 1;
        j++)
    {
      if (fn_level_is_solid(lv, i, j)) {
        solidrect.x = i * FN_TILE_WIDTH;
        solidrect.y = j * FN_TILE_HEIGHT;
        if (fn_collision_overlap_rect_rect(&solidrect, rect)) {
          return 1;
        }
      }
    }
  }
  return 0;
}

/* --------------------------------------------------------------- */

Uint8 fn_level_stands_on_solid_ground_completely(fn_level_t * lv,
    SDL_Rect * rect)
{
  if ((rect->y + rect->h) % FN_TILE_HEIGHT) {
    return 0;
  }
  Uint16 i = 0;
  Uint16 j = (rect->y + rect->h) / FN_TILE_HEIGHT;
  for (i = rect->x / FN_TILE_WIDTH;
      i < (rect->x + rect->w - 1) / FN_TILE_WIDTH + 1;
      i++)
  {
    if (!fn_level_is_solid(lv, i, j)) {
      return 0;
    }
  }
  return 1;
}

/* --------------------------------------------------------------- */


Uint8 fn_level_stands_on_solid_ground_partially(fn_level_t * lv,
    SDL_Rect * rect)
{
  if ((rect->y + rect->h) % FN_TILE_HEIGHT) {
    return 0;
  }
  Uint16 i = 0;
  Uint16 j = (rect->y + rect->h) / FN_TILE_HEIGHT;
  for (i = rect->x / FN_TILE_WIDTH;
      i < (rect->x + rect->w - 1) / FN_TILE_WIDTH + 1;
      i++)
  {
    if (fn_level_is_solid(lv, i, j)) {
      return 1;
    }
  }
  return 0;
}

/* --------------------------------------------------------------- */

Uint8 fn_level_push_rect_standing_on_solid_ground(
    fn_level_t * level, SDL_Rect * rect, Sint8 offset,
    Uint8 gravity)
{
  if (fn_level_solid_collides(level, rect)) {
    /* locked in, so don't move at all */
    return 0;
  }

  /* fall down as far as possible */
  fn_level_rect_fall_down(level, rect, gravity);

  /* check if we stand on solid ground before movement */
  Uint8 stood_solid = fn_level_stands_on_solid_ground_completely(
      level, rect);

  rect->x += offset;

  if (fn_level_solid_collides(level, rect)) {
    /* we collide with something, so we revert to original position */
    rect->x -= offset;
    return 0;
  }

  if (stood_solid && fn_level_stands_on_solid_ground_completely(
        level, rect)) {
    /* we stood on solid ground before, and still do. */
    return 1;
  } else if (stood_solid) {
    /* we stood on solid ground before, but do no longer now. */
    rect->x -= offset;
    return 0;
  } else {
    /* we walk on partial solid ground as long as possible. */
    return 1;
  }
}

/* --------------------------------------------------------------- */

Uint8 fn_level_rect_fall_down(
    fn_level_t * level, SDL_Rect * rect, Uint8 dist)
{
  if (fn_level_solid_collides(level, rect)) {
    /* can't fall down because collides with solid ground */
    return 0;
  }
  if (fn_level_stands_on_solid_ground_partially(level, rect)) {
    /* stands on solid ground so can't fall down */
    return 0;
  }
  Uint8 i = 0;
  while (i < dist) {
    /* check how far we can fall down */
    rect->y++;
    if (fn_level_stands_on_solid_ground_partially(level, rect)) {
      return i;
    }
    i++;
  }
  return i;
}

/* --------------------------------------------------------------- */

fn_environment_t * fn_level_get_environment(fn_level_t * level)
{
  return level->environment;
}

/* --------------------------------------------------------------- */

