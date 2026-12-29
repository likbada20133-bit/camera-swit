#include <string.h>
#include <stdio.h>
#include <malloc.h>
#include <switch.h>

static inline u8 sample_bilinear(const u8* src, u32 w, u32 h, float u, float v) {
    if (!src || w == 0 || h == 0) return 0;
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

static Result start_ir_mode(IrsIrCameraHandle irhandle, IrsImageTransferProcessorFormat fmt) {
    IrsImageTransferProcessorConfig config;
    memset(&config, 0, sizeof(config));
    irsGetDefaultImageTransferProcessorConfig(&config);
    config.format = fmt;
    return irsRunImageTransferProcessor(irhandle, &config, 0x1000);
}

int main(int argc, char* argv[])
{
    const size_t bufsize = 320 * 240;
    u8* imgbuf = (u8*)memalign(0x1000, bufsize);
    if (!imgbuf) return 0;
    memset(imgbuf, 0, bufsize);

    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);

    Result rc_irs = irsInitialize();

    IrsIrCameraHandle irhandle = {0};
    IrsImageTransferProcessorState state;
    memset(&state, 0, sizeof(state));

    int mode = 0; // 0: 160x120, 1: 80x60, 2: 320x240
    u32 cam_w = 160;
    u32 cam_h = 120;
    bool ir_started = false;

    NWindow* win = nwindowGetDefault();
    Framebuffer fb;
    if (R_FAILED(framebufferCreate(&fb, win, 1280, 720, PIXEL_FORMAT_RGBA_8888, 2))) {
        if (R_SUCCEEDED(rc_irs)) irsExit();
        free(imgbuf);
        return 0;
    }
    framebufferMakeLinear(&fb);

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
                    if (R_SUCCEEDED(start_ir_mode(irhandle, IrsImageTransferProcessorFormat_160x120))) {
                        ir_started = true;
                        break;
                    }
                }
            }
        }

        if (ir_started && (kDown & HidNpadButton_A)) {
            irsStopImageProcessor(irhandle);
            ir_started = false;
            mode = (mode + 1) % 3;
            IrsImageTransferProcessorFormat fmt = IrsImageTransferProcessorFormat_160x120;
            if (mode == 0) {
                cam_w = 160; cam_h = 120;
                fmt = IrsImageTransferProcessorFormat_160x120;
            } else if (mode == 1) {
                cam_w = 80; cam_h = 60;
                fmt = IrsImageTransferProcessorFormat_80x60;
            } else {
                cam_w = 320; cam_h = 240;
                fmt = IrsImageTransferProcessorFormat_320x240;
            }
            memset(imgbuf, 0, bufsize);
            if (R_SUCCEEDED(start_ir_mode(irhandle, fmt))) {
                ir_started = true;
            }
        }

        bool has_frame = false;
        if (ir_started) {
            if (R_SUCCEEDED(irsGetImageTransferProcessorState(irhandle, imgbuf, bufsize, &state))) {
                has_frame = true;
            }
        }

        u32 stride = 0;
        u32* framebuf = (u32*)framebufferBegin(&fb, &stride);
        if (framebuf && stride >= 1280 * 4) {
            memset(framebuf, 0, stride * 720);

            if (has_frame) {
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
        } else if (framebuf) {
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
