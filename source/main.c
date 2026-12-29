#include <string.h>
#include <stdio.h>
#include <malloc.h>
#include <switch.h>

int main(int argc, char* argv[])
{
    Result rc = 0;
    u32 width = 320, height = 240;
    size_t bufsize = width * height;
    u8 *imgbuf = (u8*)memalign(0x1000, bufsize);

    consoleInit(NULL);

    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);

    HidIrSensorHandle irhandle = {0};
    HidIrSensorImageTransferProcessorConfig config = {0};
    HidIrSensorImageTransferProcessorState state = {0};

    // Ищем первый доступный контроллер с ИК-камерой (правый Joy-Con)
    HidNpadIdType id = HidNpadIdType_No1;
    for (int i = 0; i < 8; i++) {
        rc = irsensorGetIrCameraHandle(&irhandle, (HidNpadIdType)(HidNpadIdType_No1 + i));
        if (R_SUCCEEDED(rc)) {
            id = (HidNpadIdType)(HidNpadIdType_No1 + i);
            break;
        }
    }

    if (R_SUCCEEDED(rc)) {
        irsensorGetImageTransferProcessorDefaultConfig(&config);
        // Устанавливаем разрешение 320x240 и включаем ИК-подсветку
        config.format = HidIrSensorImageTransferProcessorFormat_320x240;
        config.ir_leds = HidIrSensorIrLedId_All;
        rc = irsensorRunImageTransferProcessor(irhandle, &config, 0x1000);
    }

    // Отключаем текстовую консоль, чтобы рисовать напрямую в буфер экрана
    consoleExit(NULL);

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

        if (R_SUCCEEDED(rc) && imgbuf) {
            irsensorGetImageTransferProcessorState(irhandle, imgbuf, bufsize, &state);
        }

        u32 stride;
        u32* framebuf = (u32*)framebufferBegin(&fb, &stride);
        if (framebuf) {
            memset(framebuf, 0, stride * 720);

            if (R_SUCCEEDED(rc) && imgbuf) {
                // Выводим картинку 320x240 с увеличением в 3 раза (960x720) по центру экрана
                u32 offsetX = (1280 - width * 3) / 2;
                for (u32 y = 0; y < height; y++) {
                    for (u32 x = 0; x < width; x++) {
                        u8 gray = imgbuf[y * width + x];
                        u32 color = RGBA8_MAXALPHA(gray, gray, gray);
                        for (u32 dy = 0; dy < 3; dy++) {
                            u32* row = (u32*)((u8*)framebuf + (y * 3 + dy) * stride);
                            for (u32 dx = 0; dx < 3; dx++) {
                                row[offsetX + x * 3 + dx] = color;
                            }
                        }
                    }
                }
            }
            framebufferEnd(&fb);
        }
    }

    if (R_SUCCEEDED(rc)) {
        irsensorStopImageTransferProcessor(irhandle);
    }
    framebufferClose(&fb);
    free(imgbuf);
    return 0;
}
