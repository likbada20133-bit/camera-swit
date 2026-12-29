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

    // Инициализируем вибромоторы для всех возможных слотов контроллеров
    HidVibrationDeviceHandle vibration_devices[8][2];
    memset(vibration_devices, 0, sizeof(vibration_devices));
    for (int i = 0; i < 8; i++) {
        HidNpadIdType id = (HidNpadIdType)(HidNpadIdType_No1 + i);
        hidInitializeVibrationDevices(vibration_devices[i], 2, id, HidNpadStyleTag_NpadJoyDual | HidNpadStyleTag_NpadJoyRight);
    }

    HidVibrationValue vib_stop = {0};
    HidVibrationValue vib_active = {0};
    vib_active.freq_low  = 160.0f;
    vib_active.freq_high = 320.0f;

    Result rc_irs = irsInitialize();

    IrsIrCameraHandle irhandle = {0};
    IrsImageTransferProcessorState state;
    memset(&state, 0, sizeof(state));

    int active_slot = -1;
    int mode = 0; // 0: 160x120 (x6 -> 960x720), 1: 80x60 (x12 -> 960x720), 2: 320x240 (x3 -> 960x720)
    u32 cam_w = 160;
    u32 cam_h = 120;
    u32 scale = 6;
    bool ir_started = false;
    bool vib_enabled = true;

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

        // Включение/выключение вибрации кнопкой B
        if (kDown & HidNpadButton_B) {
            vib_enabled = !vib_enabled;
            if (!vib_enabled && active_slot >= 0) {
                HidVibrationValue stop_pair[2] = {vib_stop, vib_stop};
                hidSendVibrationValues(vibration_devices[active_slot], stop_pair, 2);
            }
        }

        if (R_SUCCEEDED(rc_irs) && !ir_started) {
            for (int i = 0; i < 8; i++) {
                HidNpadIdType id = (HidNpadIdType)(HidNpadIdType_No1 + i);
                if (R_SUCCEEDED(irsGetIrCameraHandle(&irhandle, id))) {
                    if (R_SUCCEEDED(start_ir_mode(irhandle, IrsImageTransferProcessorFormat_160x120, tmem_size))) {
                        ir_started = true;
                        active_slot = i;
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

        // Расчёт приближения объекта по средней яркости центральной зоны кадра
        bool object_near = false;
        if (has_frame && active_slot >= 0) {
            u64 sum = 0;
            u32 count = 0;
            u32 x_start = cam_w / 4;
            u32 x_end   = (cam_w * 3) / 4;
            u32 y_start = cam_h / 4;
            u32 y_end   = (cam_h * 3) / 4;

            for (u32 y = y_start; y < y_end; y++) {
                const u8* row = imgbuf + y * cam_w;
                for (u32 x = x_start; x < x_end; x++) {
                    sum += row[x];
                    count++;
                }
            }

            u32 avg_brightness = (count > 0) ? (u32)(sum / count) : 0;

            // Порог срабатывания: от 130 (объект близко) до 255 (вплотную)
            if (vib_enabled && avg_brightness > 130) {
                object_near = true;
                float intensity = (float)(avg_brightness - 130) / 125.0f;
                if (intensity > 1.0f) intensity = 1.0f;
                if (intensity < 0.15f) intensity = 0.15f;

                vib_active.amp_low  = intensity;
                vib_active.amp_high = intensity * 0.8f;

                HidVibrationValue vals[2] = {vib_active, vib_active};
                hidSendVibrationValues(vibration_devices[active_slot], vals, 2);
            } else {
                HidVibrationValue stop_pair[2] = {vib_stop, vib_stop};
                hidSendVibrationValues(vibration_devices[active_slot], stop_pair, 2);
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
                        // Если объект близко, слегка подсвечиваем картинку красным оттенком
                        u32 color = object_near
                            ? RGBA8_MAXALPHA(gray, gray / 2, gray / 2)
                            : RGBA8_MAXALPHA(gray, gray, gray);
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

    if (active_slot >= 0) {
        HidVibrationValue stop_pair[2] = {vib_stop, vib_stop};
        hidSendVibrationValues(vibration_devices[active_slot], stop_pair, 2);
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
