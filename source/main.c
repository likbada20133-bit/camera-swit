#include <string.h>
#include <stdlib.h>
#include <switch.h>

#define SCREEN_W 1280
#define SCREEN_H 720

#define BOARD_SIZE 720
#define BOARD_X ((SCREEN_W - BOARD_SIZE) / 2)
#define BOARD_Y 0
#define CELL_SIZE (BOARD_SIZE / 8)

enum {
    PIECE_NONE = 0,
    PIECE_PAWN = 1,
    PIECE_ROOK = 2,
    PIECE_KNIGHT = 3,
    PIECE_BISHOP = 4,
    PIECE_QUEEN = 5,
    PIECE_KING = 6
};

// Пиксельные силуэты 16x16 для всех 6 шахматных фигур (1 = тело фигуры)
static const u16 SPRITES[7][16] = {
    {0}, // NONE
    { // PAWN (Пешка)
        0x0000, 0x0000, 0x03C0, 0x07E0, 0x07E0, 0x03C0, 0x07E0, 0x03C0,
        0x03C0, 0x07E0, 0x07E0, 0x0FF0, 0x1FF8, 0x3FFC, 0x3FFC, 0x0000
    },
    { // ROOK (Ладья)
        0x0000, 0x1998, 0x1998, 0x1FF8, 0x1FF8, 0x0FF0, 0x07E0, 0x07E0,
        0x07E0, 0x07E0, 0x0FF0, 0x1FF8, 0x3FFC, 0x3FFC, 0x0000, 0x0000
    },
    { // KNIGHT (Конь)
        0x0000, 0x0380, 0x07C0, 0x0FE0, 0x1FF0, 0x3FF8, 0x3DF8, 0x38F8,
        0x03F0, 0x07E0, 0x0FC0, 0x1FF0, 0x3FF8, 0x3FF8, 0x0000, 0x0000
    },
    { // BISHOP (Слон)
        0x0000, 0x0180, 0x03C0, 0x07E0, 0x0760, 0x06E0, 0x07E0, 0x03C0,
        0x07E0, 0x07E0, 0x0FF0, 0x1FF8, 0x3FFC, 0x3FFC, 0x0000, 0x0000
    },
    { // QUEEN (Ферзь)
        0x0000, 0x0180, 0x25A4, 0x3FFC, 0x1FF8, 0x0FF0, 0x07E0, 0x07E0,
        0x07E0, 0x0FF0, 0x0FF0, 0x1FF8, 0x3FFC, 0x3FFC, 0x0000, 0x0000
    },
    { // KING (Король)
        0x0180, 0x07E0, 0x0180, 0x0FF0, 0x1FF8, 0x1FF8, 0x0FF0, 0x07E0,
        0x07E0, 0x07E0, 0x0FF0, 0x1FF8, 0x3FFC, 0x3FFC, 0x0000, 0x0000
    }
};

static Result start_ir_mode(IrsIrCameraHandle irhandle, IrsImageTransferProcessorFormat fmt, size_t tmem_size) {
    IrsImageTransferProcessorConfig config;
    memset(&config, 0, sizeof(config));
    irsGetDefaultImageTransferProcessorConfig(&config);
    config.format = fmt;
    return irsRunImageTransferProcessor(irhandle, &config, tmem_size);
}

static void init_chess_board(int board[8][8]) {
    const int back_rank[8] = {
        PIECE_ROOK, PIECE_KNIGHT, PIECE_BISHOP, PIECE_QUEEN,
        PIECE_KING, PIECE_BISHOP, PIECE_KNIGHT, PIECE_ROOK
    };
    memset(board, 0, sizeof(int) * 64);
    for (int c = 0; c < 8; c++) {
        board[0][c] = -back_rank[c]; // Чёрные сверху
        board[1][c] = -PIECE_PAWN;
        board[6][c] =  PIECE_PAWN;   // Белые снизу
        board[7][c] =  back_rank[c];
    }
}

static bool is_sprite_pixel(int ptype, int x, int y) {
    if (ptype <= 0 || ptype > 6 || x < 0 || x >= 16 || y < 0 || y >= 16) return false;
    return (SPRITES[ptype][y] & (1 << (15 - x))) != 0;
}

static void draw_piece(u32* framebuf, u32 stride, int cell_x, int cell_y, int piece) {
    if (piece == 0) return;
    bool is_white = (piece > 0);
    int ptype = is_white ? piece : -piece;

    u32 fill_col = is_white ? RGBA8_MAXALPHA(250, 250, 245) : RGBA8_MAXALPHA(30, 32, 38);
    u32 edge_col = is_white ? RGBA8_MAXALPHA(25, 25, 30)    : RGBA8_MAXALPHA(235, 235, 240);

    const int scale = 4;
    int start_x = cell_x + (CELL_SIZE - 16 * scale) / 2;
    int start_y = cell_y + (CELL_SIZE - 16 * scale) / 2;

    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            bool inside = is_sprite_pixel(ptype, x, y);
            bool outline = false;
            if (!inside) {
                if (is_sprite_pixel(ptype, x - 1, y) || is_sprite_pixel(ptype, x + 1, y) ||
                    is_sprite_pixel(ptype, x, y - 1) || is_sprite_pixel(ptype, x, y + 1)) {
                    outline = true;
                }
            }
            if (!inside && !outline) continue;

            u32 col = inside ? fill_col : edge_col;
            for (int dy = 0; dy < scale; dy++) {
                int py = start_y + y * scale + dy;
                if (py < 0 || py >= SCREEN_H) continue;
                u32* row = (u32*)((u8*)framebuf + py * stride);
                for (int dx = 0; dx < scale; dx++) {
                    int px = start_x + x * scale + dx;
                    if (px >= 0 && px < SCREEN_W) {
                        row[px] = col;
                    }
                }
            }
        }
    }
}

static void draw_crosshair(u32* framebuf, u32 stride, int cx, int cy, u32 color) {
    const int size = 18;
    const int thick = 2;

    for (int dy = -thick; dy <= thick; dy++) {
        int py = cy + dy;
        if (py < 0 || py >= SCREEN_H) continue;
        u32* row = (u32*)((u8*)framebuf + py * stride);
        for (int dx = -size; dx <= size; dx++) {
            int px = cx + dx;
            if (px >= 0 && px < SCREEN_W) row[px] = color;
        }
    }
    for (int dy = -size; dy <= size; dy++) {
        int py = cy + dy;
        if (py < 0 || py >= SCREEN_H) continue;
        u32* row = (u32*)((u8*)framebuf + py * stride);
        for (int dx = -thick; dx <= thick; dx++) {
            int px = cx + dx;
            if (px >= 0 && px < SCREEN_W) row[px] = color;
        }
    }
}


// Проверка базовой геометрии хода фигуры без учёта шаха
static bool can_pseudo_move(const int board[8][8], int r0, int c0, int r1, int c1) {
    if (r0 == r1 && c0 == c1) return false;
    int p = board[r0][c0];
    int target = board[r1][c1];
    if (p == 0) return false;
    if ((p > 0 && target > 0) || (p < 0 && target < 0)) return false;

    int side = (p > 0) ? 1 : -1;
    int type = p * side;
    int dr = r1 - r0;
    int dc = c1 - c0;
    int adr = (dr < 0) ? -dr : dr;
    int adc = (dc < 0) ? -dc : dc;

    if (type == PIECE_PAWN) {
        int dir = -side; // Белые идут вверх (-1), чёрные вниз (+1)
        int start_row = (side == 1) ? 6 : 1;
        if (dc == 0 && target == 0) {
            if (dr == dir) return true;
            if (r0 == start_row && dr == 2 * dir && board[r0 + dir][c0] == 0) return true;
        }
        if (adc == 1 && dr == dir && target != 0) return true;
        return false;
    }

    if (type == PIECE_KNIGHT) {
        return (adr == 2 && adc == 1) || (adr == 1 && adc == 2);
    }

    if (type == PIECE_KING) {
        return adr <= 1 && adc <= 1;
    }

    if (type == PIECE_ROOK || type == PIECE_BISHOP || type == PIECE_QUEEN) {
        if (type == PIECE_ROOK && dr != 0 && dc != 0) return false;
        if (type == PIECE_BISHOP && adr != adc) return false;
        if (type == PIECE_QUEEN && dr != 0 && dc != 0 && adr != adc) return false;

        int step_r = (dr == 0) ? 0 : ((dr > 0) ? 1 : -1);
        int step_c = (dc == 0) ? 0 : ((dc > 0) ? 1 : -1);
        int cr = r0 + step_r;
        int cc = c0 + step_c;
        while (cr != r1 || cc != c1) {
            if (board[cr][cc] != 0) return false;
            cr += step_r;
            cc += step_c;
        }
        return true;
    }
    return false;
}

static bool is_king_in_check(const int board[8][8], int side) {
    int kr = -1, kc = -1;
    int king_val = side * PIECE_KING;
    for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 8; c++) {
            if (board[r][c] == king_val) {
                kr = r; kc = c;
                break;
            }
        }
    }
    if (kr < 0) return false;

    for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 8; c++) {
            int p = board[r][c];
            if ((side == 1 && p < 0) || (side == -1 && p > 0)) {
                if (can_pseudo_move(board, r, c, kr, kc)) return true;
            }
        }
    }
    return false;
}

// Полная проверка легальности хода (не подставляет ли ход своего короля под шах)
static bool is_legal_move(const int board[8][8], int r0, int c0, int r1, int c1) {
    int p = board[r0][c0];
    if (p == 0) return false;
    int side = (p > 0) ? 1 : -1;
    if (!can_pseudo_move(board, r0, c0, r1, c1)) return false;

    int temp[8][8];
    memcpy(temp, board, sizeof(temp));
    temp[r1][c1] = temp[r0][c0];
    temp[r0][c0] = 0;

    return !is_king_in_check(temp, side);
}

static void compute_valid_moves(const int board[8][8], int r0, int c0, bool valid[8][8]) {
    memset(valid, 0, sizeof(bool) * 64);
    for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 8; c++) {
            if (is_legal_move(board, r0, c0, r, c)) {
                valid[r][c] = true;
            }
        }
    }
}


int main(int argc, char* argv[])
{
    const size_t tmem_size = 0x13000;
    const size_t frame_buf_size = 320 * 240;

    u8* imgbuf = (u8*)aligned_alloc(0x1000, tmem_size);
    if (!imgbuf) return 0;
    memset(imgbuf, 0, tmem_size);

    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);

    Result rc_irs = irsInitialize();

    IrsIrCameraHandle irhandle = {0};
    IrsImageTransferProcessorState state;
    memset(&state, 0, sizeof(state));

    bool fast_mode = true;
    u32 cam_w = 80;
    u32 cam_h = 60;
    bool ir_started = false;
    u64 last_sampling_num = 0;

    // Неизменённая идеальная чувствительность и мягкая физика крестика
    float cur_x = SCREEN_W / 2.0f;
    float cur_y = SCREEN_H / 2.0f;
    float vel_x = 0.0f;
    float vel_y = 0.0f;
    float target_x = SCREEN_W / 2.0f;
    float target_y = SCREEN_H / 2.0f;
    float filtered_x = SCREEN_W / 2.0f;
    float filtered_y = SCREEN_H / 2.0f;
    bool has_filtered = false;

    float raw_norm_x = 0.5f;
    float raw_norm_y = 0.5f;
    bool hand_detected = false;

    // Состояние шахматной партии
    int board[8][8];
    bool valid_moves[8][8];
    init_chess_board(board);
    memset(valid_moves, 0, sizeof(valid_moves));

    int turn = 1; // 1 = ход белых, -1 = ход чёрных
    int sel_r = -1, sel_c = -1;

    NWindow* win = nwindowGetDefault();
    Framebuffer fb;
    if (R_FAILED(framebufferCreate(&fb, win, SCREEN_W, SCREEN_H, PIXEL_FORMAT_RGBA_8888, 2))) {
        if (R_SUCCEEDED(rc_irs)) irsExit();
        free(imgbuf);
        return 0;
    }
    framebufferMakeLinear(&fb);

    const u32 bg_color     = RGBA8_MAXALPHA(28, 30, 36);
    const u32 light_sq     = RGBA8_MAXALPHA(232, 214, 182);
    const u32 dark_sq      = RGBA8_MAXALPHA(168, 121, 82);
    const u32 sel_sq       = RGBA8_MAXALPHA(245, 215, 70);
    const u32 hover_sq     = RGBA8_MAXALPHA(120, 195, 245);
    const u32 dot_move_col = RGBA8_MAXALPHA(45, 195, 85);
    const u32 border_color = RGBA8_MAXALPHA(90, 95, 110);

    while (appletMainLoop())
    {
        padUpdate(&pad);
        u64 kDown = padGetButtonsDown(&pad);

        if (kDown & HidNpadButton_Plus)
            break;

        // Новая партия по кнопке Y
        if (kDown & HidNpadButton_Y) {
            init_chess_board(board);
            memset(valid_moves, 0, sizeof(valid_moves));
            turn = 1;
            sel_r = -1;
            sel_c = -1;
        }

        // Отмена выбора фигуры по кнопке B
        if (kDown & HidNpadButton_B) {
            sel_r = -1;
            sel_c = -1;
            memset(valid_moves, 0, sizeof(valid_moves));
        }

        if (R_SUCCEEDED(rc_irs) && !ir_started) {
            for (int i = 0; i < 8; i++) {
                HidNpadIdType id = (HidNpadIdType)(HidNpadIdType_No1 + i);
                if (R_SUCCEEDED(irsGetIrCameraHandle(&irhandle, id))) {
                    if (R_SUCCEEDED(start_ir_mode(irhandle, IrsImageTransferProcessorFormat_80x60, tmem_size))) {
                        ir_started = true;
                        break;
                    }
                }
            }
        }

        if (ir_started && (kDown & HidNpadButton_X)) {
            irsStopImageProcessor(irhandle);
            ir_started = false;
            fast_mode = !fast_mode;
            cam_w = fast_mode ? 80 : 160;
            cam_h = fast_mode ? 60 : 120;
            memset(imgbuf, 0, tmem_size);
            IrsImageTransferProcessorFormat fmt = fast_mode
                ? IrsImageTransferProcessorFormat_80x60
                : IrsImageTransferProcessorFormat_160x120;
            if (R_SUCCEEDED(start_ir_mode(irhandle, fmt, tmem_size))) {
                ir_started = true;
            }
        }

        bool has_frame = false;
        bool is_new_frame = false;
        if (ir_started) {
            if (R_SUCCEEDED(irsGetImageTransferProcessorState(irhandle, imgbuf, frame_buf_size, &state))) {
                has_frame = true;
                if (state.sampling_number != last_sampling_num) {
                    is_new_frame = true;
                    last_sampling_num = state.sampling_number;
                }
            }
        }

        if (has_frame) {
            u8 max_val = 0;
            u32 peak_x = 0, peak_y = 0;

            for (u32 y = 0; y < cam_h; y++) {
                const u8* row = imgbuf + y * cam_w;
                for (u32 x = 0; x < cam_w; x++) {
                    if (row[x] > max_val) {
                        max_val = row[x];
                        peak_x = x;
                        peak_y = y;
                    }
                }
            }

            if (max_val > 155) {
                u8 threshold = (max_val > 35) ? (max_val - 35) : 135;
                int search_r = fast_mode ? 18 : 36;

                int x0 = (int)peak_x - search_r;
                int x1 = (int)peak_x + search_r;
                int y0 = (int)peak_y - search_r;
                int y1 = (int)peak_y + search_r;

                if (x0 < 0) x0 = 0;
                if (y0 < 0) y0 = 0;
                if (x1 >= (int)cam_w) x1 = (int)cam_w - 1;
                if (y1 >= (int)cam_h) y1 = (int)cam_h - 1;

                u64 sum_x = 0, sum_y = 0, sum_w = 0;
                u32 cluster_pixels = 0;

                for (int y = y0; y <= y1; y++) {
                    const u8* row = imgbuf + y * cam_w;
                    for (int x = x0; x <= x1; x++) {
                        if (row[x] >= threshold) {
                            u32 weight = (u32)(row[x] - threshold + 1);
                            sum_x += (u64)x * weight;
                            sum_y += (u64)y * weight;
                            sum_w += weight;
                            cluster_pixels++;
                        }
                    }
                }

                if (sum_w > 0 && cluster_pixels >= 4) {
                    hand_detected = true;
                    raw_norm_x = (float)sum_x / ((float)sum_w * (float)(cam_w - 1));
                    raw_norm_y = (float)sum_y / ((float)sum_w * (float)(cam_h - 1));

                    if (is_new_frame) {
                        float raw_screen_x = (1.0f - raw_norm_x) * (float)(SCREEN_W - 1);
                        float raw_screen_y = raw_norm_y * (float)(SCREEN_H - 1);

                        if (!has_filtered) {
                            filtered_x = raw_screen_x;
                            filtered_y = raw_screen_y;
                            has_filtered = true;
                        } else {
                            filtered_x = filtered_x * 0.55f + raw_screen_x * 0.45f;
                            filtered_y = filtered_y * 0.55f + raw_screen_y * 0.45f;
                        }

                        float dx = filtered_x - target_x;
                        float dy = filtered_y - target_y;
                        if (dx * dx + dy * dy > 196.0f) {
                            target_x = filtered_x;
                            target_y = filtered_y;
                        }
                    }
                } else {
                    hand_detected = false;
                }
            } else {
                hand_detected = false;
            }
        }

        const float stiffness = 0.08f;
        const float damping   = 0.56f;

        float ax = (target_x - cur_x) * stiffness;
        float ay = (target_y - cur_y) * stiffness;

        vel_x = (vel_x + ax) * damping;
        vel_y = (vel_y + ay) * damping;

        cur_x += vel_x;
        cur_y += vel_y;

        int draw_x = (int)(cur_x + 0.5f);
        int draw_y = (int)(cur_y + 0.5f);

        // Определяем клетку доски под крестиком
        int hover_c = -1, hover_r = -1;
        if (draw_x >= BOARD_X && draw_x < BOARD_X + BOARD_SIZE &&
            draw_y >= BOARD_Y && draw_y < BOARD_Y + BOARD_SIZE) {
            hover_c = (draw_x - BOARD_X) / CELL_SIZE;
            hover_r = (draw_y - BOARD_Y) / CELL_SIZE;
        }

        // Нажатие A — выбрать свою фигуру или поставить её на допустимую клетку
        if ((kDown & HidNpadButton_A) && hover_r >= 0 && hover_c >= 0) {
            int clicked_piece = board[hover_r][hover_c];
            bool is_own_piece = (turn == 1 && clicked_piece > 0) || (turn == -1 && clicked_piece < 0);

            if (sel_r >= 0 && valid_moves[hover_r][hover_c]) {
                // Делаем ход
                int moving = board[sel_r][sel_c];
                board[hover_r][hover_c] = moving;
                board[sel_r][sel_c] = 0;

                // Авто-превращение пешки в ферзя на последней горизонтали
                if (moving == PIECE_PAWN && hover_r == 0) board[hover_r][hover_c] = PIECE_QUEEN;
                if (moving == -PIECE_PAWN && hover_r == 7) board[hover_r][hover_c] = -PIECE_QUEEN;

                turn = -turn;
                sel_r = -1;
                sel_c = -1;
                memset(valid_moves, 0, sizeof(valid_moves));
            } else if (is_own_piece) {
                sel_r = hover_r;
                sel_c = hover_c;
                compute_valid_moves(board, sel_r, sel_c, valid_moves);
            } else {
                sel_r = -1;
                sel_c = -1;
                memset(valid_moves, 0, sizeof(valid_moves));
            }
        }

        bool in_check = is_king_in_check(board, turn);

        // Отрисовка
        u32 stride = 0;
        u32* framebuf = (u32*)framebufferBegin(&fb, &stride);
        if (framebuf) {
            // 1. Тёмный фон по бокам
            for (u32 y = 0; y < SCREEN_H; y++) {
                u32* row = (u32*)((u8*)framebuf + y * stride);
                for (u32 x = 0; x < SCREEN_W; x++) {
                    row[x] = bg_color;
                }
            }

            // 2. Индикатор хода слева (квадрат цвета игрока; красная рамка = ШАХ!)
            u32 turn_col = (turn == 1) ? RGBA8_MAXALPHA(245, 245, 240) : RGBA8_MAXALPHA(25, 25, 30);
            u32 turn_rim = in_check    ? RGBA8_MAXALPHA(240, 45, 45)   : RGBA8_MAXALPHA(130, 135, 150);
            for (int y = 40; y < 140; y++) {
                u32* row = (u32*)((u8*)framebuf + y * stride);
                for (int x = 80; x < 180; x++) {
                    bool is_border = (y < 46 || y >= 134 || x < 86 || x >= 174);
                    row[x] = is_border ? turn_rim : turn_col;
                }
            }

            // 3. Шахматная доска 8x8 и фигуры
            for (int r = 0; r < 8; r++) {
                for (int c = 0; c < 8; c++) {
                    int cx = BOARD_X + c * CELL_SIZE;
                    int cy = BOARD_Y + r * CELL_SIZE;

                    u32 sq_col = ((r + c) % 2 == 0) ? light_sq : dark_sq;
                    if (r == sel_r && c == sel_c) {
                        sq_col = sel_sq;
                    } else if (r == hover_r && c == hover_c) {
                        sq_col = hover_sq;
                    }

                    for (int dy = 0; dy < CELL_SIZE; dy++) {
                        u32* row = (u32*)((u8*)framebuf + (cy + dy) * stride);
                        for (int dx = 0; dx < CELL_SIZE; dx++) {
                            row[cx + dx] = sq_col;
                        }
                    }

                    draw_piece(framebuf, stride, cx, cy, board[r][c]);

                    // Зелёная точка на доступных для хода клетках
                    if (valid_moves[r][c]) {
                        int mid_x = cx + CELL_SIZE / 2;
                        int mid_y = cy + CELL_SIZE / 2;
                        for (int dy = -10; dy <= 10; dy++) {
                            u32* row = (u32*)((u8*)framebuf + (mid_y + dy) * stride);
                            for (int dx = -10; dx <= 10; dx++) {
                                if (dx * dx + dy * dy <= 100) {
                                    row[mid_x + dx] = dot_move_col;
                                }
                            }
                        }
                    }
                }
            }

            // 4. Мини-окно ИК-камеры в правом верхнем углу
            const u32 pip_w = 240;
            const u32 pip_h = 180;
            const u32 pip_x = SCREEN_W - pip_w - 20;
            const u32 pip_y = 20;

            for (u32 y = pip_y - 3; y < pip_y + pip_h + 3; y++) {
                u32* row = (u32*)((u8*)framebuf + y * stride);
                for (u32 x = pip_x - 3; x < pip_x + pip_w + 3; x++) {
                    row[x] = border_color;
                }
            }

            if (has_frame) {
                u32 scale_x = pip_w / cam_w;
                u32 scale_y = pip_h / cam_h;
                for (u32 y = 0; y < cam_h; y++) {
                    const u8* src_row = imgbuf + y * cam_w;
                    for (u32 x = 0; x < cam_w; x++) {
                        u8 gray = src_row[(cam_w - 1) - x];
                        u32 color = RGBA8_MAXALPHA(gray, gray, gray);
                        for (u32 dy = 0; dy < scale_y; dy++) {
                            u32* dst_row = (u32*)((u8*)framebuf + (pip_y + y * scale_y + dy) * stride);
                            for (u32 dx = 0; dx < scale_x; dx++) {
                                dst_row[pip_x + x * scale_x + dx] = color;
                            }
                        }
                    }
                }

                if (hand_detected) {
                    int dot_x = (int)(pip_x + (1.0f - raw_norm_x) * (pip_w - 1));
                    int dot_y = (int)(pip_y + raw_norm_y * (pip_h - 1));
                    for (int dy = -3; dy <= 3; dy++) {
                        int py = dot_y + dy;
                        if (py < (int)pip_y || py >= (int)(pip_y + pip_h)) continue;
                        u32* row = (u32*)((u8*)framebuf + py * stride);
                        for (int dx = -3; dx <= 3; dx++) {
                            int px = dot_x + dx;
                            if (px >= (int)pip_x && px < (int)(pip_x + pip_w)) {
                                row[px] = RGBA8_MAXALPHA(0, 230, 60);
                            }
                        }
                    }
                }
            }

            // 5. Воздушный крестик-прицел (жёлтый, когда фигура взята в руку)
            u32 cross_color;
            if (sel_r >= 0) {
                cross_color = RGBA8_MAXALPHA(255, 220, 40);
            } else if (hand_detected) {
                cross_color = RGBA8_MAXALPHA(0, 220, 80);
            } else {
                cross_color = RGBA8_MAXALPHA(180, 180, 180);
            }
            draw_crosshair(framebuf, stride, draw_x, draw_y, cross_color);

            framebufferEnd(&fb);
        }
    }

    if (ir_started) {
        irsStopImageProcessor(irhandle);
    }
    if (R_SUCCEEDED(rc_irs)) {
        irsExit();
    }
    framebufferClose(&fb);
    free(imgbuf);
    return 0;
}
