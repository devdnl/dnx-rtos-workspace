/*==============================================================================
@file   breakout.c

@author Daniel Zorychta

@brief  Breakout game for VT100/xterm terminals (libtui).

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
#define FIELD_W       60 /* characters */
#define FIELD_H       20 /* rows */
#define BRICK_W       6
#define BRICK_COLS    (FIELD_W / BRICK_W)
#define BRICK_ROWS    6
#define BRICK_TOP     2
#define PADDLE_W      9
#define PADDLE_Y      (FIELD_H - 2)
#define PADDLE_STEP   3
#define BOX_W         (FIELD_W + 2)
#define BOX_H         (FIELD_H + 2)
#define PANEL_W       14
#define LAYOUT_W      (BOX_W + 2 + PANEL_W)
#define MIN_COLS      LAYOUT_W
#define MIN_ROWS      (BOX_H + 2)
#define LIVES         3
#define TICK_MS       20

/* fixed point: 1 character = FP units */
#define FP            256
#define BALL_VY       (FP * 15 / 100) /* rows per tick (7.5 rows/s) */
#define VY_LEVEL_STEP (FP * 2 / 100)  /* faster in next levels */
#define MAX_VY        (FP * 35 / 100)

#define ATTR_SCREEN   TUI_ATTR(TUI_WHITE, TUI_BLACK)
#define ATTR_FRAME    TUI_ATTR(TUI_BRIGHT(TUI_WHITE), TUI_BLACK)
#define ATTR_TITLE    (TUI_ATTR(TUI_BRIGHT(TUI_MAGENTA), TUI_BLACK) | TUI_BOLD)
#define ATTR_LABEL    TUI_ATTR(TUI_CYAN, TUI_BLACK)
#define ATTR_VALUE    (TUI_ATTR(TUI_BRIGHT(TUI_WHITE), TUI_BLACK) | TUI_BOLD)
#define ATTR_HELP     TUI_ATTR(TUI_BLACK, TUI_CYAN)
#define ATTR_PADDLE   TUI_ATTR(TUI_BLACK, TUI_WHITE)
#define ATTR_BALL     (TUI_ATTR(TUI_BRIGHT(TUI_WHITE), TUI_BLACK) | TUI_BOLD)
#define ATTR_HINT     (TUI_ATTR(TUI_BRIGHT(TUI_YELLOW), TUI_BLACK) | TUI_BOLD)

/*==============================================================================
  Local types, enums definitions
==============================================================================*/

/*==============================================================================
  Local function prototypes
==============================================================================*/
static void new_level(void);
static void new_game(void);
static void reset_ball(void);
static bool hit_brick(int x, int y);
static void tick(void);
static void move_paddle(int dx);
static void draw(tui_t *tui);

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        bool brick[BRICK_ROWS][BRICK_COLS];
        int bricks_left;
        int paddle_x;
        int ball_x; /* fixed point, character units */
        int ball_y;
        int vx;
        int vy;
        bool ball_on_paddle;
        int lives;
        int level;
        uint32_t score;
        uint32_t high_score;
        bool game_over;
};

static const uint8_t BRICK_COLOR[BRICK_ROWS] = {
        TUI_RED, TUI_MAGENTA, TUI_YELLOW, TUI_GREEN, TUI_CYAN, TUI_BLUE,
};

/* horizontal speed by hit position on paddle (characters per tick) */
static const int16_t PADDLE_VX[PADDLE_W] = {
        -FP * 40 / 100, -FP * 30 / 100, -FP * 20 / 100, -FP * 10 / 100, FP * 5 / 100,
        FP * 10 / 100,  FP * 20 / 100,  FP * 30 / 100,  FP * 40 / 100,
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(breakout, STACK_DEPTH_MEDIUM);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief Fill bricks, place ball on paddle.
 */
//==============================================================================
static void new_level(void)
{
        for (int r = 0; r < BRICK_ROWS; r++) {
                for (int c = 0; c < BRICK_COLS; c++) {
                        global->brick[r][c] = true;
                }
        }

        global->bricks_left = BRICK_ROWS * BRICK_COLS;
        global->paddle_x = (FIELD_W - PADDLE_W) / 2;

        reset_ball();
}

//==============================================================================
/**
 * @brief Reset game state.
 */
//==============================================================================
static void new_game(void)
{
        global->lives = LIVES;
        global->level = 1;
        global->score = 0;
        global->game_over = false;

        new_level();
}

//==============================================================================
/**
 * @brief Put ball on paddle (waits for launch).
 */
//==============================================================================
static void reset_ball(void)
{
        global->ball_on_paddle = true;
        global->ball_x = (global->paddle_x + PADDLE_W / 2) * FP + FP / 2;
        global->ball_y = (PADDLE_Y - 1) * FP + FP / 2;
        global->vx = PADDLE_VX[PADDLE_W / 2 + 1];

        int vy = BALL_VY + (global->level - 1) * VY_LEVEL_STEP;
        global->vy = -((vy > MAX_VY) ? MAX_VY : vy);
}

//==============================================================================
/**
 * @brief Remove brick at character position (if any).
 *
 * @return true if brick was hit.
 */
//==============================================================================
static bool hit_brick(int x, int y)
{
        int r = y - BRICK_TOP;
        int c = x / BRICK_W;

        if ((r < 0) or (r >= BRICK_ROWS) or (x < 0) or (c >= BRICK_COLS) or not global->brick[r][c]) {
                return false;
        }

        global->brick[r][c] = false;
        global->bricks_left--;
        global->score += (BRICK_ROWS - r) * 10;

        if (global->score > global->high_score) {
                global->high_score = global->score;
        }

        return true;
}

//==============================================================================
/**
 * @brief Move ball one tick: each axis separately, bounce on walls, bricks
 *        and paddle.
 */
//==============================================================================
static void tick(void)
{
        if (global->ball_on_paddle) {
                return;
        }

        /* horizontal */
        int nx = global->ball_x + global->vx;
        int cx = nx / FP;
        int cy = global->ball_y / FP;

        if ((nx < 0) or (cx >= FIELD_W)) {
                global->vx = -global->vx;

        } else if (hit_brick(cx, cy)) {
                global->vx = -global->vx;

        } else {
                global->ball_x = nx;
        }

        /* vertical */
        int ny = global->ball_y + global->vy;
        cx = global->ball_x / FP;
        cy = ny / FP;

        if (ny < 0) {
                global->vy = -global->vy;

        } else if (hit_brick(cx, cy)) {
                global->vy = -global->vy;

        } else if ((global->vy > 0) and (cy == PADDLE_Y) and (cx >= global->paddle_x)
                   and (cx < global->paddle_x + PADDLE_W)) {
                global->vy = -global->vy;
                global->vx = PADDLE_VX[cx - global->paddle_x];

        } else if (cy >= FIELD_H) {
                if (--global->lives <= 0) {
                        global->game_over = true;
                } else {
                        reset_ball();
                }
                return;

        } else {
                global->ball_y = ny;
        }

        if (global->bricks_left == 0) {
                global->level++;
                global->lives++;
                new_level();
        }
}

//==============================================================================
/**
 * @brief Move paddle, ball waiting for launch moves with it.
 */
//==============================================================================
static void move_paddle(int dx)
{
        int x = global->paddle_x + dx;

        x = (x < 0) ? 0 : (x > FIELD_W - PADDLE_W) ? FIELD_W - PADDLE_W : x;

        if (global->ball_on_paddle) {
                global->ball_x += (x - global->paddle_x) * FP;
        }

        global->paddle_x = x;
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

        tui_print_at(tui, bx + (BOX_W - 8) / 2, by, ATTR_TITLE, "BREAKOUT");

        tui_set_attr(tui, ATTR_FRAME);
        tui_box(tui, bx, by + 1, BOX_W, BOX_H, TUI_BOX_DOUBLE);

        for (int r = 0; r < BRICK_ROWS; r++) {
                for (int c = 0; c < BRICK_COLS; c++) {
                        if (global->brick[r][c]) {
                                tui_set_attr(tui, TUI_ATTR(TUI_BLACK, BRICK_COLOR[r]));
                                tui_fill(tui, fx + c * BRICK_W, fy + BRICK_TOP + r, BRICK_W - 1, 1, ' ');
                        }
                }
        }

        tui_set_attr(tui, ATTR_PADDLE);
        tui_fill(tui, fx + global->paddle_x, fy + PADDLE_Y, PADDLE_W, 1, ' ');

        tui_print_at(tui, fx + global->ball_x / FP, fy + global->ball_y / FP, ATTR_BALL, "\xE2\x97\x8F");

        if (global->ball_on_paddle) {
                tui_print_at(tui, fx + (FIELD_W - 20) / 2, fy + PADDLE_Y - 5, ATTR_HINT, "Space: launch ball");
        }

        int px = bx + BOX_W + 2;
        int py = by + 2;

        tui_print_at(tui, px, py++, ATTR_LABEL, "Score");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, py++);
        tui_printf(tui, "%lu", (unsigned long)global->score);

        tui_print_at(tui, px, py++, ATTR_LABEL, "Level");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, py++);
        tui_printf(tui, "%d", global->level);

        tui_print_at(tui, px, py++, ATTR_LABEL, "Lives");
        tui_move(tui, px + 1, py++);
        tui_set_attr(tui, TUI_ATTR(TUI_BRIGHT(TUI_RED), TUI_BLACK) | TUI_BOLD);
        for (int i = 0; i < global->lives; i++) {
                tui_puts(tui, "\xE2\x99\xA5 ");
        }

        tui_print_at(tui, px, py++, ATTR_LABEL, "High score");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, py++);
        tui_printf(tui, "%lu", (unsigned long)global->high_score);

        tui_set_attr(tui, ATTR_HELP);
        tui_fill(tui, 0, rows - 1, cols, 1, ' ');
        tui_move(tui, 1, rows - 1);
        tui_puts(tui, "\xE2\x86\x90\xE2\x86\x92 move  Space launch  p pause  q quit");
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
                        run = not tui_yesno(tui, "Breakout", "Quit game?", false);
                        next_tick = get_uptime_ms() + TICK_MS;
                        break;

                case TUI_KEY_CTRL('L'):
                case TUI_KEY_RESIZE:
                        tui_redraw(tui);
                        break;

                case TUI_KEY_LEFT:
                case 'a':
                case 'A':
                        move_paddle(-PADDLE_STEP);
                        break;

                case TUI_KEY_RIGHT:
                case 'd':
                case 'D':
                        move_paddle(PADDLE_STEP);
                        break;

                case ' ':
                        global->ball_on_paddle = false;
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

        printf("Score: %lu, level: %d\n", (unsigned long)global->score, global->level);

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
