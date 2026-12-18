/*==============================================================================
@file   invaders.c

@author Daniel Zorychta

@brief  Invaders shoot'em up game for VT100/xterm terminals (libtui).

        MIT License

        Copyright (C) 2026 Daniel Zorychta <daniel.zorychta@gmail.com>

        Permission is hereby granted, free of charge, to any person obtaining
        a copy of this software and associated documentation files (the
        "Software"), to deal in the Software without restriction, including
        without limitation the rights to use, copy, modify, merge, publish,
        distribute, sublicense, and/or sell copies of the Software, and to
        permit persons to whom the Software is furnished to do so, subject to
        the following conditions:

        The above copyright notice and this permission notice shall be included
        in all copies or substantial portions of the Software.

        THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
        OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
        FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
        THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
        OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
        ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
        OTHER DEALINGS IN THE SOFTWARE.

==============================================================================*/

/*==============================================================================
  Include files
==============================================================================*/
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <iso646.h>
#include <dnx/os.h>
#include <tui.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define FIELD_W          60 /* characters */
#define FIELD_H          20 /* rows */
#define BOX_W            (FIELD_W + 2)
#define BOX_H            (FIELD_H + 2)
#define PANEL_W          14
#define LAYOUT_W         (BOX_W + 2 + PANEL_W)
#define MIN_COLS         LAYOUT_W
#define MIN_ROWS         (BOX_H + 2)

#define ALIEN_ROWS       5
#define ALIEN_COLS       8
#define ALIEN_W          3  /* sprite width */
#define ALIEN_DX         6  /* distance between columns */
#define ALIEN_DY         2  /* distance between rows */
#define ALIEN_TOP        2  /* first row of formation in wave 1 */
#define ALIEN_EXPLODE    4  /* ticks of explosion */

#define UFO_Y            0
#define UFO_W            5
#define UFO_STEP_TICKS   2
#define UFO_CHANCE       400 /* 1/N per tick */

#define SHIELDS          4
#define SHIELD_W         7
#define SHIELD_Y         (FIELD_H - 5)
#define SHIELD_H         2

#define PLAYER_Y         (FIELD_H - 1)
#define PLAYER_W         3
#define PLAYER_STEP      2

#define BOMBS            3
#define BOMB_STEP_TICKS  3
#define BOMB_CHANCE      12 /* 1/N per tick */

#define LIVES            3
#define TICK_MS          40
#define HIT_PAUSE_MS     900

#define ATTR_SCREEN      TUI_ATTR(TUI_WHITE, TUI_BLACK)
#define ATTR_FRAME       TUI_ATTR(TUI_BRIGHT(TUI_WHITE), TUI_BLACK)
#define ATTR_TITLE       (TUI_ATTR(TUI_BRIGHT(TUI_GREEN), TUI_BLACK) | TUI_BOLD)
#define ATTR_LABEL       TUI_ATTR(TUI_CYAN, TUI_BLACK)
#define ATTR_VALUE       (TUI_ATTR(TUI_BRIGHT(TUI_WHITE), TUI_BLACK) | TUI_BOLD)
#define ATTR_HELP        TUI_ATTR(TUI_BLACK, TUI_CYAN)
#define ATTR_PLAYER      (TUI_ATTR(TUI_BRIGHT(TUI_GREEN), TUI_BLACK) | TUI_BOLD)
#define ATTR_PLAYER_HIT  (TUI_ATTR(TUI_BRIGHT(TUI_RED), TUI_BLACK) | TUI_BOLD)
#define ATTR_SHOT        (TUI_ATTR(TUI_BRIGHT(TUI_WHITE), TUI_BLACK) | TUI_BOLD)
#define ATTR_BOMB        (TUI_ATTR(TUI_BRIGHT(TUI_YELLOW), TUI_BLACK) | TUI_BOLD)
#define ATTR_SHIELD      TUI_ATTR(TUI_GREEN, TUI_BLACK)
#define ATTR_UFO         (TUI_ATTR(TUI_BRIGHT(TUI_RED), TUI_BLACK) | TUI_BOLD)
#define ATTR_EXPLODE     (TUI_ATTR(TUI_BRIGHT(TUI_YELLOW), TUI_BLACK) | TUI_BOLD)
#define ATTR_GROUND      TUI_ATTR(TUI_GREEN, TUI_BLACK)

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct {
        int x;
        int y;
        bool active;
} shot_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/
static int rnd(int n);
static void new_wave(void);
static void new_game(void);
static int alien_x(int c);
static int alien_y(int r);
static int aliens_alive(void);
static bool hit_alien(int x, int y);
static bool hit_shield(int x, int y);
static void move_formation(void);
static void drop_bombs(void);
static void move_bombs(void);
static void move_shot(void);
static void move_ufo(void);
static void tick(void);
static void player_hit_pause(tui_t *tui);
static void draw(tui_t *tui);

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        uint8_t alien[ALIEN_ROWS][ALIEN_COLS]; /* 0: dead, 1: alive, >1: explosion */
        bool shield[SHIELD_H][FIELD_W];
        int form_x;  /* formation position (column 0, row 0) */
        int form_y;
        int form_dir;
        int form_timer;
        bool frame;  /* animation frame */
        int player_x;
        bool player_hit;
        shot_t shot;
        shot_t bomb[BOMBS];
        int bomb_timer;
        shot_t ufo;
        int ufo_dir;
        int ufo_timer;
        int ufo_explode;
        uint32_t ufo_score;
        int lives;
        int wave;
        uint32_t score;
        uint32_t high_score;
        bool game_over;
        uint32_t ticks;
};

/* own sprites: 2 animation frames per row type */
static const char *const ALIEN_SPRITE[ALIEN_ROWS][2] = {
        {"{@}", "}@{"},
        {"/o\\", "\\o/"},
        {"/o\\", "\\o/"},
        {"<#>", ">#<"},
        {"<#>", ">#<"},
};

static const uint8_t ALIEN_COLOR[ALIEN_ROWS] = {
        TUI_MAGENTA, TUI_CYAN, TUI_CYAN, TUI_YELLOW, TUI_YELLOW,
};

static const uint8_t ALIEN_SCORE[ALIEN_ROWS] = {30, 20, 20, 10, 10};

static const char *const SHIELD_SHAPE[SHIELD_H] = {
        " ##### ",
        "### ###",
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(invaders, STACK_DEPTH_MEDIUM);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief Random number 0..n-1.
 */
//==============================================================================
static int rnd(int n)
{
        return (int)((unsigned)rand() % (unsigned)n);
}

//==============================================================================
/**
 * @brief Start new wave of aliens. Each next wave starts one row lower.
 */
//==============================================================================
static void new_wave(void)
{
        memset(global->alien, 1, sizeof(global->alien));

        int lower = global->wave - 1;
        lower = (lower > 3) ? 3 : lower;

        global->form_x = (FIELD_W - ((ALIEN_COLS - 1) * ALIEN_DX + ALIEN_W)) / 2;
        global->form_y = ALIEN_TOP + lower;
        global->form_dir = 1;
        global->form_timer = 0;
        global->shot.active = false;
        global->ufo.active = false;
        global->ufo_explode = 0;

        for (int i = 0; i < BOMBS; i++) {
                global->bomb[i].active = false;
        }
}

//==============================================================================
/**
 * @brief Reset game state.
 */
//==============================================================================
static void new_game(void)
{
        memset(global->shield, 0, sizeof(global->shield));

        int gap = (FIELD_W - SHIELDS * SHIELD_W) / SHIELDS;

        for (int s = 0; s < SHIELDS; s++) {
                int sx = gap / 2 + s * (SHIELD_W + gap);

                for (int r = 0; r < SHIELD_H; r++) {
                        for (int c = 0; c < SHIELD_W; c++) {
                                global->shield[r][sx + c] = (SHIELD_SHAPE[r][c] == '#');
                        }
                }
        }

        global->player_x = (FIELD_W - PLAYER_W) / 2;
        global->player_hit = false;
        global->lives = LIVES;
        global->wave = 1;
        global->score = 0;
        global->game_over = false;

        new_wave();
}

//==============================================================================
/**
 * @brief Screen position of alien column/row.
 */
//==============================================================================
static int alien_x(int c)
{
        return global->form_x + c * ALIEN_DX;
}

static int alien_y(int r)
{
        return global->form_y + r * ALIEN_DY;
}

//==============================================================================
/**
 * @brief Number of living aliens.
 */
//==============================================================================
static int aliens_alive(void)
{
        int n = 0;

        for (int r = 0; r < ALIEN_ROWS; r++) {
                for (int c = 0; c < ALIEN_COLS; c++) {
                        n += (global->alien[r][c] == 1);
                }
        }

        return n;
}

//==============================================================================
/**
 * @brief Hit alien at position (starts explosion).
 */
//==============================================================================
static bool hit_alien(int x, int y)
{
        int dy = y - global->form_y;
        int dx = x - global->form_x;

        if ((dy < 0) or (dx < 0) or (dy % ALIEN_DY) or ((dx % ALIEN_DX) >= ALIEN_W)) {
                return false;
        }

        int r = dy / ALIEN_DY;
        int c = dx / ALIEN_DX;

        if ((r >= ALIEN_ROWS) or (c >= ALIEN_COLS) or (global->alien[r][c] != 1)) {
                return false;
        }

        global->alien[r][c] = 1 + ALIEN_EXPLODE;
        global->score += ALIEN_SCORE[r];

        return true;
}

//==============================================================================
/**
 * @brief Destroy shield piece at position.
 */
//==============================================================================
static bool hit_shield(int x, int y)
{
        int r = y - SHIELD_Y;

        if ((r < 0) or (r >= SHIELD_H) or (x < 0) or (x >= FIELD_W) or not global->shield[r][x]) {
                return false;
        }

        global->shield[r][x] = false;

        return true;
}

//==============================================================================
/**
 * @brief Move formation: sideways, down and back at field edge. Fewer aliens
 *        move faster.
 */
//==============================================================================
static void move_formation(void)
{
        int alive = aliens_alive();

        if (++global->form_timer < 1 + alive / 3) {
                return;
        }

        global->form_timer = 0;
        global->frame = not global->frame;

        int left = FIELD_W, right = -1, bottom = -1;

        for (int r = 0; r < ALIEN_ROWS; r++) {
                for (int c = 0; c < ALIEN_COLS; c++) {
                        if (global->alien[r][c] == 1) {
                                left = (alien_x(c) < left) ? alien_x(c) : left;
                                right = (alien_x(c) + ALIEN_W - 1 > right) ? alien_x(c) + ALIEN_W - 1 : right;
                                bottom = (alien_y(r) > bottom) ? alien_y(r) : bottom;
                        }
                }
        }

        if (right < 0) {
                return;
        }

        if ((left + global->form_dir < 0) or (right + global->form_dir >= FIELD_W)) {
                global->form_dir = -global->form_dir;
                global->form_y++;
                bottom++;
        } else {
                global->form_x += global->form_dir;
        }

        /* aliens crush shields */
        for (int r = 0; r < ALIEN_ROWS; r++) {
                for (int c = 0; c < ALIEN_COLS; c++) {
                        if (global->alien[r][c] == 1) {
                                for (int i = 0; i < ALIEN_W; i++) {
                                        hit_shield(alien_x(c) + i, alien_y(r));
                                }
                        }
                }
        }

        if (bottom >= PLAYER_Y) {
                global->game_over = true;
        }
}

//==============================================================================
/**
 * @brief Random alien from bottom of a column drops a bomb.
 */
//==============================================================================
static void drop_bombs(void)
{
        if (rnd(BOMB_CHANCE) != 0) {
                return;
        }

        int c = rnd(ALIEN_COLS);

        for (int r = ALIEN_ROWS - 1; r >= 0; r--) {
                if (global->alien[r][c] != 1) {
                        continue;
                }

                for (int i = 0; i < BOMBS; i++) {
                        if (not global->bomb[i].active) {
                                global->bomb[i].active = true;
                                global->bomb[i].x = alien_x(c) + 1;
                                global->bomb[i].y = alien_y(r) + 1;
                                break;
                        }
                }

                break;
        }
}

//==============================================================================
/**
 * @brief Move bombs down, hit shields and player.
 */
//==============================================================================
static void move_bombs(void)
{
        if (++global->bomb_timer < BOMB_STEP_TICKS) {
                return;
        }

        global->bomb_timer = 0;

        for (int i = 0; i < BOMBS; i++) {
                shot_t *b = &global->bomb[i];

                if (not b->active) {
                        continue;
                }

                b->y++;

                if (hit_shield(b->x, b->y) or (b->y >= FIELD_H)) {
                        b->active = false;

                } else if ((b->y == PLAYER_Y) and (b->x >= global->player_x)
                           and (b->x < global->player_x + PLAYER_W)) {
                        b->active = false;
                        global->player_hit = true;

                } else if (global->shot.active and (global->shot.x == b->x)
                           and ((global->shot.y == b->y) or (global->shot.y == b->y - 1))) {
                        b->active = false;
                        global->shot.active = false;
                }
        }
}

//==============================================================================
/**
 * @brief Move player's shot up, hit aliens, shields and UFO.
 */
//==============================================================================
static void move_shot(void)
{
        shot_t *s = &global->shot;

        if (not s->active) {
                return;
        }

        s->y--;

        if (s->y < 0) {
                s->active = false;

        } else if (hit_alien(s->x, s->y) or hit_shield(s->x, s->y)) {
                s->active = false;

        } else if (global->ufo.active and (s->y == UFO_Y) and (s->x >= global->ufo.x)
                   and (s->x < global->ufo.x + UFO_W)) {
                s->active = false;
                global->ufo.active = false;
                global->ufo_explode = 15;
                global->ufo_score = 50 * (1 + rnd(6));
                global->score += global->ufo_score;
        }
}

//==============================================================================
/**
 * @brief UFO flies over the formation from time to time.
 */
//==============================================================================
static void move_ufo(void)
{
        if (global->ufo_explode > 0) {
                global->ufo_explode--;
        }

        if (not global->ufo.active) {
                if ((global->ufo_explode == 0) and (global->form_y > UFO_Y + 1) and (rnd(UFO_CHANCE) == 0)) {
                        global->ufo.active = true;
                        global->ufo_dir = rnd(2) ? 1 : -1;
                        global->ufo.x = (global->ufo_dir > 0) ? -UFO_W : FIELD_W;
                        global->ufo_timer = 0;
                }
                return;
        }

        if (++global->ufo_timer < UFO_STEP_TICKS) {
                return;
        }

        global->ufo_timer = 0;
        global->ufo.x += global->ufo_dir;

        if ((global->ufo.x < -UFO_W) or (global->ufo.x > FIELD_W)) {
                global->ufo.active = false;
        }
}

//==============================================================================
/**
 * @brief One game tick.
 */
//==============================================================================
static void tick(void)
{
        global->ticks++;

        for (int r = 0; r < ALIEN_ROWS; r++) {
                for (int c = 0; c < ALIEN_COLS; c++) {
                        if (global->alien[r][c] > 1) {
                                global->alien[r][c] = (global->alien[r][c] == 2) ? 0 : global->alien[r][c] - 1;
                        }
                }
        }

        move_shot();
        move_formation();
        drop_bombs();
        move_bombs();
        move_ufo();

        if (global->score > global->high_score) {
                global->high_score = global->score;
        }

        if (aliens_alive() == 0) {
                bool exploding = false;

                for (int r = 0; r < ALIEN_ROWS; r++) {
                        for (int c = 0; c < ALIEN_COLS; c++) {
                                exploding |= (global->alien[r][c] > 1);
                        }
                }

                if (not exploding) {
                        global->wave++;
                        new_wave();
                }
        }
}

//==============================================================================
/**
 * @brief Show hit player for a while, then remove bombs and continue.
 */
//==============================================================================
static void player_hit_pause(tui_t *tui)
{
        draw(tui);
        tui_refresh(tui);

        clock_t tend = get_uptime_ms() + HIT_PAUSE_MS;
        clock_t now;
        while ((now = get_uptime_ms()) < tend) {
                (void)tui_getkey(tui, (int)(tend - now));
        }

        global->player_hit = false;
        global->shot.active = false;

        for (int i = 0; i < BOMBS; i++) {
                global->bomb[i].active = false;
        }

        if (--global->lives <= 0) {
                global->game_over = true;
        }
}

//==============================================================================
/**
 * @brief Draw whole screen.
 */
//==============================================================================
static void draw(tui_t *tui)
{
        int cols = tui_cols(tui);
        int rows = tui_rows(tui);

        tui_set_attr(tui, ATTR_SCREEN);
        tui_clear(tui);
        tui_set_cursor(tui, -1, -1);

        if ((cols < MIN_COLS) or (rows < MIN_ROWS)) {
                tui_move(tui, 0, 0);
                tui_printf(tui, "Terminal %dx%d is too small (min. %dx%d)", cols, rows, MIN_COLS, MIN_ROWS);
                tui_move(tui, 0, 1);
                tui_puts(tui, "q: quit, Ctrl+L: redraw");
                return;
        }

        int bx = (cols - LAYOUT_W) / 2;
        int by = (rows - MIN_ROWS) / 2;
        int fx = bx + 1;
        int fy = by + 2;

        tui_print_at(tui, bx + (BOX_W - 8) / 2, by, ATTR_TITLE, "INVADERS");

        tui_set_attr(tui, ATTR_FRAME);
        tui_box(tui, bx, by + 1, BOX_W, BOX_H, TUI_BOX_DOUBLE);

        /* aliens */
        for (int r = 0; r < ALIEN_ROWS; r++) {
                for (int c = 0; c < ALIEN_COLS; c++) {
                        int x = fx + alien_x(c);
                        int y = fy + alien_y(r);

                        if ((global->alien[r][c] == 0) or (alien_y(r) >= FIELD_H)) {
                                continue;
                        }

                        if (global->alien[r][c] > 1) {
                                tui_print_at(tui, x, y, ATTR_EXPLODE, global->alien[r][c] & 1 ? "\\*/" : "/*\\");
                        } else {
                                tui_print_at(tui, x, y, TUI_ATTR(TUI_BRIGHT(ALIEN_COLOR[r]), TUI_BLACK) | TUI_BOLD,
                                             ALIEN_SPRITE[r][global->frame]);
                        }
                }
        }

        /* UFO (clipped to field) */
        if (global->ufo.active or (global->ufo_explode > 0)) {
                char buf[16];

                if (global->ufo.active) {
                        strcpy(buf, "<=O=>");
                } else {
                        snprintf(buf, sizeof(buf), "%5lu", (unsigned long)global->ufo_score);
                }

                for (int i = 0; i < UFO_W; i++) {
                        int x = global->ufo.x + i;

                        if ((x >= 0) and (x < FIELD_W) and (buf[i] != ' ')) {
                                char ch[2] = {buf[i], '\0'};
                                tui_print_at(tui, fx + x, fy + UFO_Y, ATTR_UFO, ch);
                        }
                }
        }

        /* shields */
        for (int r = 0; r < SHIELD_H; r++) {
                for (int x = 0; x < FIELD_W; x++) {
                        if (global->shield[r][x]) {
                                tui_print_at(tui, fx + x, fy + SHIELD_Y + r, ATTR_SHIELD, "\xE2\x96\x88");
                        }
                }
        }

        /* shots */
        if (global->shot.active) {
                tui_print_at(tui, fx + global->shot.x, fy + global->shot.y, ATTR_SHOT, "|");
        }

        for (int i = 0; i < BOMBS; i++) {
                if (global->bomb[i].active) {
                        tui_print_at(tui, fx + global->bomb[i].x, fy + global->bomb[i].y, ATTR_BOMB,
                                     (global->ticks / 4) & 1 ? "/" : "\\");
                }
        }

        /* player */
        tui_print_at(tui, fx + global->player_x, fy + PLAYER_Y,
                     global->player_hit ? ATTR_PLAYER_HIT : ATTR_PLAYER,
                     global->player_hit ? "*X*" : "/A\\");

        /* side panel */
        int px = bx + BOX_W + 2;
        int py = by + 2;

        tui_print_at(tui, px, py++, ATTR_LABEL, "Score");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, py++);
        tui_printf(tui, "%lu", (unsigned long)global->score);

        tui_print_at(tui, px, py++, ATTR_LABEL, "Wave");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, py++);
        tui_printf(tui, "%d", global->wave);

        tui_print_at(tui, px, py++, ATTR_LABEL, "Lives");
        tui_move(tui, px + 1, py++);
        tui_set_attr(tui, ATTR_PLAYER);
        for (int i = 0; i < global->lives; i++) {
                tui_puts(tui, "/A\\ ");
        }

        tui_print_at(tui, px, py++, ATTR_LABEL, "High score");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, py++);
        tui_printf(tui, "%lu", (unsigned long)global->high_score);

        py++;
        tui_print_at(tui, px, py++, ATTR_LABEL, "Points");
        for (int r = 0; r < ALIEN_ROWS; r += 2) {
                tui_print_at(tui, px + 1, py, TUI_ATTR(TUI_BRIGHT(ALIEN_COLOR[r]), TUI_BLACK) | TUI_BOLD,
                             ALIEN_SPRITE[r][0]);
                tui_set_attr(tui, ATTR_SCREEN);
                tui_move(tui, px + 5, py++);
                tui_printf(tui, "= %u", ALIEN_SCORE[r]);
        }
        tui_print_at(tui, px + 1, py, ATTR_UFO, "<=O=>");
        tui_print_at(tui, px + 7, py++, ATTR_SCREEN, "= ?");

        tui_set_attr(tui, ATTR_HELP);
        tui_fill(tui, 0, rows - 1, cols, 1, ' ');
        tui_move(tui, 1, rows - 1);
        tui_puts(tui, "\xE2\x86\x90\xE2\x86\x92 move  Space fire  p pause  q quit");
}

//==============================================================================
/**
 * @brief Program main function
 */
//==============================================================================
int main(int argc, char *argv[])
{
        (void)argc;
        (void)argv;

        tui_t *tui = tui_init();
        if (not tui) {
                perror("Terminal initialization error");
                return EXIT_FAILURE;
        }

        srand((unsigned)get_uptime_ms());

        new_game();

        clock_t next_tick = get_uptime_ms() + TICK_MS;
        bool run = true;

        while (run) {
                if (global->game_over) {
                        draw(tui);
                        tui_refresh(tui);

                        char msg[64];
                        snprintf(msg, sizeof(msg), "Score: %lu\n\nPlay again?", (unsigned long)global->score);

                        if (not tui_yesno(tui, "Game over", msg, true)) {
                                break;
                        }

                        new_game();
                        next_tick = get_uptime_ms() + TICK_MS;
                }

                clock_t now = get_uptime_ms();
                int key = TUI_KEY_NONE;

                if (now < next_tick) {
                        key = tui_getkey(tui, (int)(next_tick - now));
                }

                switch (key) {
                case TUI_KEY_NONE:
                        tick();

                        if (global->player_hit) {
                                player_hit_pause(tui);
                                next_tick = get_uptime_ms();
                        }

                        next_tick += TICK_MS;

                        /* do not catch up after long stop (e.g. slow terminal) */
                        now = get_uptime_ms();
                        if (next_tick < now) {
                                next_tick = now + TICK_MS;
                        }

                        draw(tui);
                        tui_refresh(tui);
                        break;

                case 'q':
                case 'Q':
                case TUI_KEY_F(10):
                case TUI_KEY_CTRL('X'):
                        run = not tui_yesno(tui, "Invaders", "Quit game?", false);
                        next_tick = get_uptime_ms() + TICK_MS;
                        break;

                case TUI_KEY_CTRL('L'):
                case TUI_KEY_RESIZE:
                        tui_redraw(tui);
                        break;

                case TUI_KEY_LEFT:
                case 'a':
                case 'A':
                        global->player_x -= PLAYER_STEP;
                        global->player_x = (global->player_x < 0) ? 0 : global->player_x;
                        break;

                case TUI_KEY_RIGHT:
                case 'd':
                case 'D':
                        global->player_x += PLAYER_STEP;
                        if (global->player_x > FIELD_W - PLAYER_W) {
                                global->player_x = FIELD_W - PLAYER_W;
                        }
                        break;

                case ' ':
                        if (not global->shot.active) {
                                global->shot.active = true;
                                global->shot.x = global->player_x + PLAYER_W / 2;
                                global->shot.y = PLAYER_Y;
                        }
                        break;

                case 'p':
                case 'P':
                        tui_msgbox(tui, "Pause", "Game paused.\nPress Enter to continue.", false);
                        next_tick = get_uptime_ms() + TICK_MS;
                        break;

                default:
                        break;
                }
        }

        tui_deinit(tui);

        printf("Score: %lu, wave: %d\n", (unsigned long)global->score, global->wave);

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
