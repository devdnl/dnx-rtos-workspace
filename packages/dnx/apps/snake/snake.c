/*==============================================================================
@file   snake.c

@author Daniel Zorychta

@brief  Snake game for VT100/xterm terminals (libtui).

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
#define BOARD_W       30
#define BOARD_H       20
#define CELLS         (BOARD_W * BOARD_H)
#define BOX_W         (BOARD_W * 2 + 2)
#define BOX_H         (BOARD_H + 2)
#define PANEL_W       14
#define LAYOUT_W      (BOX_W + 2 + PANEL_W)
#define MIN_COLS      LAYOUT_W
#define MIN_ROWS      (BOX_H + 2)
#define START_LEN     4
#define START_TICK_MS 160
#define MIN_TICK_MS   60
#define TICK_STEP_MS  4  /* faster by this time every food */
#define DIR_QUEUE     3  /* direction changes pressed between ticks */

#define ATTR_SCREEN   TUI_ATTR(TUI_WHITE, TUI_BLACK)
#define ATTR_FRAME    TUI_ATTR(TUI_BRIGHT(TUI_WHITE), TUI_BLACK)
#define ATTR_TITLE    (TUI_ATTR(TUI_BRIGHT(TUI_GREEN), TUI_BLACK) | TUI_BOLD)
#define ATTR_LABEL    TUI_ATTR(TUI_CYAN, TUI_BLACK)
#define ATTR_VALUE    (TUI_ATTR(TUI_BRIGHT(TUI_WHITE), TUI_BLACK) | TUI_BOLD)
#define ATTR_HELP     TUI_ATTR(TUI_BLACK, TUI_CYAN)
#define ATTR_EMPTY    TUI_ATTR(TUI_BRIGHT(TUI_BLACK), TUI_BLACK)
#define ATTR_HEAD     TUI_ATTR(TUI_BLACK, TUI_YELLOW)
#define ATTR_BODY     TUI_ATTR(TUI_BLACK, TUI_GREEN)
#define ATTR_DEAD     TUI_ATTR(TUI_BLACK, TUI_RED)
#define ATTR_FOOD     (TUI_ATTR(TUI_BRIGHT(TUI_RED), TUI_BLACK) | TUI_BOLD)

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef enum {
        DIR_UP,
        DIR_RIGHT,
        DIR_DOWN,
        DIR_LEFT,
} dir_t;

typedef struct {
        uint8_t x;
        uint8_t y;
} pos_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/
static void place_food(void);
static void new_game(void);
static void push_dir(dir_t dir);
static void step(void);
static int tick_ms(void);
static void draw(tui_t *tui);

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        pos_t body[CELLS]; /* ring buffer, head at body[head] */
        uint8_t occupied[BOARD_H][BOARD_W];
        int head;
        int len;
        int grow;
        dir_t dir;
        dir_t queue[DIR_QUEUE];
        int queued;
        pos_t food;
        uint32_t score;
        uint32_t high_score;
        bool game_over;
        bool wrap; /* walls wrap around */
};

static const int8_t DX[4] = {0, 1, 0, -1};
static const int8_t DY[4] = {-1, 0, 1, 0};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(snake, STACK_DEPTH_MEDIUM);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief Place food at random free cell.
 */
//==============================================================================
static void place_food(void)
{
        int free_cells = CELLS - global->len;

        if (free_cells <= 0) {
                global->game_over = true;
                return;
        }

        int n = (int)((unsigned)rand() % (unsigned)free_cells);

        for (int y = 0; y < BOARD_H; y++) {
                for (int x = 0; x < BOARD_W; x++) {
                        if (global->occupied[y][x]) {
                                continue;
                        }

                        if (n-- == 0) {
                                global->food.x = x;
                                global->food.y = y;
                                return;
                        }
                }
        }
}

//==============================================================================
/**
 * @brief Reset game state.
 */
//==============================================================================
static void new_game(void)
{
        memset(global->occupied, 0, sizeof(global->occupied));

        global->len = START_LEN;
        global->head = START_LEN - 1;
        global->grow = 0;
        global->dir = DIR_RIGHT;
        global->queued = 0;
        global->score = 0;
        global->game_over = false;

        for (int i = 0; i < START_LEN; i++) {
                global->body[i].x = BOARD_W / 4 + i;
                global->body[i].y = BOARD_H / 2;
                global->occupied[BOARD_H / 2][BOARD_W / 4 + i] = 1;
        }

        place_food();
}

//==============================================================================
/**
 * @brief Queue direction change (reversal and repeated direction are ignored).
 */
//==============================================================================
static void push_dir(dir_t dir)
{
        dir_t last = (global->queued > 0) ? global->queue[global->queued - 1] : global->dir;

        if ((dir == last) or (dir == ((last + 2) % 4)) or (global->queued >= DIR_QUEUE)) {
                return;
        }

        global->queue[global->queued++] = dir;
}

//==============================================================================
/**
 * @brief Move snake one cell.
 */
//==============================================================================
static void step(void)
{
        if (global->queued > 0) {
                global->dir = global->queue[0];
                global->queued--;
                memmove(&global->queue[0], &global->queue[1], global->queued * sizeof(dir_t));
        }

        pos_t h = global->body[global->head];
        int x = h.x + DX[global->dir];
        int y = h.y + DY[global->dir];

        if (global->wrap) {
                x = (x + BOARD_W) % BOARD_W;
                y = (y + BOARD_H) % BOARD_H;

        } else if ((x < 0) or (x >= BOARD_W) or (y < 0) or (y >= BOARD_H)) {
                global->game_over = true;
                return;
        }

        /* tail moves away in this step unless snake grows */
        int tail = (global->head - global->len + 1 + CELLS) % CELLS;
        bool tail_moves = (global->grow == 0);

        if (tail_moves) {
                pos_t t = global->body[tail];
                global->occupied[t.y][t.x] = 0;
        }

        if (global->occupied[y][x]) {
                if (tail_moves) {
                        pos_t t = global->body[tail];
                        global->occupied[t.y][t.x] = 1;
                }

                global->game_over = true;
                return;
        }

        if (tail_moves) {
                global->len--;
        } else {
                global->grow--;
        }

        global->head = (global->head + 1) % CELLS;
        global->body[global->head].x = x;
        global->body[global->head].y = y;
        global->occupied[y][x] = 1;
        global->len++;

        if ((x == global->food.x) and (y == global->food.y)) {
                global->grow += 2;
                global->score += 10;

                if (global->score > global->high_score) {
                        global->high_score = global->score;
                }

                place_food();
        }
}

//==============================================================================
/**
 * @brief Time of one move (faster with score).
 */
//==============================================================================
static int tick_ms(void)
{
        int ms = START_TICK_MS - (int)(global->score / 10) * TICK_STEP_MS;
        ms = (ms < MIN_TICK_MS) ? MIN_TICK_MS : ms;

        /* vertical moves are slower: cell is 2 characters wide, 1 character high */
        if ((global->dir == DIR_UP) or (global->dir == DIR_DOWN)) {
                ms = ms * 3 / 2;
        }

        return ms;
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

        tui_print_at(tui, bx + (BOX_W - 5) / 2, by, ATTR_TITLE, "SNAKE");

        tui_set_attr(tui, ATTR_FRAME);
        tui_box(tui, bx, by + 1, BOX_W, BOX_H, global->wrap ? TUI_BOX_SINGLE : TUI_BOX_DOUBLE);

        for (int y = 0; y < BOARD_H; y++) {
                for (int x = 0; x < BOARD_W; x++) {
                        if (not global->occupied[y][x]) {
                                tui_print_at(tui, bx + 1 + x * 2, by + 2 + y, ATTR_EMPTY, " .");
                        }
                }
        }

        tui_print_at(tui, bx + 1 + global->food.x * 2, by + 2 + global->food.y, ATTR_FOOD, "\xE2\x97\x86 ");

        for (int i = 0; i < global->len; i++) {
                pos_t p = global->body[(global->head - i + CELLS) % CELLS];
                uint16_t attr = (i > 0) ? ATTR_BODY : global->game_over ? ATTR_DEAD : ATTR_HEAD;
                const char *s = (i > 0) ? "  " : (global->dir == DIR_LEFT) ? ": " : " :";

                if ((i == 0) and ((global->dir == DIR_UP) or (global->dir == DIR_DOWN))) {
                        s = "''";
                }

                tui_print_at(tui, bx + 1 + p.x * 2, by + 2 + p.y, attr, s);
        }

        int px = bx + BOX_W + 2;
        int py = by + 2;

        tui_print_at(tui, px, py++, ATTR_LABEL, "Score");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, py++);
        tui_printf(tui, "%lu", (unsigned long)global->score);

        tui_print_at(tui, px, py++, ATTR_LABEL, "Length");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, py++);
        tui_printf(tui, "%d", global->len);

        tui_print_at(tui, px, py++, ATTR_LABEL, "High score");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, py++);
        tui_printf(tui, "%lu", (unsigned long)global->high_score);

        tui_print_at(tui, px, py++, ATTR_LABEL, "Walls");
        tui_print_at(tui, px + 1, py++, ATTR_VALUE, global->wrap ? "wrap" : "solid");

        tui_set_attr(tui, ATTR_HELP);
        tui_fill(tui, 0, rows - 1, cols, 1, ' ');
        tui_move(tui, 1, rows - 1);
        tui_puts(tui, "\xE2\x86\x90\xE2\x86\x91\xE2\x86\x92\xE2\x86\x93 turn  p pause  w walls  q quit");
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

        clock_t next_step = get_uptime_ms() + tick_ms();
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
                        next_step = get_uptime_ms() + tick_ms();
                }

                draw(tui);
                tui_refresh(tui);

                clock_t now = get_uptime_ms();
                int key = TUI_KEY_NONE;

                if (now < next_step) {
                        key = tui_getkey(tui, (int)(next_step - now));
                }

                switch (key) {
                case TUI_KEY_NONE:
                        step();
                        next_step = get_uptime_ms() + tick_ms();
                        break;

                case 'q':
                case 'Q':
                case TUI_KEY_F(10):
                case TUI_KEY_CTRL('X'):
                        run = not tui_yesno(tui, "Snake", "Quit game?", false);
                        next_step = get_uptime_ms() + tick_ms();
                        break;

                case TUI_KEY_CTRL('L'):
                case TUI_KEY_RESIZE:
                        tui_redraw(tui);
                        break;

                case TUI_KEY_UP:
                        push_dir(DIR_UP);
                        break;

                case TUI_KEY_RIGHT:
                        push_dir(DIR_RIGHT);
                        break;

                case TUI_KEY_DOWN:
                        push_dir(DIR_DOWN);
                        break;

                case TUI_KEY_LEFT:
                        push_dir(DIR_LEFT);
                        break;

                case 'w':
                case 'W':
                        global->wrap = not global->wrap;
                        break;

                case 'p':
                case 'P':
                        tui_msgbox(tui, "Pause", "Game paused.\nPress Enter to continue.", false);
                        next_step = get_uptime_ms() + tick_ms();
                        break;

                default:
                        break;
                }
        }

        tui_deinit(tui);

        printf("Score: %lu, length: %d\n", (unsigned long)global->score, global->len);

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
