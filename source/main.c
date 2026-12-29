#include <string.h>
#include <stdlib.h>
#include <switch.h>

#define SCREEN_W 1280
#define SCREEN_H 720

static Result start_ir_mode(IrsIrCameraHandle irhandle, IrsImageTransferProcessorFormat fmt, size_t tmem_size) {
    IrsImageTransferProcessorConfig config;
    memset(&config, 0, sizeof(config));
    irsGetDefaultImageTransferProcessorConfig(&config);
    config.format = fmt;
    return irsRunImageTransferProcessor(irhandle, &config, tmem_size);
}

static void clear_canvas(u32* canvas) {
    u32 white = RGBA8_MAXALPHA(255, 255, 255);
    for (u32 i = 0; i < SCREEN_W * SCREEN_H; i++) {
        canvas[i] = white;
    }
}

static void draw_brush(u32* canvas, int cx, int cy, int radius, u32 color) {
    for (int dy = -radius; dy <= radius; dy++) {
        int py = cy + dy;
        if (py < 0 || py >= SCREEN_H) continue;
        for (int dx = -radius; dx <= radius; dx++) {
            if (dx * dx + dy * dy > radius * radius) continue;
            int px = cx + dx;
            if (px < 0 || px >= SCREEN_W) continue;
            canvas[py * SCREEN_W + px] = color;
        }
    }
}

static void draw_line(u32* canvas, int x0, int y0, int x1, int y1, int radius, u32 color) {
    int dx = abs(x1 - x0);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -abs(y1 - y0);
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    while (1) {
        draw_brush(canvas, x0, y0, radius, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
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
            if (px >= 0 && px < SCREEN_W) {
                row[px] = color;
            }
        }
    }

    for (int dy = -size; dy <= size; dy++) {
        int py = cy + dy;
        if (py < 0 || py >= SCREEN_H) continue;
        u32* row = (u32*)((u8*)framebuf + py * stride);
        for (int dx = -thick; dx <= thick; dx++) {
            int px = cx + dx;
            if (px >= 0 && px < SCREEN_W) {
                row[px] = color;
            }
        }
    }
}

int main(int argc, char* argv[])
{
    const size_t tmem_size = 0x13000;
    const size_t frame_buf_size = 320 * 240;

    u8* imgbuf = (u8*)aligned_alloc(0x1000, tmem_size);
    u32* canvas = (u32*)malloc(SCREEN_W * SCREEN_H * sizeof(u32));
    if (!imgbuf || !canvas) {
        if (imgbuf) free(imgbuf);
        if (canvas) free(canvas);
        return 0;
    }
    memset(imgbuf, 0, tmem_size);
    clear_canvas(canvas);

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

    // Неизменённые параметры твоей любимой плавности и чувствительности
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

    // Состояние режима рисования (переключается кнопкой A)
    bool draw_mode = false;
    int prev_draw_x = -1;
    int prev_draw_y = -1;

    NWindow* win = nwindowGetDefault();
    Framebuffer fb;
    if (R_FAILED(framebufferCreate(&fb, win, SCREEN_W, SCREEN_H, PIXEL_FORMAT_RGBA_8888, 2))) {
        if (R_SUCCEEDED(rc_irs)) irsExit();
        free(imgbuf);
        free(canvas);
        return 0;
    }
    framebufferMakeLinear(&fb);

    const u32 border_color = RGBA8_MAXALPHA(50, 50, 50);
    const u32 ink_color    = RGBA8_MAXALPHA(20, 20, 20);

    while (appletMainLoop())
    {
        padUpdate(&pad);
        u64 kDown = padGetButtonsDown(&pad);

        if (kDown & HidNpadButton_Plus)
            break;

        // Кнопка A — включить / выключить режим рисования линии за крестиком
        if (kDown & HidNpadButton_A) {
            draw_mode = !draw_mode;
            prev_draw_x = -1;
            prev_draw_y = -1;
        }

        // Кнопка Y — очистить весь белый лист
        if (kDown & HidNpadButton_Y) {
            clear_canvas(canvas);
            prev_draw_x = -1;
            prev_draw_y = -1;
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

        // Твоя проверенная пружинно-инерционная физика на полных 60 FPS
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

        // Если включён режим рисования (кнопкой A) — оставляем сплошную линию за крестиком
        if (draw_mode) {
            if (prev_draw_x >= 0 && prev_draw_y >= 0) {
                draw_line(canvas, prev_draw_x, prev_draw_y, draw_x, draw_y, 3, ink_color);
            } else {
                draw_brush(canvas, draw_x, draw_y, 3, ink_color);
            }
            prev_draw_x = draw_x;
            prev_draw_y = draw_y;
        } else {
            prev_draw_x = -1;
            prev_draw_y = -1;
        }

        // Отрисовка
        u32 stride = 0;
        u32* framebuf = (u32*)framebufferBegin(&fb, &stride);
        if (framebuf) {
            // 1. Выводим белый холст с рисунком
            for (u32 y = 0; y < SCREEN_H; y++) {
                u32* dst_row = (u32*)((u8*)framebuf + y * stride);
                memcpy(dst_row, canvas + y * SCREEN_W, SCREEN_W * sizeof(u32));
            }

            // 2. Мини-окно камеры в правом верхнем углу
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

            // 3. Крестик-прицел: красный в режиме рисования, зелёный при наведении, серый без руки
            u32 cross_color;
            if (draw_mode) {
                cross_color = RGBA8_MAXALPHA(230, 40, 40);
            } else if (hand_detected) {
                cross_color = RGBA8_MAXALPHA(0, 175, 60);
            } else {
                cross_color = RGBA8_MAXALPHA(160, 160, 160);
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
    free(canvas);
    return 0;
}
