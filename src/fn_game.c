/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/*******************************************************************
 *
 * Project: FreeNukum 2D Jump'n Run
 * File:    Gameplay functions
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

#include <unistd.h>
#include <string.h>
#include <fcntl.h>
#include <stdlib.h>
#include <time.h>

/* --------------------------------------------------------------- */

#include "fn_tick.h"
#include "fn_sound.h"
#include "fn_environment.h"
#include "fn_hero.h"
#include "fn_game.h"
#include "fn_borders.h"
#include "fn_picture_splash.h"
#include "fn_infobox.h"
#include "fn_level.h"
#include "fn_drop.h"

/* --------------------------------------------------------------- */

#ifdef FN_ATARI_PROFILE
/* Where do the milliseconds go? Accumulators in 200Hz system timer
 * units, read live via the emulator debugger (the game runs in
 * supervisor mode, so 0x4BA is readable):
 * [0] draw time  [1] frames drawn  [2] act time  [3] ticks acted
 * [4] frames skipped  [5] compose  [6] actor blits  [7] screen blit
 * [8] full composes   [9] scroll composes
 * [10] composes from scratch (nothing valid)  [11] vertical moves
 * [12] stripe re-anchors carried
 * [13]-[17] the render check's (fn_level.c), or in a plain profile
 * build [13] re-anchor time, [14] rows carried, [15] time before the
 * compose */
volatile Uint32 fn_prof[32];
#define FN_HZ200 (*(volatile Uint32 *)0x4baUL)
#endif

/* --------------------------------------------------------------- */

/**
 * Show the episode ending: story screens over the END picture.
 * The wording is a period-appropriate approximation of the
 * original epilogue - correct it against the original if needed.
 */
static void fn_game_end_sequence(fn_environment_t * env)
{
  char filename[30];

  char * msg1 =
    "Incredible work, Duke!\n"
    "You wrecked Dr. Proton's\n"
    "army of Techbots and\n"
    "saved the city!\n";
  char * msg2 =
    "But Proton has fled to\n"
    "his secret moonbase.\n"
    "The chase continues in\n"
    "Episode Two!\n";

  snprintf(
      filename, 30, "END.DN%d", fn_environment_get_episode(env));

  fn_sound_play(FN_SOUND_THEND);
  fn_picture_splash_show_with_message(
      env,
      filename,
      msg1,
      0,
      144);
  fn_picture_splash_show_with_message(
      env,
      filename,
      msg2,
      79,
      144);
}

/* --------------------------------------------------------------- */

/* How far apart the camera's positions are sideways. Half a tile,
 * the hero's own step, where the BLiTTER copies the level window to
 * the screen: the window then sits 8 pixels off the screen's 16-pixel
 * groups every other step, and STDL shifts it through a buffer of its
 * own in two passes on the chip (about 11ms on a Mega STE against 5
 * for an unshifted copy). A plain ST would shift it on the CPU, four
 * to six times the copy, so there the camera keeps to whole tiles. */
static int fn_game_camera_xstep(void)
{
  return STDL_GetMachineInfo()->has_blitter && STDL_UseBlitter(-1)
    ? FN_HALFTILE_WIDTH : FN_TILE_WIDTH;
}

/* Put the camera on its grid. Vertically that is half a tile, the
 * hero's own step, so the view follows every step of a jump or a
 * fall: the level stripe is anchored to the level, so a vertical
 * step only composes the row it uncovers and the cells the backdrop
 * shows through (fn_level_blit_to_surface). Sideways see
 * fn_game_camera_xstep. */
static void fn_game_snap_camera(SDL_Rect * r, Uint8 pixelsize)
{
  r->x -= r->x % (fn_game_camera_xstep() * pixelsize);
  r->y -= r->y % (FN_HALFTILE_HEIGHT * pixelsize);
}

/* --------------------------------------------------------------- */

#ifdef FN_CAMERA_TOUR
/* The render check's camera (fn_level.c holds each frame's compose
 * to a full one): instead of following the hero it wanders the level
 * by random steps of up to two tiles either way, the scroll path's
 * reach, and once in 32 frames jumps somewhere beyond it, so every
 * way the stripe scrolls and is re-anchored gets drawn and compared;
 * one frame in four it holds still, so the copies of only what
 * changed are compared too. The same path every run. */
static void fn_game_camera_tour(SDL_Rect * r, Uint8 pixelsize)
{
  static Uint32 seed = 0x2545F491UL;
  Sint32 maxx = (Sint32)FN_LEVEL_WIDTH * FN_TILE_WIDTH * pixelsize
    - r->w;
  Sint32 maxy = (Sint32)FN_LEVEL_HEIGHT * FN_TILE_HEIGHT * pixelsize
    - r->h;
  Sint32 x = r->x, y = r->y;

  /* xorshift: no multiply */
  seed ^= seed << 13;
  seed ^= seed >> 17;
  seed ^= seed << 5;
  if (((seed >> 27) & 3) == 0) {
    /* hold still: the frame copies only the cells that changed */
  } else if ((seed & 31) == 0) {
    x = (Sint32)((seed >> 5) % (Uint32)(maxx + 1));
    y = (Sint32)((seed >> 15) % (Uint32)(maxy + 1));
  } else {
    x += ((Sint32)((seed >> 5) % 9) - 4) * FN_HALFTILE_WIDTH
      * pixelsize;
    y += ((Sint32)((seed >> 9) % 9) - 4) * FN_HALFTILE_HEIGHT
      * pixelsize;
  }
  if (x < 0) x = 0;
  if (x > maxx) x = maxx;
  if (y < 0) y = 0;
  if (y > maxy) y = maxy;
  r->x = (Sint16)x;
  r->y = (Sint16)y;
  fn_game_snap_camera(r, pixelsize);
}
#endif

/* --------------------------------------------------------------- */

void fn_game_start(
    fn_environment_t * env)
{
  int res;

  /* Initialize Random Number Generator. */
  srand(time(NULL));

  char * msg1 =
    "So you're the pitiful\n"
    "hero they sent to stop\n"
    "me.  I, Dr. Proton, will\n"
    "soon rule the world!\n";
  char * msg2 =
    "You're wrong, Proton\n"
    "breath.  I'll be done\n"
    "with you and still have\n"
    "time to watch Oprah!\n";

  char filename[30];

  snprintf(
      filename, 30, "BADGUY.DN%d", fn_environment_get_episode(env));
  res = fn_picture_splash_show_with_message(
      env,
      filename,
      msg1,
      0,
      144);

  snprintf(
      filename, 30, "DUKE.DN%d", fn_environment_get_episode(env));
  res = fn_picture_splash_show_with_message(
      env,
      filename,
      msg2,
      79,
      144);

  fn_hero_t * hero = fn_environment_get_hero(env);
  fn_hero_reset(hero);

  SDL_Surface * screen = fn_environment_get_screen(env);
  SDL_FillRect(screen, NULL, 0);

  fn_borders_blit(env);

  fn_borders_blit_life(env);

  fn_borders_blit_score(env);

  fn_borders_blit_firepower(env);

  fn_borders_blit_inventory(env);

  SDL_UpdateRect(screen, 0, 0, 0, 0);

  { /* start the game itself */

    int level = 1;
    int interlevel = 0;
    int success = 1;

    fn_infobox_show(env,
        "Get ready FreeNukum,\nyou are going in.\n");

    while (success && level < 13) {
      if (interlevel) {
        /* interlevel - but not after the final level */
        if (level < 12) {
          success = fn_game_start_in_level(2,
              env);
        }
        level++;
        if (level == 2) {
          level++;
        }
        interlevel = 0;
      } else {
        /* real level */
        success = fn_game_start_in_level(level,
            env);
        if (success) {
          fn_sound_play(FN_SOUND_LEVELDONE);
        }
        interlevel = 1;
      }
    }

    if (success) {
      /* the player finished, so we show the end sequence */
      fn_game_end_sequence(env);
    }
  }

}

int fn_game_start_in_level(
    int levelnumber,
    fn_environment_t * env)
{
  int returnvalue = 0;
  int fd = 0;
  fn_level_t * lv = NULL;
  SDL_Rect dstrect;
  SDL_Rect srcrect;
  SDL_Event event;
  int res = 0;
  int doupdate = 1;
  int drawskips = 0;

  fn_hero_t * hero = fn_environment_get_hero(env);

  SDL_Surface * backdrop = NULL;;
  int backdropnumber = 0;

  switch(levelnumber) {
    case 1:
      backdropnumber = 0;
      break;
    case 3:
      backdropnumber = 0;
      break;
    case 4:
      backdropnumber = 7;
      break;
    case 5:
      backdropnumber = 3;
      break;
    case 6:
      backdropnumber = 2;
      break;
    case 7:
      backdropnumber = 1;
      break;
    case 8:
      backdropnumber = 3;
      break;
    case 9:
      backdropnumber = 5;
      break;
    case 10:
      backdropnumber = 1;
      break;
    default:
      backdropnumber = 1;
      break;
  }

  char backdropfile[1024];
  snprintf(backdropfile,
      1024,
      "%s/DROP%d.DN%d",
      fn_environment_get_datapath(env),
      backdropnumber,
      fn_environment_get_episode(env));
  fd = open(backdropfile, O_RDONLY);

  if (fd == -1)
  {
    fprintf(stderr, "Could not open file %s\n", backdropfile);
    perror("Can't open file");
  } else {
    fn_tileheader_t h;
    fn_tile_loadheader(fd, &h);
    backdrop = fn_drop_load(fd,
        env);
    if (backdrop == NULL) {
      printf("could not load backdrop");
    }
    close(fd);
  }

  char levelfile[1024];
  snprintf(levelfile, 1024, "%s/WORLDAL%X.DN%d",
      fn_environment_get_datapath(env),
      levelnumber,
      fn_environment_get_episode(env));
  fd = open(levelfile, O_RDONLY);

  if (fd == -1)
  {
    fprintf(stderr, "Could not open file %s\n", levelfile);
    perror("Can't open file");
    goto cleanup;
  }

  fn_heap_report("before level");

  lv = fn_level_load(fd, env);
  if (lv == NULL)
  {
    close(fd);
    fprintf(stderr, "Could not load level from file %s\n", levelfile);
    goto cleanup;
  }
  close(fd);

  fn_heap_report("after level");

  Uint8 pixelsize = fn_environment_get_pixelsize(env);
  dstrect.x = FN_TILE_WIDTH * pixelsize;
  dstrect.y = FN_TILE_HEIGHT * pixelsize;
  dstrect.w = (FN_LEVELWINDOW_WIDTH + 2) * pixelsize * FN_TILE_WIDTH;
  dstrect.h = (FN_LEVELWINDOW_HEIGHT + 2) * pixelsize * FN_TILE_HEIGHT;

  srcrect.x = (fn_hero_get_x(hero)+FN_TILE_WIDTH) * pixelsize -
    dstrect.w / 2;
  srcrect.y = fn_hero_get_y(hero) * pixelsize - dstrect.h / 2;
  if (srcrect.x < 0) {
    srcrect.x = 0;
  }
  if (srcrect.y < 0) {
    srcrect.y = 0;
  }
  fn_game_snap_camera(&srcrect, pixelsize);
  srcrect.w = FN_LEVELWINDOW_WIDTH * pixelsize * FN_TILE_WIDTH;
  srcrect.h = FN_LEVELWINDOW_HEIGHT * pixelsize * FN_TILE_HEIGHT;

  /* drop input that queued up while the level was loading, so a
   * stick waggle or held key from the menu cannot replay into the
   * hero the moment the level appears */
  while (SDL_PollEvent(&event));

  {
    /* make the first frame appear */
    SDL_Event event;
    event.type = SDL_USEREVENT;
    event.user.code = fn_event_heromoved;
    event.user.data1 = hero;
    event.user.data2 = 0;
    SDL_PushEvent(&event);
  }

  Uint8 directions = 0;

  int updateWholeScreen = 1;

  SDL_Surface * screen =
    fn_environment_get_screen(env);

  /* The mainloop of the level */
  while (fn_level_keep_on_playing(lv))
  {
    if (doupdate) {
      /* anything already queued (input, or the hero-moved event a
       * tick has just pushed, which sets the camera) is handled
       * before drawing, so the frame shows the latest state.
       *
       * frameskip: when the next tick is already due, run the logic
       * first and draw once we caught up, so the game keeps
       * real-time speed on slow machines. Never skip more than 3
       * ticks in a row. Only due ticks count towards that: when
       * queued events counted too, the hero-moved event after every
       * walking tick used one up, and a plain ST scrolling the
       * level fell behind and ran at under 90% speed. */
      if (!updateWholeScreen && SDL_PollEvent(NULL)) {
        /* handle the event first */
      } else if (!updateWholeScreen && drawskips < 3 && fn_tick_due()) {
        drawskips++;
#ifdef FN_ATARI_PROFILE
        fn_prof[4]++;
#endif
      } else {
        SDL_Surface * screen = fn_environment_get_screen(env);
#ifdef FN_ATARI_PROFILE
        Uint32 prof_t0 = FN_HZ200;
#endif
        drawskips = 0;
#ifdef FN_CAMERA_TOUR
        fn_game_camera_tour(&srcrect, pixelsize);
#endif
        fn_level_blit_to_surface(lv,
            screen,
            &dstrect,
            &srcrect,
            backdrop,
            NULL);
        if (updateWholeScreen) {
          SDL_UpdateRect(screen, 0, 0, 0, 0);
          updateWholeScreen = 0;
        } else {
          SDL_UpdateRect(screen,
              dstrect.x,
              dstrect.y,
              dstrect.w,
              dstrect.h);
        }
        doupdate = 0;
#ifdef FN_ATARI_PROFILE
        fn_prof[0] += FN_HZ200 - prof_t0;
        fn_prof[1]++;
#endif
      }
    }

    res = fn_wait_event_tick(&event);
    if (res == 1) {
      switch(event.type) {
        case SDL_QUIT:
          goto cleanup;
          break;
        case SDL_KEYDOWN:
          switch(event.key.keysym.sym) {
            case SDLK_q:
            case SDLK_ESCAPE:
              fn_sound_play(FN_SOUND_PLAYERQUIT);
              goto cleanup;
              break;
            case SDLK_F1:
              /* the border art promises help on F1 (and the ST
               * Help key maps here too) */
              fn_infobox_show(env,
                  "Arrows:  walk, use items\n"
                  "Ctrl:    jump\n"
                  "Alt:     fire\n"
                  "Esc/Q:   quit level\n"
                  "\n"
                  "Joystick: move and fire;\n"
                  "push up to use or jump.\n");
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              doupdate = 1;
              break;
            case SDLK_1:
              fn_hero_set_inventory(hero, fn_hero_get_inventory(hero) |
                  FN_INVENTORY_KEY_RED);
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case SDLK_2:
              fn_hero_set_inventory(hero, fn_hero_get_inventory(hero) |
                  FN_INVENTORY_KEY_GREEN);
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case SDLK_3:
              fn_hero_set_inventory(hero, fn_hero_get_inventory(hero) |
                  FN_INVENTORY_KEY_BLUE);
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case SDLK_4:
              fn_hero_set_inventory(hero, fn_hero_get_inventory(hero) |
                  FN_INVENTORY_KEY_PINK);
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case SDLK_5:
              fn_hero_set_inventory(hero, fn_hero_get_inventory(hero) |
                  FN_INVENTORY_BOOT);
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case SDLK_6:
              fn_hero_set_inventory(hero, fn_hero_get_inventory(hero) |
                  FN_INVENTORY_GLOVE);
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case SDLK_7:
              fn_hero_set_inventory(hero, fn_hero_get_inventory(hero) |
                  FN_INVENTORY_CLAMP);
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case SDLK_8:
              fn_hero_set_inventory(hero, fn_hero_get_inventory(hero) |
                  FN_INVENTORY_ACCESS_CARD);
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case SDLK_9:
              fn_hero_set_firepower(hero, fn_hero_get_firepower(hero) +
                  1);
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case SDLK_0:
              lv->levelpassed = 1;
              lv->do_play = 0;
              break;
            case SDLK_f:
              fn_environment_toggle_fullscreen(env);
              break;
            case SDLK_DOWN:
              if (event.key.keysym.mod & KMOD_SHIFT) {
                if (srcrect.y + srcrect.h
                    < FN_LEVEL_HEIGHT * pixelsize * FN_TILE_HEIGHT) {
                  srcrect.y += pixelsize * FN_HALFTILE_HEIGHT;
                }
              }
              doupdate = 1;
              break;
            case SDLK_UP:
              if (event.key.keysym.mod & KMOD_SHIFT) {
                if (srcrect.y > 0) {
                  srcrect.y -= pixelsize * FN_HALFTILE_HEIGHT;
                }
              } else if (!fn_level_hero_interact_start(lv)
                  && (event.key.keysym.mod & KMOD_JOYSTICK)) {
                /* joystick up doubles as the jump button when
                 * there is nothing to use */
                if (hero->flying == FN_HERO_FLYING_FALSE) {
                  fn_sound_play(FN_SOUND_PLAYERJUMP);
                }
                fn_hero_set_flying(hero, FN_HERO_FLYING_TRUE);
                fn_hero_update_animation(hero);
              }
              doupdate = 1;
              break;
            case SDLK_LEFT:
              if (event.key.keysym.mod & KMOD_SHIFT) {
                if (srcrect.x > 0) {
                  srcrect.x -= pixelsize * FN_HALFTILE_WIDTH;
                }
              } else {
                directions |= FNK_LEFT_ENABLED;
                if (directions & FNK_RIGHT_ENABLED) {
                  fn_hero_set_motion(hero, FN_HERO_MOTION_NONE);
                } else {
                  fn_hero_set_direction(hero,
                      fn_horizontal_direction_left);
                  fn_hero_set_motion(hero, FN_HERO_MOTION_WALKING);
                }
                fn_hero_update_animation(hero);
              }
              doupdate = 1;
              break;
            case SDLK_RIGHT:
              if (event.key.keysym.mod & KMOD_SHIFT) {
                if (srcrect.x + srcrect.w
                    < FN_LEVEL_WIDTH * pixelsize * FN_TILE_WIDTH) {
                  srcrect.x += pixelsize * FN_HALFTILE_WIDTH;
                }
              } else {
                directions |= FNK_RIGHT_ENABLED;
                if (directions & FNK_LEFT_ENABLED) {
                  fn_hero_set_motion(hero, FN_HERO_MOTION_NONE);
                } else {
                  fn_hero_set_direction(hero,
                      fn_horizontal_direction_right);
                  fn_hero_set_motion(hero, FN_HERO_MOTION_WALKING);
                }
                fn_hero_update_animation(hero);
              }
              doupdate = 1;
              break;
            case SDLK_LCTRL:
              if (hero->flying == FN_HERO_FLYING_FALSE) {
                fn_sound_play(FN_SOUND_PLAYERJUMP);
              }
              fn_hero_set_flying(hero, FN_HERO_FLYING_TRUE);
              fn_hero_update_animation(hero);
              break;
            case SDLK_LALT:
              fn_hero_fire_start(hero);
              fn_level_fire_shot(lv);
              fn_hero_update_animation(hero);
              break;
            default:
              /* do nothing on other key input (yet) */
              break;
          }
          break;
        case SDL_KEYUP:
          switch(event.key.keysym.sym) {
            case SDLK_UP:
              fn_level_hero_interact_stop(lv);
              doupdate = 1;
              break;
            case SDLK_LEFT:
              directions &= ~FNK_LEFT_ENABLED;
              if (directions & FNK_RIGHT_ENABLED) {
                fn_hero_set_direction(hero,
                    fn_horizontal_direction_right);
                fn_hero_set_motion(hero, FN_HERO_MOTION_WALKING);
              } else {
                fn_hero_set_motion(hero, FN_HERO_MOTION_NONE);
              }
              fn_hero_update_animation(hero);
              break;
            case SDLK_RIGHT:
              directions &= ~FNK_RIGHT_ENABLED;
              if (directions & FNK_LEFT_ENABLED) {
                  fn_hero_set_direction(hero,
                      fn_horizontal_direction_left);
                  fn_hero_set_motion(hero, FN_HERO_MOTION_WALKING);
              } else {
                fn_hero_set_motion(hero, FN_HERO_MOTION_NONE);
              }
              break;
            case SDLK_LALT:
              fn_hero_fire_stop(hero);
              fn_hero_update_animation(hero);
              break;
            default:
              /* do nothing on other keys. */
              break;
          }
          break;
        case SDL_MOUSEBUTTONDOWN:
          switch(event.button.button) {
            case SDL_BUTTON_LEFT:
              fn_hero_fire_start(hero);
              fn_level_fire_shot(lv);
              fn_hero_update_animation(hero);
              break;
            case SDL_BUTTON_RIGHT:
              /* the right button is also joystick 1's fire button
               * (the IKBD shares the line), which already shoots
               * through the joykey emulation - so no jump here or
               * fire would jump too. Jump stays on the keyboard. */
              break;
            case SDL_BUTTON_MIDDLE:
              fn_level_hero_interact_start(lv);
              doupdate = 1;
              break;
            default:
              /* do nothing on other buttons. */
              break;
          }
          break;
        case SDL_MOUSEBUTTONUP:
          switch(event.button.button) {
            case SDL_BUTTON_LEFT:
              fn_hero_fire_stop(hero);
              fn_hero_update_animation(hero);
              break;
            case SDL_BUTTON_RIGHT:
              break;
            case SDL_BUTTON_MIDDLE:
              fn_level_hero_interact_stop(lv);
              doupdate = 1;
              break;
            default:
              /* do nothing on other buttons. */
              break;
          }
          break;
        case SDL_VIDEOEXPOSE:
          SDL_UpdateRect(screen, 0, 0, 0, 0);
          break;
        case SDL_USEREVENT:
          switch(event.user.code) {
            case fn_event_timer:
              {
#ifdef FN_ATARI_PROFILE
                Uint32 prof_t0 = FN_HZ200;
#endif
                fn_level_act(lv);
#ifdef FN_ATARI_PROFILE
                fn_prof[2] += FN_HZ200 - prof_t0;
                fn_prof[3]++;
#endif
              }
              doupdate = 1;
              break;
            case fn_event_heromoved:
              {
                SDL_Rect * heropos = fn_hero_get_position(hero);
                srcrect.x = pixelsize *
                  (heropos->x + heropos->w / 2 -
                   FN_LEVELWINDOW_WIDTH * FN_TILE_WIDTH / 2);
                if (srcrect.x < 0) {
                  srcrect.x = 0;
                }
                srcrect.y = pixelsize *
                  (heropos->y -
                   FN_LEVELWINDOW_HEIGHT * FN_TILE_HEIGHT / 2);
                if (srcrect.y < 0) {
                  srcrect.y = 0;
                }
                if (srcrect.x + srcrect.w >
                    FN_LEVEL_WIDTH * FN_TILE_WIDTH * pixelsize)
                {
                  srcrect.x =
                    FN_LEVEL_WIDTH * FN_TILE_WIDTH * pixelsize -
                    srcrect.w;
                }
                if (srcrect.y + srcrect.h >
                    FN_LEVEL_HEIGHT * FN_TILE_HEIGHT * pixelsize)
                {
                  srcrect.y =
                    FN_LEVEL_HEIGHT * FN_TILE_HEIGHT * pixelsize -
                    srcrect.h;
                }
                fn_game_snap_camera(&srcrect, pixelsize);
              }
              break;
            case fn_event_heroscored:
              fn_borders_blit_score(
                  env);
              /* TODO separately update this area. */
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case fn_event_hero_firepower_changed:
              fn_borders_blit_firepower(env);
              /* TODO separately update this area. */
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case fn_event_hero_inventory_changed:
              fn_borders_blit_inventory(env);
              /* TODO separately update this area. */
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case fn_event_hero_health_changed:
              fn_borders_blit_life(env);
              /* TODO separately update this area. */
              updateWholeScreen = 1;
              fn_level_request_refresh(lv);
              break;
            case fn_event_herolanded:
              fn_level_add_actor(lv, FN_ACTOR_DUSTCLOUD,
                  fn_hero_get_x(hero),
                  fn_hero_get_y(hero) + FN_TILE_HEIGHT
                  );
              break;
            default:
              /* don't do anything on other events. */
              break;
          }
          break;
        case SDL_MOUSEMOTION:
          /* we don't do anything on mouse movement */
          break;
        default:
          /* do nothing on any other events (joystick input arrives
           * as its own event types and is not handled yet). */
          break;
      }
    }
  }

cleanup:
  if (backdrop != NULL) {
    SDL_FreeSurface(backdrop);
  }
  if (lv != NULL) {
    returnvalue = lv->levelpassed;
    fn_level_free(lv);
  }

  fn_heap_report("level released");

  return returnvalue;
}

