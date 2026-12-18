/*==============================================================================
@file   tetris.c

@author Daniel Zorychta

@brief  Tetris game for VT100/xterm terminals (libtui).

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
#define BOARD_W        10
#define BOARD_H        20
#define PIECES         7
#define NO_PIECE       (-1)
#define BOX_W          (BOARD_W * 2 + 2)
#define BOX_H          (BOARD_H + 2)
#define PANEL_W        20
#define LAYOUT_W       (BOX_W + 2 + PANEL_W)
#define MIN_COLS       LAYOUT_W
#define MIN_ROWS       (BOX_H + 2)
#define MAX_LEVEL      20
#define FLASH_TIME_MS  150

#define ATTR_SCREEN    TUI_ATTR(TUI_WHITE, TUI_BLACK)
#define ATTR_FRAME     TUI_ATTR(TUI_BRIGHT(TUI_WHITE), TUI_BLACK)
#define ATTR_TITLE     (TUI_ATTR(TUI_BRIGHT(TUI_YELLOW), TUI_BLACK) | TUI_BOLD)
#define ATTR_LABEL     TUI_ATTR(TUI_CYAN, TUI_BLACK)
#define ATTR_VALUE     (TUI_ATTR(TUI_BRIGHT(TUI_WHITE), TUI_BLACK) | TUI_BOLD)
#define ATTR_HELP      TUI_ATTR(TUI_BLACK, TUI_CYAN)
#define ATTR_FLASH     TUI_ATTR(TUI_BLACK, TUI_WHITE)
#define ATTR_EMPTY     TUI_ATTR(TUI_BRIGHT(TUI_BLACK), TUI_BLACK)

/* cell (r, c) of 4x4 piece mask, bit 15 is top-left corner */
#define MASK_CELL(mask, r, c) ((mask) & (0x8000 >> ((r) * 4 + (c))))

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct {
        int type;
        int rot;
        int x;
        int y;
} piece_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/
static bool fits(int type, int rot, int x, int y);
static int next_from_bag(void);
static bool spawn(int type);
static void lock_piece(void);
static int clear_lines(tui_t *tui);
static bool move(int dx, int dy);
static void rotate(int dir);
static void hold(void);
static int drop_distance(void);
static void hard_drop(tui_t *tui);
static bool step_down(tui_t *tui);
static int gravity_ms(void);
static void new_game(void);
static void draw_cell(tui_t *tui, int x, int y, int color, bool ghost);
static void draw_preview(tui_t *tui, int x, int y, const char *title, int type, bool dim);
static void draw_board(tui_t *tui, int bx, int by, uint32_t flash_rows);
static void draw_panel(tui_t *tui, int px, int py);
static void draw(tui_t *tui, uint32_t flash_rows);

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        int8_t board[BOARD_H][BOARD_W]; /* NO_PIECE or piece type */
        piece_t cur;
        int next;
        int held;
        bool hold_used;
        uint8_t bag[PIECES];
        int bag_left;
        uint32_t score;
        uint32_t high_score;
        int lines;
        int start_level;
        int level;
        bool game_over;
        bool blocks_ascii; /* "[]" blocks for terminals without colors */
        bool ghost;
};

/* rotations of pieces: I, J, L, O, S, T, Z */
static const uint16_t SHAPE[PIECES][4] = {
        {0x0F00, 0x2222, 0x00F0, 0x4444},
        {0x8E00, 0x6440, 0x0E20, 0x44C0},
        {0x2E00, 0x4460, 0x0E80, 0xC440},
        {0x6600, 0x6600, 0x6600, 0x6600},
        {0x6C00, 0x4620, 0x06C0, 0x8C40},
        {0x4E00, 0x4640, 0x0E40, 0x4C40},
        {0xC600, 0x2640, 0x0C60, 0x4C80},
};

static const uint8_t COLOR[PIECES] = {
        TUI_CYAN, TUI_BLUE, TUI_WHITE, TUI_YELLOW, TUI_GREEN, TUI_MAGENTA, TUI_RED,
};

/* wall kicks tried after rotation: x offsets, then one row up */
static const int8_t KICK[][2] = {
        {0, 0}, {-1, 0}, {1, 0}, {-2, 0}, {2, 0}, {0, -1}, {-1, -1}, {1, -1},
};

/* gravity interval of level (ms) */
static const uint16_t GRAVITY_MS[MAX_LEVEL + 1] = {
        800, 800, 720, 630, 550, 470, 380, 300, 220, 130, 100,
        90,  85,  80,  75,  70,  65,  60,  55,  50,  45,
};

static const uint16_t LINE_SCORE[5] = {0, 100, 300, 500, 800};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(tetris, STACK_DEPTH_MEDIUM);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief Check if piece fits on board at selected position.
 */
//==============================================================================
static bool fits(int type, int rot, int x, int y)
{
        uint16_t mask = SHAPE[type][rot];

        for (int r = 0; r < 4; r++) {
                for (int c = 0; c < 4; c++) {
                        if (not MASK_CELL(mask, r, c)) {
                                continue;
                        }

                        int bx = x + c;
                        int by = y + r;

                        if ((bx < 0) or (bx >= BOARD_W) or (by >= BOARD_H)) {
                                return false;
                        }

                        if ((by >= 0) and (global->board[by][bx] != NO_PIECE)) {
                                return false;
                        }
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief Next piece type from shuffled bag of all 7 pieces.
 */
//==============================================================================
static int next_from_bag(void)
{
        if (global->bag_left == 0) {
                for (int i = 0; i < PIECES; i++) {
                        global->bag[i] = i;
                }

                for (int i = PIECES - 1; i > 0; i--) {
                        int j = (int)((unsigned)rand() % (unsigned)(i + 1));
                        uint8_t t = global->bag[i];
                        global->bag[i] = global->bag[j];
                        global->bag[j] = t;
                }

                global->bag_left = PIECES;
        }

        return global->bag[--global->bag_left];
}

//==============================================================================
/**
 * @brief Place new piece at top of board.
 *
 * @return false if piece does not fit (game over).
 */
//==============================================================================
static bool spawn(int type)
{
        global->cur.type = type;
        global->cur.rot = 0;
        global->cur.x = (BOARD_W - 4) / 2;
        global->cur.y = (type == 0) ? -1 : 0;

        return fits(type, 0, global->cur.x, global->cur.y);
}

//==============================================================================
/**
 * @brief Copy current piece to board.
 */
//==============================================================================
static void lock_piece(void)
{
        uint16_t mask = SHAPE[global->cur.type][global->cur.rot];

        for (int r = 0; r < 4; r++) {
                for (int c = 0; c < 4; c++) {
                        int by = global->cur.y + r;

                        if (MASK_CELL(mask, r, c) and (by >= 0)) {
                                global->board[by][global->cur.x + c] = global->cur.type;
                        }
                }
        }
}

//==============================================================================
/**
 * @brief Remove full lines (with short flash) and update score.
 *
 * @return number of removed lines.
 */
//==============================================================================
static int clear_lines(tui_t *tui)
{
        uint32_t full = 0;
        int count = 0;

        for (int y = 0; y < BOARD_H; y++) {
                bool is_full = true;

                for (int x = 0; (x < BOARD_W) and is_full; x++) {
                        is_full = (global->board[y][x] != NO_PIECE);
                }

                if (is_full) {
                        full |= (1UL << y);
                        count++;
                }
        }

        if (count == 0) {
                return 0;
        }

        /* flash; keys pressed in the meantime are dropped */
        global->cur.type = NO_PIECE;
        draw(tui, full);
        tui_refresh(tui);

        clock_t tend = get_uptime_ms() + FLASH_TIME_MS;
        clock_t now;
        while ((now = get_uptime_ms()) < tend) {
                (void)tui_getkey(tui, (int)(tend - now));
        }

        for (int y = 0; y < BOARD_H; y++) {
                if (full & (1UL << y)) {
                        memmove(&global->board[1], &global->board[0], (size_t)y * BOARD_W);
                        memset(&global->board[0], NO_PIECE, BOARD_W);
                }
        }

        global->lines += count;
        global->score += (uint32_t)LINE_SCORE[count] * global->level;

        int level = global->start_level + global->lines / 10;
        global->level = (level > MAX_LEVEL) ? MAX_LEVEL : level;

        return count;
}

//==============================================================================
/**
 * @brief Move current piece if possible.
 */
//==============================================================================
static bool move(int dx, int dy)
{
        piece_t *p = &global->cur;

        if (fits(p->type, p->rot, p->x + dx, p->y + dy)) {
                p->x += dx;
                p->y += dy;
                return true;
        }

        return false;
}

//==============================================================================
/**
 * @brief Rotate current piece (dir: 1 clockwise, -1 counterclockwise).
 */
//==============================================================================
static void rotate(int dir)
{
        piece_t *p = &global->cur;
        int rot = (p->rot + dir + 4) % 4;

        for (size_t i = 0; i < sizeof(KICK) / sizeof(KICK[0]); i++) {
                int x = p->x + KICK[i][0];
                int y = p->y + KICK[i][1];

                if (fits(p->type, rot, x, y)) {
                        p->rot = rot;
                        p->x = x;
                        p->y = y;
                        return;
                }
        }
}

//==============================================================================
/**
 * @brief Swap current piece with held piece (once per piece).
 */
//==============================================================================
static void hold(void)
{
        if (global->hold_used) {
                return;
        }

        int cur = global->cur.type;

        if (global->held == NO_PIECE) {
                global->held = cur;
                global->game_over = not spawn(global->next);
                global->next = next_from_bag();
        } else {
                int held = global->held;
                global->held = cur;
                global->game_over = not spawn(held);
        }

        global->hold_used = true;
}

//==============================================================================
/**
 * @brief Number of rows current piece can fall.
 */
//==============================================================================
static int drop_distance(void)
{
        piece_t *p = &global->cur;
        int d = 0;

        while (fits(p->type, p->rot, p->x, p->y + d + 1)) {
                d++;
        }

        return d;
}

//==============================================================================
/**
 * @brief Drop piece to the bottom and lock it.
 */
//==============================================================================
static void hard_drop(tui_t *tui)
{
        int d = drop_distance();

        global->cur.y += d;
        global->score += 2 * d;

        step_down(tui);
}

//==============================================================================
/**
 * @brief Move piece one row down, lock it and spawn next piece at bottom.
 *
 * @return true if piece moved, false if it was locked.
 */
//==============================================================================
static bool step_down(tui_t *tui)
{
        if (move(0, 1)) {
                return true;
        }

        lock_piece();
        clear_lines(tui);

        global->game_over = not spawn(global->next);
        global->next = next_from_bag();
        global->hold_used = false;

        return false;
}

//==============================================================================
/**
 * @brief Gravity interval of current level.
 */
//==============================================================================
static int gravity_ms(void)
{
        return GRAVITY_MS[global->level];
}

//==============================================================================
/**
 * @brief Reset game state.
 */
//==============================================================================
static void new_game(void)
{
        memset(global->board, NO_PIECE, sizeof(global->board));

        global->bag_left = 0;
        global->held = NO_PIECE;
        global->hold_used = false;
        global->score = 0;
        global->lines = 0;
        global->level = global->start_level;
        global->game_over = false;
        global->next = next_from_bag();

        spawn(next_from_bag());
}

//==============================================================================
/**
 * @brief Draw one cell (2 characters wide) of piece color.
 */
//==============================================================================
static void draw_cell(tui_t *tui, int x, int y, int color, bool ghost)
{
        tui_move(tui, x, y);

        if (ghost) {
                tui_set_attr(tui, TUI_ATTR(color, TUI_BLACK));
                tui_puts(tui, "::");

        } else if (global->blocks_ascii) {
                tui_set_attr(tui, TUI_ATTR(TUI_BRIGHT(color), TUI_BLACK) | TUI_BOLD);
                tui_puts(tui, "[]");

        } else {
                tui_set_attr(tui, TUI_ATTR(TUI_BLACK, color));
                tui_puts(tui, "  ");
        }
}

//==============================================================================
/**
 * @brief Draw small box with piece (next, hold).
 */
//==============================================================================
static void draw_preview(tui_t *tui, int x, int y, const char *title, int type, bool dim)
{
        tui_set_attr(tui, ATTR_FRAME);
        tui_box(tui, x, y, 12, 4, TUI_BOX_SINGLE);
        tui_print_at(tui, x + 1, y, ATTR_LABEL, title);

        if (type == NO_PIECE) {
                return;
        }

        uint16_t mask = SHAPE[type][0];

        /* held piece that cannot be used now is drawn as ghost */
        for (int r = 0; r < 2; r++) {
                for (int c = 0; c < 4; c++) {
                        if (MASK_CELL(mask, r, c)) {
                                draw_cell(tui, x + 2 + c * 2, y + 1 + r, COLOR[type], dim);
                        }
                }
        }
}

//==============================================================================
/**
 * @brief Draw board with current piece and its ghost.
 */
//==============================================================================
static void draw_board(tui_t *tui, int bx, int by, uint32_t flash_rows)
{
        tui_set_attr(tui, ATTR_FRAME);
        tui_box(tui, bx, by, BOX_W, BOX_H, TUI_BOX_DOUBLE);

        for (int y = 0; y < BOARD_H; y++) {
                for (int x = 0; x < BOARD_W; x++) {
                        int sx = bx + 1 + x * 2;
                        int sy = by + 1 + y;
                        int t = global->board[y][x];

                        if (flash_rows & (1UL << y)) {
                                tui_print_at(tui, sx, sy, ATTR_FLASH, "  ");

                        } else if (t != NO_PIECE) {
                                draw_cell(tui, sx, sy, COLOR[t], false);

                        } else {
                                tui_print_at(tui, sx, sy, ATTR_EMPTY, " .");
                        }
                }
        }

        piece_t *p = &global->cur;

        if (p->type == NO_PIECE) {
                return;
        }

        uint16_t mask = SHAPE[p->type][p->rot];
        int gy = p->y + drop_distance();

        for (int pass = global->ghost ? 0 : 1; pass < 2; pass++) {
                int py = (pass == 0) ? gy : p->y;

                for (int r = 0; r < 4; r++) {
                        for (int c = 0; c < 4; c++) {
                                if (MASK_CELL(mask, r, c) and (py + r >= 0)) {
                                        draw_cell(tui, bx + 1 + (p->x + c) * 2, by + 1 + py + r,
                                                  COLOR[p->type], pass == 0);
                                }
                        }
                }
        }
}

//==============================================================================
/**
 * @brief Draw side panel: next, hold, score.
 */
//==============================================================================
static void draw_panel(tui_t *tui, int px, int py)
{
        draw_preview(tui, px, py, "Next", global->next, false);
        draw_preview(tui, px, py + 5, "Hold", global->held, global->hold_used);

        int y = py + 10;

        tui_print_at(tui, px, y++, ATTR_LABEL, "Score");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, y++);
        tui_printf(tui, "%lu", (unsigned long)global->score);

        tui_print_at(tui, px, y++, ATTR_LABEL, "Lines");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, y++);
        tui_printf(tui, "%d", global->lines);

        tui_print_at(tui, px, y++, ATTR_LABEL, "Level");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, y++);
        tui_printf(tui, "%d", global->level);

        tui_print_at(tui, px, y++, ATTR_LABEL, "High score");
        tui_set_attr(tui, ATTR_VALUE);
        tui_move(tui, px + 1, y++);
        tui_printf(tui, "%lu", (unsigned long)global->high_score);
}

//==============================================================================
/**
 * @brief Draw whole screen.
 */
//==============================================================================
static void draw(tui_t *tui, uint32_t flash_rows)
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

        tui_print_at(tui, bx + (BOX_W - 6) / 2, by, ATTR_TITLE, "TETRIS");

        draw_board(tui, bx, by + 1, flash_rows);
        draw_panel(tui, bx + BOX_W + 2, by + 1);

        tui_set_attr(tui, ATTR_HELP);
        tui_fill(tui, 0, rows - 1, cols, 1, ' ');
        tui_move(tui, 1, rows - 1);
        tui_puts(tui, "\xE2\x86\x90\xE2\x86\x92 move \xE2\x86\x91/z rotate \xE2\x86\x93 soft "
                      "Spc drop c hold p pause g ghost b blocks q quit");
}

//==============================================================================
/**
 * @brief Program main function
 */
//==============================================================================
int main(int argc, char *argv[])
{
        global->start_level = 1;

        if (argc > 1) {
                int level = atoi(argv[1]);

                if ((level < 1) or (level > MAX_LEVEL)) {
                        fprintf(stderr, "Usage: %s [start level 1..%d]\n", argv[0], MAX_LEVEL);
                        return EXIT_FAILURE;
                }

                global->start_level = level;
        }

        tui_t *tui = tui_init();
        if (not tui) {
                perror("Terminal initialization error");
                return EXIT_FAILURE;
        }

        srand((unsigned)get_uptime_ms());

        global->ghost = true;

        new_game();

        clock_t next_fall = get_uptime_ms() + gravity_ms();
        bool run = true;

        while (run) {
                if (global->game_over) {
                        draw(tui, 0);
                        tui_refresh(tui);

                        char msg[64];
                        snprintf(msg, sizeof(msg), "Score: %lu\n\nPlay again?", (unsigned long)global->score);

                        if (tui_yesno(tui, "Game over", msg, true)) {
                                new_game();
                                next_fall = get_uptime_ms() + gravity_ms();
                        } else {
                                break;
                        }
                }

                if (global->score > global->high_score) {
                        global->high_score = global->score;
                }

                draw(tui, 0);
                tui_refresh(tui);

                clock_t now = get_uptime_ms();
                int key = TUI_KEY_NONE;

                if (now < next_fall) {
                        key = tui_getkey(tui, (int)(next_fall - now));
                }

                switch (key) {
                case TUI_KEY_NONE:
                        step_down(tui);
                        next_fall = get_uptime_ms() + gravity_ms();
                        break;

                case 'q':
                case 'Q':
                case TUI_KEY_F(10):
                case TUI_KEY_CTRL('X'):
                        run = not tui_yesno(tui, "Tetris", "Quit game?", false);
                        next_fall = get_uptime_ms() + gravity_ms();
                        break;

                case TUI_KEY_CTRL('L'):
                case TUI_KEY_RESIZE:
                        tui_redraw(tui);
                        break;

                case TUI_KEY_LEFT:
                        move(-1, 0);
                        break;

                case TUI_KEY_RIGHT:
                        move(1, 0);
                        break;

                case TUI_KEY_DOWN:
                        if (step_down(tui)) {
                                global->score++;
                        }
                        next_fall = get_uptime_ms() + gravity_ms();
                        break;

                case TUI_KEY_UP:
                case 'x':
                case 'X':
                        rotate(1);
                        break;

                case 'z':
                case 'Z':
                        rotate(-1);
                        break;

                case ' ':
                        hard_drop(tui);
                        next_fall = get_uptime_ms() + gravity_ms();
                        break;

                case 'c':
                case 'C':
                        hold();
                        next_fall = get_uptime_ms() + gravity_ms();
                        break;

                case 'g':
                case 'G':
                        global->ghost = not global->ghost;
                        break;

                case 'b':
                case 'B':
                        global->blocks_ascii = not global->blocks_ascii;
                        break;

                case 'p':
                case 'P':
                        tui_msgbox(tui, "Pause", "Game paused.\nPress Enter to continue.", false);
                        next_fall = get_uptime_ms() + gravity_ms();
                        break;

                default:
                        break;
                }
        }

        tui_deinit(tui);

        printf("Score: %lu, lines: %d, level: %d\n", (unsigned long)global->score, global->lines,
               global->level);

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
