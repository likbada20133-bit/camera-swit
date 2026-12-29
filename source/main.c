#include <string.h>
#include <stdlib.h>
#include <switch.h>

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
    if (!imgbuf) return 0;
    memset(imgbuf, 0, tmem_size);

    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);

    Result rc_irs = irsInitialize();

    IrsIrCameraHandle irhandle = {0};
    IrsImageTransferProcessorState state;
    memset(&state, 0, sizeof(state));

    // 0: 160x120 (x6 -> 960x720), 1: 80x60 (x12 -> 960x720), 2: 320x240 (x3 -> 960x720)
    int mode = 0;
    u32 cam_w = 160;
    u32 cam_h = 120;
    u32 scale = 6;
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
                    if (R_SUCCEEDED(start_ir_mode(irhandle, IrsImageTransferProcessorFormat_160x120, tmem_size))) {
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
                cam_w = 160; cam_h = 120; scale = 6;
                fmt = IrsImageTransferProcessorFormat_160x120;
            } else if (mode == 1) {
                cam_w = 80; cam_h = 60; scale = 12;
                fmt = IrsImageTransferProcessorFormat_80x60;
            } else {
                cam_w = 320; cam_h = 240; scale = 3;
                fmt = IrsImageTransferProcessorFormat_320x240;
            }

            memset(imgbuf, 0, tmem_size);
            if (R_SUCCEEDED(start_ir_mode(irhandle, fmt, tmem_size))) {
                ir_started = true;
            }
        }

        bool has_frame = false;
        if (ir_started) {
            if (R_SUCCEEDED(irsGetImageTransferProcessorState(irhandle, imgbuf, frame_buf_size, &state))) {
                has_frame = true;
            }
        }

        u32 stride = 0;
        u32* framebuf = (u32*)framebufferBegin(&fb, &stride);
        if (framebuf) {
            memset(framebuf, 0, stride * 720);

            if (has_frame) {
                const u32 offset_x = (1280 - 960) / 2;
                for (u32 y = 0; y < cam_h; y++) {
                    const u8* src_row = imgbuf + y * cam_w;
                    for (u32 x = 0; x < cam_w; x++) {
                        u8 gray = src_row[x];
                        u32 color = RGBA8_MAXALPHA(gray, gray, gray);
                        u32 dst_x = offset_x + x * scale;
                        u32 dst_y = y * scale;

                        for (u32 dy = 0; dy < scale && (dst_y + dy) < 720; dy++) {
                            u32* dst_row = (u32*)((u8*)framebuf + (dst_y + dy) * stride) + dst_x;
                            for (u32 dx = 0; dx < scale && (dst_x + dx) < 1280; dx++) {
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
    return 0;
}
