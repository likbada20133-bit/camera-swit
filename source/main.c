#include <string.h>
#include <stdio.h>
#include <malloc.h>
#include <switch.h>

// Билинейная интерполяция для плавного растягивания картинки без грубых квадратов
static inline u8 sample_bilinear(const u8* src, u32 w, u32 h, float u, float v) {
    if (u < 0.0f) u = 0.0f;
    if (v < 0.0f) v = 0.0f;
    if (u > (float)(w - 1)) u = (float)(w - 1);
    if (v > (float)(h - 1)) v = (float)(h - 1);

    u32 x0 = (u32)u;
    u32 y0 = (u32)v;
    u32 x1 = (x0 + 1 < w) ? (x0 + 1) : x0;
    u32 y1 = (y0 + 1 < h) ? (y0 + 1) : y0;

    float dx = u - (float)x0;
    float dy = v - (float)y0;

    float c00 = (float)src[y0 * w + x0];
    float c10 = (float)src[y0 * w + x1];
    float c01 = (float)src[y1 * w + x0];
    float c11 = (float)src[y1 * w + x1];

    float top = c00 + (c10 - c00) * dx;
    float bot = c01 + (c11 - c01) * dx;
    return (u8)(top + (bot - top) * dy);
}

static void start_ir_mode(IrsIrCameraHandle irhandle, IrsImageTransferProcessorFormat fmt) {
    IrsImageTransferProcessorConfig config;
    irsGetDefaultImageTransferProcessorConfig(&config);
    config.format = fmt;
    irsRunImageTransferProcessor(irhandle, &config, 0x1000);
}

int main(int argc, char* argv[])
{
    Result rc = 0;
    const size_t bufsize = 320 * 240;
    u8* imgbuf = (u8*)memalign(0x1000, bufsize);
    if (imgbuf) memset(imgbuf, 0, bufsize);

    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);

    irsInitialize();

    IrsIrCameraHandle irhandle = {0};
    IrsImageTransferProcessorState state = {0};

    // Режимы: 0 = 160x120 (быстрый ~24+ FPS), 1 = 80x60 (максимальный FPS), 2 = 320x240 (чёткий)
    int mode = 0;
    u32 cam_w = 160;
    u32 cam_h = 120;
    bool ir_started = false;

    NWindow* win = nwindowGetDefault();
    Framebuffer fb;
    framebufferCreate(&fb, win, 1280, 720, PIXEL_FORMAT_RGBA_8888, 2);
    framebufferMakeLinear(&fb);

    while (appletMainLoop())
    {
        padUpdate(&pad);
        u64 kDown = padGetButtonsDown(&pad);

        if (kDown & HidNpadButton_Plus)
            break;

        // Поиск правого Joy-Con, если ещё не подключён
        if (!ir_started) {
            for (int i = 0; i < 8; i++) {
                HidNpadIdType id = (HidNpadIdType)(HidNpadIdType_No1 + i);
                rc = irsGetIrCameraHandle(&irhandle, id);
                if (R_SUCCEEDED(rc)) {
                    start_ir_mode(irhandle, IrsImageTransferProcessorFormat_160x120);
                    ir_started = true;
                    break;
                }
            }
        }

        // Переключение режимов по кнопке A
        if (ir_started && (kDown & HidNpadButton_A)) {
            irsStopImageTransferProcessor(irhandle);
            mode = (mode + 1) % 3;
            if (mode == 0) {
                cam_w = 160; cam_h = 120;
                start_ir_mode(irhandle, IrsImageTransferProcessorFormat_160x120);
            } else if (mode == 1) {
                cam_w = 80; cam_h = 60;
                start_ir_mode(irhandle, IrsImageTransferProcessorFormat_80x60);
            } else {
                cam_w = 320; cam_h = 240;
                start_ir_mode(irhandle, IrsImageTransferProcessorFormat_320x240);
            }
            if (imgbuf) memset(imgbuf, 0, bufsize);
        }

        if (ir_started && imgbuf) {
            irsGetImageTransferProcessorState(irhandle, imgbuf, bufsize, &state);
        }

        u32 stride = 0;
        u32* framebuf = (u32*)framebufferBegin(&fb, &stride);
        if (framebuf) {
            memset(framebuf, 0, stride * 720);

            if (ir_started && imgbuf) {
                // Вывод в формате 4:3 на всю высоту экрана (960x720 по центру, отступ 160px слева)
                const u32 out_w = 960;
                const u32 out_h = 720;
                const u32 offset_x = (1280 - out_w) / 2;

                for (u32 y = 0; y < out_h; y++) {
                    u32* row = (u32*)((u8*)framebuf + y * stride);
                    float v = ((float)y / (float)(out_h - 1)) * (float)(cam_h - 1);
                    for (u32 x = 0; x < out_w; x++) {
                        float u = ((float)x / (float)(out_w - 1)) * (float)(cam_w - 1);
                        u8 gray = sample_bilinear(imgbuf, cam_w, cam_h, u, v);
                        row[offset_x + x] = RGBA8_MAXALPHA(gray, gray, gray);
                    }
                }
            }
            framebufferEnd(&fb);
        }
    }

    if (ir_started) {
        irsStopImageTransferProcessor(irhandle);
    }
    irsExit();
    framebufferClose(&fb);
    if (imgbuf) free(imgbuf);
    return 0;
}
