/*---------------------------------------------------------*\
| GSkillKM780Controller.h                                   |
|                                                           |
|   Driver for G.SKILL Ripjaws KM780 RGB keyboard           |
|                                                           |
|   MaySilence                                  07 Dec 2026 |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#pragma once

#include <cstdint>
#include <mutex>
#include <string>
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
#define GSKILL_KM780_ACK_SIZE                   8
#define GSKILL_KM780_LED_COUNT                  144
#define GSKILL_KM780_ACK_TIMEOUT_MS             200

/*---------------------------------------------------------*\
| Firmware HID Feature Report Commands (Report ID 0x07)     |
\*---------------------------------------------------------*/
enum
{
    GSKILL_KM780_CMD_HOTKEY_OVERRIDE            = 0x06, /* 1 = allow direct control of top hotkeys */
    GSKILL_KM780_CMD_SET_DIRECT_LEDS            = 0x13, /* Pure-SRAM 3x144B R/G/B framebuffer write */
    GSKILL_KM780_CMD_SET_DIRECT_MODE            = 0x14, /* 1 = live SRAM Direct mode, 0 = onboard   */
    GSKILL_KM780_CMD_GET_CURRENT_PROFILE        = 0x81, /* Read active onboard profile (1..3)       */
};

/*---------------------------------------------------------*\
| OpenRGB Controller Modes                                  |
\*---------------------------------------------------------*/
enum
{
    GSKILL_KM780_MODE_DIRECT                    = 0x00,
    GSKILL_KM780_MODE_STATIC                    = 0x01,
    GSKILL_KM780_MODE_HARDWARE                  = 0x02,
};

enum
{
    GSKILL_KM780_BRIGHTNESS_MIN                 = 0,
    GSKILL_KM780_BRIGHTNESS_MAX                 = 100,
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
    void        SendDirectColors
                    (
                    const uint8_t   red_plane[GSKILL_KM780_LED_COUNT],
                    const uint8_t   green_plane[GSKILL_KM780_LED_COUNT],
                    const uint8_t   blue_plane[GSKILL_KM780_LED_COUNT]
                    );

private:
    hid_device*             dev_cmd;
    hid_device*             dev_ack;
    std::string             location;
    std::string             name;
    std::string             firmware_version;
    bool                    direct_mode_active;
    std::mutex              hid_mutex;

    void        SetDirectModeLocked(bool enable);
    bool        SendCommandLocked
                    (
                    uint8_t         command,
                    uint8_t         param2,
                    const uint8_t*  payload,
                    std::size_t     payload_size
                    );
    void        FlushAckQueueLocked();
    bool        WaitForAckLocked(uint8_t command);
};
