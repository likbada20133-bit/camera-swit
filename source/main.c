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

int main(int argc, char* argv[])
{
    const size_t tmem_size = 0x13000;
    const size_t frame_buf_size = 320 * 240;

    u8* imgbuf = (u8*)aligned_alloc(0x1000, tmem_size);
    u8* near_mask = (u8*)malloc(320 * 240);
    if (!imgbuf || !near_mask) {
        if (imgbuf) free(imgbuf);
        if (near_mask) free(near_mask);
        return 0;
    }
    memset(imgbuf, 0, tmem_size);
    memset(near_mask, 0, 320 * 240);

    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);

    Result rc_irs = irsInitialize();

    IrsIrCameraHandle irhandle = {0};
    IrsImageTransferProcessorState state;
    memset(&state, 0, sizeof(state));

    bool hi_res = true;
    u32 cam_w = 160;
    u32 cam_h = 120;
    u32 scale = 6;
    bool ir_started = false;

    // Сниженный порог (75 из 255), чтобы захватывать и более серые зоны объектов
    int gray_threshold = 75;

    NWindow* win = nwindowGetDefault();
    Framebuffer fb;
    if (R_FAILED(framebufferCreate(&fb, win, SCREEN_W, SCREEN_H, PIXEL_FORMAT_RGBA_8888, 2))) {
        if (R_SUCCEEDED(rc_irs)) irsExit();
        free(imgbuf);
        free(near_mask);
        return 0;
    }
    framebufferMakeLinear(&fb);

    const u32 red_outline = RGBA8_MAXALPHA(255, 35, 35);

    while (appletMainLoop())
    {
        padUpdate(&pad);
        u64 kDown = padGetButtonsDown(&pad);

        if (kDown & HidNpadButton_Plus)
            break;

        // Кнопка X — отсекать серые тени (выделять только более светлые/близкие зоны)
        if (kDown & HidNpadButton_X) {
            gray_threshold += 10;
            if (gray_threshold > 230) gray_threshold = 230;
        }

        // Кнопка Y — захватывать ещё более тёмно-серые участки и дальние края
        if (kDown & HidNpadButton_Y) {
            gray_threshold -= 10;
            if (gray_threshold < 30) gray_threshold = 30;
        }

        if (R_SUCCEEDED(rc_irs) && !ir_started) {
            for (int i = 0; i < 8; i++) {
                HidNpadIdType id = (HidNpadIdType)(HidNpadIdType_No1 + i);
                if (R_SUCCEEDED(irsGetIrCameraHandle(&irhandle, id))) {
                    if (R_SUCCEEDED(start_ir_mode(irhandle, IrsImageTransferProcessorFormat_160x120, tmem_size))) {
                        ir_started = true;
                        break;
                    }
                }
            }
        }



                // Кнопка A — переключение разрешения (160x120 чёткие границы <-> 80x60 быстрый FPS)
        if (ir_started && (kDown & HidNpadButton_A)) {
            irsStopImageProcessor(irhandle);
            ir_started = false;
            hi_res = !hi_res;

            if (hi_res) {
                cam_w = 160; cam_h = 120; scale = 6;
                if (R_SUCCEEDED(start_ir_mode(irhandle, IrsImageTransferProcessorFormat_160x120, tmem_size))) {
                    ir_started = true;
                }
            } else {
                cam_w = 80; cam_h = 60; scale = 12;
                if (R_SUCCEEDED(start_ir_mode(irhandle, IrsImageTransferProcessorFormat_80x60, tmem_size))) {
                    ir_started = true;
                }
            }
            memset(imgbuf, 0, tmem_size);
        }

        bool has_frame = false;
        if (ir_started) {
            if (R_SUCCEEDED(irsGetImageTransferProcessorState(irhandle, imgbuf, frame_buf_size, &state))) {
                has_frame = true;
            }
        }

        if (has_frame) {
            u32 total_pixels = cam_w * cam_h;

            // Помечаем в маске все пиксели ярче gray_threshold (включая серые зоны, без обрезки по пику)
            for (u32 i = 0; i < total_pixels; i++) {
                near_mask[i] = (imgbuf[i] >= (u8)gray_threshold) ? 1 : 0;
            }
        }

        u32 stride = 0;
        u32* framebuf = (u32*)framebufferBegin(&fb, &stride);
        if (framebuf) {
            memset(framebuf, 0, stride * SCREEN_H);

            const u32 offset_x = (SCREEN_W - 960) / 2;

            if (has_frame) {
                for (u32 y = 0; y < cam_h; y++) {
                    const u8* src_row  = imgbuf + y * cam_w;
                    const u8* mask_row = near_mask + y * cam_w;

                    for (u32 x = 0; x < cam_w; x++) {
                        u32 sx = (cam_w - 1) - x;
                        u8 gray = src_row[sx];
                        bool is_edge = false;

                        if (mask_row[sx]) {
                            bool left_out   = (sx == 0) || (mask_row[sx - 1] == 0);
                            bool right_out  = (sx + 1 >= cam_w) || (mask_row[sx + 1] == 0);
                            bool top_out    = (y == 0) || (near_mask[(y - 1) * cam_w + sx] == 0);
                            bool bottom_out = (y + 1 >= cam_h) || (near_mask[(y + 1) * cam_w + sx] == 0);

                            if (left_out || right_out || top_out || bottom_out) {
                                is_edge = true;
                            }
                        }

                        u32 color = is_edge ? red_outline : RGBA8_MAXALPHA(gray, gray, gray);

                        u32 dst_x = offset_x + x * scale;
                        u32 dst_y = y * scale;

                        for (u32 dy = 0; dy < scale && (dst_y + dy) < SCREEN_H; dy++) {
                            u32* dst_row = (u32*)((u8*)framebuf + (dst_y + dy) * stride) + dst_x;
                            for (u32 dx = 0; dx < scale && (dst_x + dx) < SCREEN_W; dx++) {
                                dst_row[dx] = color;
                            }
                        }
                    }
                }
            }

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
    free(near_mask);
    return 0;
}

