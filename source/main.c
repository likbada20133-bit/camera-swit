#include <string.h>
#include <stdlib.h>
static float fast_sqrt(float x) {
    if (x <= 0.0f) return 0.0f;
    float r = x;
    for (int i = 0; i < 8; i++) {
        r = 0.5f * (r + x / r);
    }
    return r;
}

#include <switch.h>

#define SCREEN_W 1280
#define SCREEN_H 720
#define MAX_POINTS 256

typedef struct {
    float x;
    float y;
} Point2D;

static Result start_ir_mode(IrsIrCameraHandle irhandle, IrsImageTransferProcessorFormat fmt, size_t tmem_size) {
    IrsImageTransferProcessorConfig config;
    memset(&config, 0, sizeof(config));
    irsGetDefaultImageTransferProcessorConfig(&config);
    config.format = fmt;
    return irsRunImageTransferProcessor(irhandle, &config, tmem_size);
}

// Формула гибкой дуги (сплайн Катмулла-Рома) через 4 точки P0, P1, P2, P3
static float catmull_rom_1d(float p0, float p1, float p2, float p3, float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return 0.5f * (
        (2.0f * p1) +
        (-p0 + p2) * t +
        (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
        (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3
    );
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

    // Буфер очереди точек траектории для плавного скругления
    Point2D path[MAX_POINTS];
    int path_count = 0;
    int seg_idx = 0;       // Текущий отрезок пути (между seg_idx и seg_idx + 1)
    float seg_t = 0.0f;    // Прогресс внутри текущего отрезка (от 0.0 до 1.0)

    float cur_x = SCREEN_W / 2.0f;
    float cur_y = SCREEN_H / 2.0f;
    float raw_norm_x = 0.5f;
    float raw_norm_y = 0.5f;
    bool hand_detected = false;

    NWindow* win = nwindowGetDefault();
    Framebuffer fb;
    if (R_FAILED(framebufferCreate(&fb, win, SCREEN_W, SCREEN_H, PIXEL_FORMAT_RGBA_8888, 2))) {
        if (R_SUCCEEDED(rc_irs)) irsExit();
        free(imgbuf);
        return 0;
    }
    framebufferMakeLinear(&fb);

    const u32 white_color  = RGBA8_MAXALPHA(255, 255, 255);
    const u32 border_color = RGBA8_MAXALPHA(50, 50, 50);

    while (appletMainLoop())
    {
        padUpdate(&pad);
        u64 kDown = padGetButtonsDown(&pad);

        if (kDown & HidNpadButton_Plus)
            break;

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

                    // Записываем точку в очередь пути только при приходе свежего кадра с камеры
                    if (is_new_frame) {
                        float new_x = (1.0f - raw_norm_x) * (float)(SCREEN_W - 1);
                        float new_y = raw_norm_y * (float)(SCREEN_H - 1);

                        // Если очередь переполнена — сдвигаем старые пройденные точки
                        if (path_count >= MAX_POINTS) {
                            int drop = MAX_POINTS / 2;
                            if (seg_idx >= drop) {
                                memmove(path, path + drop, (path_count - drop) * sizeof(Point2D));
                                path_count -= drop;
                                seg_idx -= drop;
                            } else {
                                path_count = 0;
                                seg_idx = 0;
                                seg_t = 0.0f;
                            }
                        }

                        // Игнорируем микро-дрожание меньше 2 пикселей
                        if (path_count == 0) {
                            path[0].x = cur_x;
                            path[0].y = cur_y;
                            path[1].x = new_x;
                            path[1].y = new_y;
                            path_count = 2;
                            seg_idx = 0;
                            seg_t = 0.0f;
                        } else {
                            float dx = new_x - path[path_count - 1].x;
                            float dy = new_y - path[path_count - 1].y;
                            if (dx * dx + dy * dy > 4.0f) {
                                path[path_count].x = new_x;
                                path[path_count].y = new_y;
                                path_count++;
                            }
                        }
                    }
                } else {
                    hand_detected = false;
                }
            } else {
                hand_detected = false;
            }
        }

        // Плавный и размеренный проезд крестика по дуге на полных 60 FPS экрана
        if (path_count >= 2 && seg_idx < path_count - 1) {
            int i0 = (seg_idx > 0) ? (seg_idx - 1) : 0;
            int i1 = seg_idx;
            int i2 = seg_idx + 1;
            int i3 = (seg_idx + 2 < path_count) ? (seg_idx + 2) : (path_count - 1);

            Point2D p0 = path[i0];
            Point2D p1 = path[i1];
            Point2D p2 = path[i2];
            Point2D p3 = path[i3];

            // Вычисляем длину текущего сегмента, чтобы скорость была равномерной и плавной
            float seg_dx = p2.x - p1.x;
            float seg_dy = p2.y - p1.y;
            float dist = sqrtf(seg_dx * seg_dx + seg_dy * seg_dy);

            // Скорость движения ~7 пикселей за кадр (при 60 FPS это ровный плавный ход)
            float step = (dist > 1.0f) ? (7.0f / dist) : 1.0f;
            if (step > 0.35f) step = 0.35f; // Минимум 3 плавных шага на каждый отрезок

            // Если в очереди накопилось много точек — чуть ускоряемся, чтобы не отставать слишком сильно
            int backlog = (path_count - 1) - seg_idx;
            if (backlog > 4) step *= 1.5f;

            seg_t += step;
            while (seg_t >= 1.0f && seg_idx < path_count - 1) {
                seg_t -= 1.0f;
                seg_idx++;
            }

            if (seg_idx >= path_count - 1) {
                cur_x = path[path_count - 1].x;
                cur_y = path[path_count - 1].y;
                seg_t = 0.0f;
            } else {
                i0 = (seg_idx > 0) ? (seg_idx - 1) : 0;
                i1 = seg_idx;
                i2 = seg_idx + 1;
                i3 = (seg_idx + 2 < path_count) ? (seg_idx + 2) : (path_count - 1);

                cur_x = catmull_rom_1d(path[i0].x, path[i1].x, path[i2].x, path[i3].x, seg_t);
                cur_y = catmull_rom_1d(path[i0].y, path[i1].y, path[i2].y, path[i3].y, seg_t);
            }
        }

        // Отрисовка
        u32 stride = 0;
        u32* framebuf = (u32*)framebufferBegin(&fb, &stride);
        if (framebuf) {
            for (u32 y = 0; y < SCREEN_H; y++) {
                u32* row = (u32*)((u8*)framebuf + y * stride);
                for (u32 x = 0; x < SCREEN_W; x++) {
                    row[x] = white_color;
                }
            }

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

            int draw_x = (int)(cur_x + 0.5f);
            int draw_y = (int)(cur_y + 0.5f);
            u32 cross_color = hand_detected
                ? RGBA8_MAXALPHA(0, 175, 60)
                : RGBA8_MAXALPHA(160, 160, 160);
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
