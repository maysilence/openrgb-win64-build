/*---------------------------------------------------------*\
| RGBController_GSkillKM780.cpp                             |
|                                                           |
|   RGBController for G.SKILL Ripjaws KM780 RGB keyboard    |
|                                                           |
|   MaySilence                                  08 Dec 2026 |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include "RGBControllerKeyNames.h"
#include "RGBController_GSkillKM780.h"

#define NA                                  0xFFFFFFFF
#define GSKILL_KM780_MATRIX_HEIGHT          7
#define GSKILL_KM780_MATRIX_WIDTH           22
#define GSKILL_KM780_ANSI_LED_COUNT         122

/*---------------------------------------------------------*\
| Physical 7x22 ANSI Matrix Map (122 LEDs)                  |
|   Row 0: Top Hotkeys (MR/M1-M3/WinLock/Bright/Timer/Media)|
|   Col 0: Left Macro Column (MR, G1-G6)                    |
|   Cols 1..21: Full-size 104-key ANSI layout               |
\*---------------------------------------------------------*/
static unsigned int matrix_map[GSKILL_KM780_MATRIX_HEIGHT][GSKILL_KM780_MATRIX_WIDTH] =
{
    {   0,   1,   2,   3,   4,   5,   6,  NA,  NA,  NA,  NA,  NA,  NA,  NA,  NA,   7,   8,   9,  10,  11,  NA,  NA },
    {  12,  13,  NA,  14,  15,  16,  17,  18,  19,  20,  21,  22,  23,  24,  25,  26,  27,  28,  NA,  NA,  NA,  NA },
    {  29,  30,  31,  32,  33,  34,  35,  36,  37,  38,  39,  40,  41,  42,  43,  44,  45,  46,  47,  48,  49,  50 },
    {  51,  52,  53,  54,  55,  56,  57,  58,  59,  60,  61,  62,  63,  64,  65,  66,  67,  68,  69,  70,  71,  72 },
    {  73,  74,  75,  76,  77,  78,  79,  80,  81,  82,  83,  84,  85,  NA,  86,  NA,  NA,  NA,  87,  88,  89,  NA },
    {  90,  91,  NA,  92,  93,  94,  95,  96,  97,  98,  99, 100, 101,  NA, 102,  NA, 103,  NA, 104, 105, 106, 107 },
    { 108, 109, 110, 111,  NA,  NA,  NA, 112,  NA,  NA,  NA, 113, 114, 115, 116, 117, 118, 119, 120,  NA, 121,  NA }
};

typedef struct
{
    const char*     name;
    unsigned int    hw_index;
} gskill_km780_led_entry;

/*---------------------------------------------------------*\
| Verified against KM780 firmware v00.77 keycode/grid ROM   |
| (ISO-only indices: 0x10 = ISO \, 0x58 = ISO #)            |
\*---------------------------------------------------------*/
static const gskill_km780_led_entry km780_ansi_leds[GSKILL_KM780_ANSI_LED_COUNT] =
{
    /* Row 0: Top Hotkeys (0..11) */
    { "Key: MR",                0x06 }, //   0
    { "Key: M1",                0x07 }, //   1
    { "Key: M2",                0x08 }, //   2
    { "Key: M3",                0x18 }, //   3
    { KEY_EN_WINDOWS_LOCK,      0x2A }, //   4
    { KEY_EN_BRIGHTNESS,        0x2B }, //   5
    { "Key: Timer",             0x2C }, //   6
    { KEY_EN_MEDIA_STOP,        0x69 }, //   7
    { KEY_EN_MEDIA_PREVIOUS,    0x6A }, //   8
    { KEY_EN_MEDIA_PLAY_PAUSE,  0x6B }, //   9
    { KEY_EN_MEDIA_NEXT,        0x73 }, //  10
    { KEY_EN_MEDIA_MUTE,        0x74 }, //  11

    /* Row 1: G1 + Function Row (12..28) */
    { "Key: G1",                0x00 }, //  12
    { KEY_EN_ESCAPE,            0x09 }, //  13
    { KEY_EN_F1,                0x12 }, //  14
    { KEY_EN_F2,                0x1B }, //  15
    { KEY_EN_F3,                0x21 }, //  16
    { KEY_EN_F4,                0x24 }, //  17
    { KEY_EN_F5,                0x2D }, //  18
    { KEY_EN_F6,                0x36 }, //  19
    { KEY_EN_F7,                0x3B }, //  20
    { KEY_EN_F8,                0x3F }, //  21
    { KEY_EN_F9,                0x45 }, //  22
    { KEY_EN_F10,               0x53 }, //  23
    { KEY_EN_F11,               0x51 }, //  24
    { KEY_EN_F12,               0x5A }, //  25
    { KEY_EN_PRINT_SCREEN,      0x63 }, //  26
    { KEY_EN_SCROLL_LOCK,       0x66 }, //  27
    { KEY_EN_PAUSE_BREAK,       0x6C }, //  28

    /* Row 2: G2 + Number Row (29..50) */
    { "Key: G2",                0x01 }, //  29
    { KEY_EN_BACK_TICK,         0x0A }, //  30
    { KEY_EN_1,                 0x0F }, //  31
    { KEY_EN_2,                 0x13 }, //  32
    { KEY_EN_3,                 0x1C }, //  33
    { KEY_EN_4,                 0x25 }, //  34
    { KEY_EN_5,                 0x29 }, //  35
    { KEY_EN_6,                 0x2E }, //  36
    { KEY_EN_7,                 0x33 }, //  37
    { KEY_EN_8,                 0x37 }, //  38
    { KEY_EN_9,                 0x40 }, //  39
    { KEY_EN_0,                 0x46 }, //  40
    { KEY_EN_MINUS,             0x49 }, //  41
    { KEY_EN_EQUALS,            0x52 }, //  42
    { KEY_EN_BACKSPACE,         0x60 }, //  43
    { KEY_EN_INSERT,            0x64 }, //  44
    { KEY_EN_HOME,              0x67 }, //  45
    { KEY_EN_PAGE_UP,           0x6D }, //  46
    { KEY_EN_NUMPAD_LOCK,       0x71 }, //  47
    { KEY_EN_NUMPAD_DIVIDE,     0x76 }, //  48
    { KEY_EN_NUMPAD_TIMES,      0x75 }, //  49
    { KEY_EN_NUMPAD_MINUS,      0x7F }, //  50

    /* Row 3: G3 + QWERTY Row (51..72) */
    { "Key: G3",                0x02 }, //  51
    { KEY_EN_TAB,               0x0B }, //  52
    { KEY_EN_Q,                 0x14 }, //  53
    { KEY_EN_W,                 0x19 }, //  54
    { KEY_EN_E,                 0x1D }, //  55
    { KEY_EN_R,                 0x26 }, //  56
    { KEY_EN_T,                 0x2F }, //  57
    { KEY_EN_Y,                 0x34 }, //  58
    { KEY_EN_U,                 0x38 }, //  59
    { KEY_EN_I,                 0x3C }, //  60
    { KEY_EN_O,                 0x41 }, //  61
    { KEY_EN_P,                 0x4A }, //  62
    { KEY_EN_LEFT_BRACKET,      0x48 }, //  63
    { KEY_EN_RIGHT_BRACKET,     0x57 }, //  64
    { KEY_EN_ANSI_BACK_SLASH,   0x5C }, //  65
    { KEY_EN_DELETE,            0x65 }, //  66
    { KEY_EN_END,               0x68 }, //  67
    { KEY_EN_PAGE_DOWN,         0x6E }, //  68
    { KEY_EN_NUMPAD_7,          0x72 }, //  69
    { KEY_EN_NUMPAD_8,          0x77 }, //  70
    { KEY_EN_NUMPAD_9,          0x7B }, //  71
    { KEY_EN_NUMPAD_PLUS,       0x80 }, //  72

    /* Row 4: G4 + ASDF Row (73..89) */
    { "Key: G4",                0x03 }, //  73
    { KEY_EN_CAPS_LOCK,         0x0C }, //  74
    { KEY_EN_A,                 0x15 }, //  75
    { KEY_EN_S,                 0x1E }, //  76
    { KEY_EN_D,                 0x22 }, //  77
    { KEY_EN_F,                 0x27 }, //  78
    { KEY_EN_G,                 0x30 }, //  79
    { KEY_EN_H,                 0x35 }, //  80
    { KEY_EN_J,                 0x39 }, //  81
    { KEY_EN_K,                 0x3D }, //  82
    { KEY_EN_L,                 0x42 }, //  83
    { KEY_EN_SEMICOLON,         0x4B }, //  84
    { KEY_EN_QUOTE,             0x54 }, //  85
    { KEY_EN_ANSI_ENTER,        0x5D }, //  86
    { KEY_EN_NUMPAD_4,          0x6F }, //  87
    { KEY_EN_NUMPAD_5,          0x78 }, //  88
    { KEY_EN_NUMPAD_6,          0x7C }, //  89

    /* Row 5: G5 + ZXCV Row (90..107) */
    { "Key: G5",                0x04 }, //  90
    { KEY_EN_LEFT_SHIFT,        0x0D }, //  91
    { KEY_EN_Z,                 0x16 }, //  92
    { KEY_EN_X,                 0x1A }, //  93
    { KEY_EN_C,                 0x1F }, //  94
    { KEY_EN_V,                 0x28 }, //  95
    { KEY_EN_B,                 0x31 }, //  96
    { KEY_EN_N,                 0x3A }, //  97
    { KEY_EN_M,                 0x3E }, //  98
    { KEY_EN_COMMA,             0x43 }, //  99
    { KEY_EN_PERIOD,            0x4C }, // 100
    { KEY_EN_FORWARD_SLASH,     0x4E }, // 101
    { KEY_EN_RIGHT_SHIFT,       0x5E }, // 102
    { KEY_EN_UP_ARROW,          0x61 }, // 103
    { KEY_EN_NUMPAD_1,          0x70 }, // 104
    { KEY_EN_NUMPAD_2,          0x79 }, // 105
    { KEY_EN_NUMPAD_3,          0x82 }, // 106
    { KEY_EN_NUMPAD_ENTER,      0x7E }, // 107

    /* Row 6: G6 + Bottom Row (108..121) */
    { "Key: G6",                0x05 }, // 108
    { KEY_EN_LEFT_CONTROL,      0x0E }, // 109
    { KEY_EN_LEFT_WINDOWS,      0x11 }, // 110
    { KEY_EN_LEFT_ALT,          0x17 }, // 111
    { KEY_EN_SPACE,             0x32 }, // 112
    { KEY_EN_RIGHT_ALT,         0x4D }, // 113
    { KEY_EN_RIGHT_WINDOWS,     0x4F }, // 114
    { KEY_EN_MENU,              0x56 }, // 115
    { KEY_EN_RIGHT_CONTROL,     0x59 }, // 116
    { KEY_EN_LEFT_ARROW,        0x5F }, // 117
    { KEY_EN_DOWN_ARROW,        0x62 }, // 118
    { KEY_EN_RIGHT_ARROW,       0x7D }, // 119
    { KEY_EN_NUMPAD_0,          0x7A }, // 120
    { KEY_EN_NUMPAD_PERIOD,     0x83 }, // 121
};

static uint8_t map_wave_direction(unsigned int openrgb_dir)
{
    switch(openrgb_dir)
    {
        case MODE_DIRECTION_UP:         return(GSKILL_KM780_WAVE_DIR_UP);
        case MODE_DIRECTION_DOWN:       return(GSKILL_KM780_WAVE_DIR_DOWN);
        case MODE_DIRECTION_LEFT:       return(GSKILL_KM780_WAVE_DIR_LEFT);
        case MODE_DIRECTION_RIGHT:      return(GSKILL_KM780_WAVE_DIR_RIGHT);
        case MODE_DIRECTION_HORIZONTAL: return(GSKILL_KM780_WAVE_DIR_OUTWARD);
        default:                        return(GSKILL_KM780_WAVE_DIR_RIGHT);
    }
}

/**------------------------------------------------------------------*\
    @name G.SKILL Ripjaws KM780 RGB
    @category Keyboard
    @type USB
    @save :white_check_mark:
    @direct :white_check_mark:
    @effects :white_check_mark:
    @detectors DetectGSkillKM780Controllers
    @comment Supports pure-SRAM Direct/Static modes (commands 0x06/0x13/0x14), zero-Flash Hardware reload, and native onboard effects (Wave, Breathing, Spectrum Cycle, Ripple, Rainbow Ripple, Reactive, Changeling, Checkpoint, Rain).
\*-------------------------------------------------------------------*/

RGBController_GSkillKM780::RGBController_GSkillKM780(GSkillKM780Controller* controller_ptr)
{
    controller  = controller_ptr;

    name        = controller->GetDeviceName();
    vendor      = "G.SKILL";
    type        = DEVICE_TYPE_KEYBOARD;
    description = "G.SKILL Ripjaws KM780 RGB Keyboard";
    version     = controller->GetFirmwareVersion();
    location    = controller->GetDeviceLocation();
    serial      = controller->GetSerialString();

    /*---------------------------------------------------------*\
    | Pure-SRAM Software Modes (Zero Flash Wear)                |
    \*---------------------------------------------------------*/
    mode Direct;
    Direct.name             = "Direct";
    Direct.value            = GSKILL_KM780_MODE_DIRECT;
    Direct.flags            = MODE_FLAG_HAS_PER_LED_COLOR | MODE_FLAG_HAS_BRIGHTNESS;
    Direct.brightness_min   = GSKILL_KM780_BRIGHTNESS_MIN;
    Direct.brightness_max   = GSKILL_KM780_BRIGHTNESS_MAX;
    Direct.brightness       = GSKILL_KM780_BRIGHTNESS_MAX;
    Direct.color_mode       = MODE_COLORS_PER_LED;
    modes.push_back(Direct);

    mode Static;
    Static.name             = "Static";
    Static.value            = GSKILL_KM780_MODE_STATIC;
    Static.flags            = MODE_FLAG_HAS_MODE_SPECIFIC_COLOR | MODE_FLAG_HAS_BRIGHTNESS;
    Static.colors_min       = 1;
    Static.colors_max       = 1;
    Static.brightness_min   = GSKILL_KM780_BRIGHTNESS_MIN;
    Static.brightness_max   = GSKILL_KM780_BRIGHTNESS_MAX;
    Static.brightness       = GSKILL_KM780_BRIGHTNESS_MAX;
    Static.color_mode       = MODE_COLORS_MODE_SPECIFIC;
    Static.colors.resize(1);
    Static.colors[0]        = ToRGBColor(255, 0, 0);
    modes.push_back(Static);

    mode Hardware;
    Hardware.name           = "Hardware";
    Hardware.value          = GSKILL_KM780_MODE_HARDWARE;
    Hardware.flags          = 0;
    Hardware.color_mode     = MODE_COLORS_NONE;
    modes.push_back(Hardware);

    /*---------------------------------------------------------*\
    | Native Onboard Hardware Effects (111 Hz, Zero Flicker)    |
    \*---------------------------------------------------------*/
    mode RainbowWave;
    RainbowWave.name            = "Rainbow Wave";
    RainbowWave.value           = GSKILL_KM780_HW_MODE_WAVE;
    RainbowWave.flags           = MODE_FLAG_HAS_SPEED | MODE_FLAG_HAS_DIRECTION_LR | MODE_FLAG_HAS_DIRECTION_UD
                                | MODE_FLAG_HAS_BRIGHTNESS | MODE_FLAG_HAS_RANDOM_COLOR | MODE_FLAG_HAS_MODE_SPECIFIC_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    RainbowWave.speed_min       = 15;
    RainbowWave.speed_max       = 1;
    RainbowWave.speed           = 6;
    RainbowWave.direction       = MODE_DIRECTION_RIGHT;
    RainbowWave.brightness_min  = GSKILL_KM780_HW_BRIGHTNESS_MIN;
    RainbowWave.brightness_max  = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    RainbowWave.brightness      = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    RainbowWave.colors_min      = 1;
    RainbowWave.colors_max      = 2;
    RainbowWave.color_mode      = MODE_COLORS_RANDOM;
    RainbowWave.colors.resize(2);
    RainbowWave.colors[0]       = ToRGBColor(255, 0, 0);
    RainbowWave.colors[1]       = ToRGBColor(0, 128, 255);
    modes.push_back(RainbowWave);

    mode Breathing;
    Breathing.name              = "Breathing";
    Breathing.value             = GSKILL_KM780_HW_MODE_BREATHING;
    Breathing.flags             = MODE_FLAG_HAS_SPEED | MODE_FLAG_HAS_BRIGHTNESS
                                | MODE_FLAG_HAS_RANDOM_COLOR | MODE_FLAG_HAS_MODE_SPECIFIC_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    Breathing.speed_min         = 8;
    Breathing.speed_max         = 0;
    Breathing.speed             = 1;
    Breathing.brightness_min    = GSKILL_KM780_HW_BRIGHTNESS_MIN;
    Breathing.brightness_max    = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Breathing.brightness        = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Breathing.colors_min        = 1;
    Breathing.colors_max        = 6;
    Breathing.color_mode        = MODE_COLORS_RANDOM;
    Breathing.colors.resize(1);
    Breathing.colors[0]         = ToRGBColor(0, 255, 180);
    modes.push_back(Breathing);

    mode SpectrumCycle;
    SpectrumCycle.name              = "Spectrum Cycle";
    SpectrumCycle.value             = GSKILL_KM780_HW_MODE_CYCLE;
    SpectrumCycle.flags             = MODE_FLAG_HAS_SPEED | MODE_FLAG_HAS_BRIGHTNESS
                                    | MODE_FLAG_HAS_RANDOM_COLOR | MODE_FLAG_HAS_MODE_SPECIFIC_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    SpectrumCycle.speed_min         = 15;
    SpectrumCycle.speed_max         = 0;
    SpectrumCycle.speed             = 2;
    SpectrumCycle.brightness_min    = GSKILL_KM780_HW_BRIGHTNESS_MIN;
    SpectrumCycle.brightness_max    = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    SpectrumCycle.brightness        = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    SpectrumCycle.colors_min        = 2;
    SpectrumCycle.colors_max        = 6;
    SpectrumCycle.color_mode        = MODE_COLORS_RANDOM;
    SpectrumCycle.colors.resize(2);
    SpectrumCycle.colors[0]         = ToRGBColor(255, 0, 128);
    SpectrumCycle.colors[1]         = ToRGBColor(0, 200, 255);
    modes.push_back(SpectrumCycle);

    mode RainbowRipple;
    RainbowRipple.name              = "Rainbow Ripple";
    RainbowRipple.value             = GSKILL_KM780_MODE_RAINBOW_RIPPLE;
    RainbowRipple.flags             = MODE_FLAG_HAS_SPEED | MODE_FLAG_HAS_BRIGHTNESS
                                    | MODE_FLAG_HAS_MODE_SPECIFIC_COLOR | MODE_FLAG_HAS_RANDOM_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    RainbowRipple.speed_min         = 10;
    RainbowRipple.speed_max         = 1;
    RainbowRipple.speed             = 3;
    RainbowRipple.brightness_min    = GSKILL_KM780_HW_BRIGHTNESS_MIN;
    RainbowRipple.brightness_max    = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    RainbowRipple.brightness        = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    RainbowRipple.colors_min        = 1;
    RainbowRipple.colors_max        = 1;
    RainbowRipple.color_mode        = MODE_COLORS_MODE_SPECIFIC;
    RainbowRipple.colors.resize(1);
    RainbowRipple.colors[0]         = ToRGBColor(255, 255, 255);
    modes.push_back(RainbowRipple);

    mode Ripple;
    Ripple.name                 = "Ripple";
    Ripple.value                = GSKILL_KM780_HW_MODE_RIPPLE;
    Ripple.flags                = MODE_FLAG_HAS_SPEED | MODE_FLAG_HAS_BRIGHTNESS
                                | MODE_FLAG_HAS_RANDOM_COLOR | MODE_FLAG_HAS_MODE_SPECIFIC_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    Ripple.speed_min            = 10;
    Ripple.speed_max            = 1;
    Ripple.speed                = 3;
    Ripple.brightness_min       = GSKILL_KM780_HW_BRIGHTNESS_MIN;
    Ripple.brightness_max       = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Ripple.brightness           = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Ripple.colors_min           = 1;
    Ripple.colors_max           = 1;
    Ripple.color_mode           = MODE_COLORS_RANDOM;
    Ripple.colors.resize(1);
    Ripple.colors[0]            = ToRGBColor(0, 220, 255);
    modes.push_back(Ripple);

    mode Reactive;
    Reactive.name               = "Reactive";
    Reactive.value              = GSKILL_KM780_HW_MODE_REACTIVE;
    Reactive.flags              = MODE_FLAG_HAS_SPEED | MODE_FLAG_HAS_BRIGHTNESS
                                | MODE_FLAG_HAS_RANDOM_COLOR | MODE_FLAG_HAS_MODE_SPECIFIC_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    Reactive.speed_min          = 10;
    Reactive.speed_max          = 1;
    Reactive.speed              = 3;
    Reactive.brightness_min     = GSKILL_KM780_HW_BRIGHTNESS_MIN;
    Reactive.brightness_max     = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Reactive.brightness         = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Reactive.colors_min         = 1;
    Reactive.colors_max         = 1;
    Reactive.color_mode         = MODE_COLORS_RANDOM;
    Reactive.colors.resize(1);
    Reactive.colors[0]          = ToRGBColor(255, 255, 255);
    modes.push_back(Reactive);

    mode Changeling;
    Changeling.name             = "Changeling";
    Changeling.value            = GSKILL_KM780_HW_MODE_CHANGELING;
    Changeling.flags            = MODE_FLAG_HAS_SPEED | MODE_FLAG_HAS_BRIGHTNESS
                                | MODE_FLAG_HAS_RANDOM_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    Changeling.speed_min        = 15;
    Changeling.speed_max        = 0;
    Changeling.speed            = 2;
    Changeling.brightness_min   = GSKILL_KM780_HW_BRIGHTNESS_MIN;
    Changeling.brightness_max   = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Changeling.brightness       = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Changeling.color_mode       = MODE_COLORS_RANDOM;
    modes.push_back(Changeling);

    mode Checkpoint;
    Checkpoint.name             = "Checkpoint";
    Checkpoint.value            = GSKILL_KM780_HW_MODE_CHECKPOINT;
    Checkpoint.flags            = MODE_FLAG_HAS_SPEED | MODE_FLAG_HAS_BRIGHTNESS
                                | MODE_FLAG_HAS_RANDOM_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    Checkpoint.speed_min        = 15;
    Checkpoint.speed_max        = 1;
    Checkpoint.speed            = 5;
    Checkpoint.brightness_min   = GSKILL_KM780_HW_BRIGHTNESS_MIN;
    Checkpoint.brightness_max   = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Checkpoint.brightness       = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Checkpoint.color_mode       = MODE_COLORS_RANDOM;
    modes.push_back(Checkpoint);

    mode Rain;
    Rain.name                   = "Rain";
    Rain.value                  = GSKILL_KM780_HW_MODE_RAIN;
    Rain.flags                  = MODE_FLAG_HAS_SPEED | MODE_FLAG_HAS_BRIGHTNESS
                                | MODE_FLAG_HAS_RANDOM_COLOR | MODE_FLAG_HAS_MODE_SPECIFIC_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    Rain.speed_min              = 30;
    Rain.speed_max              = 2;
    Rain.speed                  = 12;
    Rain.brightness_min         = GSKILL_KM780_HW_BRIGHTNESS_MIN;
    Rain.brightness_max         = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Rain.brightness             = GSKILL_KM780_HW_BRIGHTNESS_MAX;
    Rain.colors_min             = 1;
    Rain.colors_max             = 6;
    Rain.color_mode             = MODE_COLORS_RANDOM;
    Rain.colors.resize(1);
    Rain.colors[0]              = ToRGBColor(0, 255, 80);
    modes.push_back(Rain);

    SetupZones();
}

RGBController_GSkillKM780::~RGBController_GSkillKM780()
{
    Shutdown();

    delete controller;
}

void RGBController_GSkillKM780::SetupZones()
{
    zone keyboard_zone;

    keyboard_zone.name          = ZONE_EN_KEYBOARD;
    keyboard_zone.type          = ZONE_TYPE_MATRIX;
    keyboard_zone.leds_min      = GSKILL_KM780_ANSI_LED_COUNT;
    keyboard_zone.leds_max      = GSKILL_KM780_ANSI_LED_COUNT;
    keyboard_zone.leds_count    = GSKILL_KM780_ANSI_LED_COUNT;
    keyboard_zone.matrix_map.Set(GSKILL_KM780_MATRIX_HEIGHT, GSKILL_KM780_MATRIX_WIDTH, (unsigned int*)&matrix_map);

    zones.push_back(keyboard_zone);

    for(unsigned int led_idx = 0; led_idx < GSKILL_KM780_ANSI_LED_COUNT; led_idx++)
    {
        led new_led;

        new_led.name    = km780_ansi_leds[led_idx].name;
        new_led.value   = km780_ansi_leds[led_idx].hw_index;

        leds.push_back(new_led);
    }

    SetupColors();
}

void RGBController_GSkillKM780::BuildRainbowBackground
    (
    uint8_t     red_plane[GSKILL_KM780_LED_COUNT],
    uint8_t     green_plane[GSKILL_KM780_LED_COUNT],
    uint8_t     blue_plane[GSKILL_KM780_LED_COUNT]
    )
{
    std::memset(red_plane,   0x00, GSKILL_KM780_LED_COUNT);
    std::memset(green_plane, 0x00, GSKILL_KM780_LED_COUNT);
    std::memset(blue_plane,  0x00, GSKILL_KM780_LED_COUNT);

    /*---------------------------------------------------------*\
    | 65% value keeps the rainbow base vibrant while letting    |
    | 100% full-brightness keypress ripples stand out clearly.  |
    \*---------------------------------------------------------*/
    const float val = 0.65f;

    for(unsigned int row = 0; row < GSKILL_KM780_MATRIX_HEIGHT; row++)
    {
        for(unsigned int col = 0; col < GSKILL_KM780_MATRIX_WIDTH; col++)
        {
            unsigned int led_idx = matrix_map[row][col];
            if(led_idx == NA || led_idx >= GSKILL_KM780_ANSI_LED_COUNT)
            {
                continue;
            }

            unsigned int hw_idx = km780_ansi_leds[led_idx].hw_index;
            if(hw_idx >= GSKILL_KM780_LED_COUNT)
            {
                continue;
            }

            float h = std::fmod((360.0f * (float)col) / (float)GSKILL_KM780_MATRIX_WIDTH, 360.0f);
            float c = val;
            float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
            float rf = 0.0f, gf = 0.0f, bf = 0.0f;

            if(h < 60.0f)       { rf = c; gf = x; bf = 0; }
            else if(h < 120.0f) { rf = x; gf = c; bf = 0; }
            else if(h < 180.0f) { rf = 0; gf = c; bf = x; }
            else if(h < 240.0f) { rf = 0; gf = x; bf = c; }
            else if(h < 300.0f) { rf = x; gf = 0; bf = c; }
            else                { rf = c; gf = 0; bf = x; }

            int rv = (int)std::lround(rf * 255.0f);
            int gv = (int)std::lround(gf * 255.0f);
            int bv = (int)std::lround(bf * 255.0f);
            red_plane[hw_idx]   = (uint8_t)(rv < 0 ? 0 : (rv > 255 ? 255 : rv));
            green_plane[hw_idx] = (uint8_t)(gv < 0 ? 0 : (gv > 255 ? 255 : gv));
            blue_plane[hw_idx]  = (uint8_t)(bv < 0 ? 0 : (bv > 255 ? 255 : bv));
        }
    }
}

void RGBController_GSkillKM780::SendUniformColor(RGBColor color, unsigned int brightness)
{
    uint8_t red_plane[GSKILL_KM780_LED_COUNT];
    uint8_t green_plane[GSKILL_KM780_LED_COUNT];
    uint8_t blue_plane[GSKILL_KM780_LED_COUNT];

    std::memset(red_plane,   0x00, sizeof(red_plane));
    std::memset(green_plane, 0x00, sizeof(green_plane));
    std::memset(blue_plane,  0x00, sizeof(blue_plane));

    uint8_t r = (uint8_t)((RGBGetRValue(color) * brightness) / GSKILL_KM780_BRIGHTNESS_MAX);
    uint8_t g = (uint8_t)((RGBGetGValue(color) * brightness) / GSKILL_KM780_BRIGHTNESS_MAX);
    uint8_t b = (uint8_t)((RGBGetBValue(color) * brightness) / GSKILL_KM780_BRIGHTNESS_MAX);

    for(std::size_t i = 0; i < leds.size(); i++)
    {
        unsigned int hw_idx = leds[i].value;
        if(hw_idx < GSKILL_KM780_LED_COUNT)
        {
            red_plane[hw_idx]   = r;
            green_plane[hw_idx] = g;
            blue_plane[hw_idx]  = b;
        }
    }

    controller->SendDirectColors(red_plane, green_plane, blue_plane);
}

void RGBController_GSkillKM780::DeviceUpdateLEDs()
{
    const unsigned int mode_val = modes[active_mode].value;

    if(mode_val != GSKILL_KM780_MODE_DIRECT && mode_val != GSKILL_KM780_MODE_STATIC)
    {
        return;
    }

    const unsigned int brightness = modes[active_mode].brightness;

    if(mode_val == GSKILL_KM780_MODE_STATIC)
    {
        RGBColor c = modes[active_mode].colors.empty() ? ToRGBColor(0, 0, 0) : modes[active_mode].colors[0];
        SendUniformColor(c, brightness);
        return;
    }

    uint8_t red_plane[GSKILL_KM780_LED_COUNT];
    uint8_t green_plane[GSKILL_KM780_LED_COUNT];
    uint8_t blue_plane[GSKILL_KM780_LED_COUNT];

    std::memset(red_plane,   0x00, sizeof(red_plane));
    std::memset(green_plane, 0x00, sizeof(green_plane));
    std::memset(blue_plane,  0x00, sizeof(blue_plane));

    for(std::size_t i = 0; i < leds.size() && i < colors.size(); i++)
    {
        unsigned int hw_idx = leds[i].value;
        if(hw_idx < GSKILL_KM780_LED_COUNT)
        {
            RGBColor c = colors[i];
            red_plane[hw_idx]   = (uint8_t)((RGBGetRValue(c) * brightness) / GSKILL_KM780_BRIGHTNESS_MAX);
            green_plane[hw_idx] = (uint8_t)((RGBGetGValue(c) * brightness) / GSKILL_KM780_BRIGHTNESS_MAX);
            blue_plane[hw_idx]  = (uint8_t)((RGBGetBValue(c) * brightness) / GSKILL_KM780_BRIGHTNESS_MAX);
        }
    }

    controller->SendDirectColors(red_plane, green_plane, blue_plane);
}

void RGBController_GSkillKM780::DeviceUpdateZoneLEDs(int /*zone*/)
{
    DeviceUpdateLEDs();
}

void RGBController_GSkillKM780::DeviceUpdateSingleLED(int /*led*/)
{
    DeviceUpdateLEDs();
}

void RGBController_GSkillKM780::DeviceUpdateMode()
{
    const mode& active = modes[active_mode];

    if(active.value == GSKILL_KM780_MODE_HARDWARE)
    {
        controller->ReloadHardwareMode();
        return;
    }

    if(active.value == GSKILL_KM780_MODE_DIRECT || active.value == GSKILL_KM780_MODE_STATIC)
    {
        controller->SetDirectMode(true);
        DeviceUpdateLEDs();
        return;
    }

    const bool      random_colors = (active.color_mode == MODE_COLORS_RANDOM);
    const uint8_t   brightness    = (active.brightness > GSKILL_KM780_HW_BRIGHTNESS_MAX) ? (uint8_t)GSKILL_KM780_HW_BRIGHTNESS_MAX : (uint8_t)active.brightness;
    const uint32_t  speed         = active.speed;
    const uint8_t   direction     = (active.value == GSKILL_KM780_HW_MODE_WAVE) ? map_wave_direction(active.direction) : 0;

    if(active.value == GSKILL_KM780_MODE_RAINBOW_RIPPLE)
    {
        uint8_t bg_r[GSKILL_KM780_LED_COUNT];
        uint8_t bg_g[GSKILL_KM780_LED_COUNT];
        uint8_t bg_b[GSKILL_KM780_LED_COUNT];
        BuildRainbowBackground(bg_r, bg_g, bg_b);

        controller->SetHardwareEffect
            (
            GSKILL_KM780_HW_MODE_RIPPLE,
            brightness,
            speed,
            0,
            random_colors,
            active.colors,
            bg_r,
            bg_g,
            bg_b
            );
        return;
    }

    if(active.value == GSKILL_KM780_HW_MODE_RIPPLE || active.value == GSKILL_KM780_HW_MODE_REACTIVE)
    {
        uint8_t bg_zero[GSKILL_KM780_LED_COUNT];
        std::memset(bg_zero, 0x00, sizeof(bg_zero));

        controller->SetHardwareEffect
            (
            (uint8_t)active.value,
            brightness,
            speed,
            0,
            random_colors,
            active.colors,
            bg_zero,
            bg_zero,
            bg_zero
            );
        return;
    }

    controller->SetHardwareEffect
        (
        (uint8_t)active.value,
        brightness,
        speed,
        direction,
        random_colors,
        active.colors,
        nullptr,
        nullptr,
        nullptr
        );
}
