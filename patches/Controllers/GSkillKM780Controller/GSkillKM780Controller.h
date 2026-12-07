/*---------------------------------------------------------*\
| GSkillKM780Controller.h                                   |
|                                                           |
|   Driver for G.SKILL Ripjaws KM780 RGB keyboard           |
|                                                           |
|   MaySilence                                  08 Dec 2026 |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <hidapi.h>
#include "RGBController.h"

/*---------------------------------------------------------*\
| G.SKILL Ripjaws KM780 RGB USB HID Constants               |
\*---------------------------------------------------------*/
#define GSKILL_VID                              0x28DA
#define GSKILL_KM780_RGB_PID                    0x1101

#define GSKILL_KM780_CMD_INTERFACE              1
#define GSKILL_KM780_CMD_USAGE_PAGE             0xFF01
#define GSKILL_KM780_CMD_USAGE                  0x0001

#define GSKILL_KM780_ACK_INTERFACE              2
#define GSKILL_KM780_ACK_USAGE_PAGE             0xFF00
#define GSKILL_KM780_ACK_USAGE                  0xFF00

#define GSKILL_KM780_REPORT_ID                  0x07
#define GSKILL_KM780_PACKET_SIZE                264
#define GSKILL_KM780_PAYLOAD_OFFSET             8
#define GSKILL_KM780_PAYLOAD_SIZE               256
#define GSKILL_KM780_ACK_SIZE                   8
#define GSKILL_KM780_LED_COUNT                  144
#define GSKILL_KM780_ACK_TIMEOUT_MS             600

/*---------------------------------------------------------*\
| Direct-mode USB pacing constants                          |
|   Firmware v00.77 polls EP0 OUT inside USB ISR (prio 0)   |
|   for ~7 ms per 264-byte feature report, blocking the     |
|   9-line SysTick LED multiplexer (prio 3, 9 ms/scan).     |
|   Inserting a 9 ms inter-packet scan gap and capping      |
|   direct frames to ~15 FPS prevents 21 ms continuous      |
|   blackouts and row strobing while staying responsive.    |
\*---------------------------------------------------------*/
#define GSKILL_KM780_INTER_PACKET_GAP_MS        9
#define GSKILL_KM780_MIN_FRAME_INTERVAL_MS      64

/*---------------------------------------------------------*\
| Firmware HID Feature Report Commands (Report ID 0x07)     |
\*---------------------------------------------------------*/
enum
{
    GSKILL_KM780_CMD_SET_PROFILE                = 0x01,
    GSKILL_KM780_CMD_SET_PROFILE_INFO           = 0x02,
    GSKILL_KM780_CMD_HOTKEY_OVERRIDE            = 0x06, /* 1 = allow direct control of top hotkeys   */
    GSKILL_KM780_CMD_SET_EFFECT_DB              = 0x08, /* Palette DB; param3=0xFF reloads RAM only  */
    GSKILL_KM780_CMD_SET_MATRIX_DB              = 0x09,
    GSKILL_KM780_CMD_SET_RIPPLE_BG              = 0x0B, /* 3x144B BG matrix (type 0=Ripple, 1=React) */
    GSKILL_KM780_CMD_SET_EXTRA_EFFECT_DB        = 0x0E, /* Cycle / Changeling / Checkpoint DB        */
    GSKILL_KM780_CMD_SET_RAIN_DB                = 0x0F, /* Rain effect DB                            */
    GSKILL_KM780_CMD_SET_DIRECT_LEDS            = 0x13, /* Pure-SRAM 3x144B R/G/B framebuffer write  */
    GSKILL_KM780_CMD_SET_DIRECT_MODE            = 0x14, /* 1 = live SRAM Direct mode, 0 = onboard    */
    GSKILL_KM780_CMD_GET_CURRENT_PROFILE        = 0x81, /* Read active onboard profile (1..3)        */
    GSKILL_KM780_CMD_GET_PROFILE_INFO           = 0x82,
    GSKILL_KM780_CMD_GET_EFFECT_DB              = 0x88,
    GSKILL_KM780_CMD_GET_RIPPLE_BG              = 0x8B,
    GSKILL_KM780_CMD_GET_EXTRA_EFFECT_DB        = 0x8E,
    GSKILL_KM780_CMD_GET_RAIN_DB                = 0x8F,
    GSKILL_KM780_CMD_GET_DIRECT_MODE            = 0x94,
};

/*---------------------------------------------------------*\
| Firmware Onboard Hardware Lighting Effect IDs             |
\*---------------------------------------------------------*/
enum
{
    GSKILL_KM780_HW_MODE_STATIC                 = 0x00,
    GSKILL_KM780_HW_MODE_WAVE                   = 0x01,
    GSKILL_KM780_HW_MODE_RIPPLE                 = 0x02,
    GSKILL_KM780_HW_MODE_REACTIVE               = 0x03,
    GSKILL_KM780_HW_MODE_BREATHING              = 0x04,
    GSKILL_KM780_HW_MODE_CHANGELING             = 0x07,
    GSKILL_KM780_HW_MODE_CHECKPOINT             = 0x08,
    GSKILL_KM780_HW_MODE_CYCLE                  = 0x09,
    GSKILL_KM780_HW_MODE_RAIN                   = 0x0A,
};

/*---------------------------------------------------------*\
| Firmware Onboard Wave Direction Values                    |
\*---------------------------------------------------------*/
enum
{
    GSKILL_KM780_WAVE_DIR_UP                    = 0x00,
    GSKILL_KM780_WAVE_DIR_DOWN                  = 0x01,
    GSKILL_KM780_WAVE_DIR_LEFT                  = 0x02,
    GSKILL_KM780_WAVE_DIR_RIGHT                 = 0x03,
    GSKILL_KM780_WAVE_DIR_OUTWARD               = 0x04,
};

/*---------------------------------------------------------*\
| OpenRGB Controller Modes                                  |
\*---------------------------------------------------------*/
enum
{
    GSKILL_KM780_MODE_DIRECT                    = 0x100,
    GSKILL_KM780_MODE_STATIC                    = 0x101,
    GSKILL_KM780_MODE_HARDWARE                  = 0x102,
    GSKILL_KM780_MODE_RAINBOW_RIPPLE            = 0x103,
};

enum
{
    GSKILL_KM780_BRIGHTNESS_MIN                 = 0,
    GSKILL_KM780_BRIGHTNESS_MAX                 = 100,
    GSKILL_KM780_HW_BRIGHTNESS_MIN              = 0,
    GSKILL_KM780_HW_BRIGHTNESS_MAX              = 4,
};

class GSkillKM780Controller
{
public:
    GSkillKM780Controller
        (
        hid_device*         dev_cmd_handle,
        hid_device*         dev_ack_handle,
        const char*         path,
        uint16_t            release_number,
        std::string         dev_name
        );
    ~GSkillKM780Controller();

    std::string GetDeviceLocation();
    std::string GetDeviceName();
    std::string GetSerialString();
    std::string GetFirmwareVersion();

    void        SetDirectMode(bool enable);
    void        ReloadHardwareMode();
    void        SendDirectColors
                    (
                    const uint8_t   red_plane[GSKILL_KM780_LED_COUNT],
                    const uint8_t   green_plane[GSKILL_KM780_LED_COUNT],
                    const uint8_t   blue_plane[GSKILL_KM780_LED_COUNT]
                    );
    void        SetHardwareEffect
                    (
                    uint8_t                         hw_mode,
                    uint8_t                         brightness,
                    uint32_t                        speed,
                    uint8_t                         direction,
                    bool                            random_colors,
                    const std::vector<RGBColor>&    colors,
                    const uint8_t*                  bg_red,
                    const uint8_t*                  bg_green,
                    const uint8_t*                  bg_blue
                    );

private:
    hid_device*             dev_cmd;
    hid_device*             dev_ack;
    std::string             location;
    std::string             name;
    std::string             firmware_version;

    bool                    direct_mode_active;
    bool                    has_last_direct_frame;
    uint8_t                 last_red[GSKILL_KM780_LED_COUNT];
    uint8_t                 last_green[GSKILL_KM780_LED_COUNT];
    uint8_t                 last_blue[GSKILL_KM780_LED_COUNT];

    std::mutex              hid_mutex;

    std::mutex              frame_mutex;
    std::condition_variable frame_cv;
    std::atomic<uint64_t>   direct_epoch;
    uint64_t                pending_epoch;
    bool                    pending_valid;
    bool                    stop_worker;
    uint8_t                 pending_red[GSKILL_KM780_LED_COUNT];
    uint8_t                 pending_green[GSKILL_KM780_LED_COUNT];
    uint8_t                 pending_blue[GSKILL_KM780_LED_COUNT];
    std::thread             direct_worker_thread;

    void        DirectWorkerLoop();
    void        TransmitDirectFrameLocked
                    (
                    const uint8_t   red_plane[GSKILL_KM780_LED_COUNT],
                    const uint8_t   green_plane[GSKILL_KM780_LED_COUNT],
                    const uint8_t   blue_plane[GSKILL_KM780_LED_COUNT]
                    );
    void        CancelPendingDirectFrame();
    void        SetDirectModeLocked(bool enable);
    uint8_t     GetCurrentProfileLocked();

    bool        SendCommandLocked
                    (
                    uint8_t         command,
                    uint8_t         param2,
                    uint8_t         param3,
                    uint8_t         param4,
                    uint8_t         param5,
                    const uint8_t*  payload,
                    std::size_t     payload_size
                    );
    bool        QueryReportLocked
                    (
                    uint8_t         command,
                    uint8_t         param2,
                    uint8_t         param3,
                    uint8_t         param4,
                    uint8_t         param5,
                    uint8_t         out_report[GSKILL_KM780_PACKET_SIZE]
                    );
    void        FlushAckQueueLocked();
    bool        WaitForAckLocked(uint8_t command);
    bool        UpdateRippleBgLocked
                    (
                    uint8_t         profile,
                    uint8_t         bg_type,
                    const uint8_t   bg_red[GSKILL_KM780_LED_COUNT],
                    const uint8_t   bg_green[GSKILL_KM780_LED_COUNT],
                    const uint8_t   bg_blue[GSKILL_KM780_LED_COUNT]
                    );
};
