/*---------------------------------------------------------*\
| GSkillKM780Controller.cpp                                 |
|                                                           |
|   Driver for G.SKILL Ripjaws KM780 RGB keyboard           |
|                                                           |
|   MaySilence                                  07 Dec 2026 |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include "GSkillKM780Controller.h"
#include "LogManager.h"
#include "StringUtils.h"

using namespace std::chrono_literals;

GSkillKM780Controller::GSkillKM780Controller
    (
    hid_device*         dev_cmd_handle,
    hid_device*         dev_ack_handle,
    const char*         path,
    uint16_t            release_number,
    std::string         dev_name
    )
{
    dev_cmd             = dev_cmd_handle;
    dev_ack             = dev_ack_handle;
    location            = path;
    name                = dev_name;
    direct_mode_active  = false;

    char ver_buf[16];
    std::snprintf(ver_buf, sizeof(ver_buf), "%02X.%02X", (release_number >> 8) & 0xFF, release_number & 0xFF);
    firmware_version    = ver_buf;
}

GSkillKM780Controller::~GSkillKM780Controller()
{
    std::lock_guard<std::mutex> lock(hid_mutex);

    if(dev_ack)
    {
        hid_close(dev_ack);
        dev_ack = nullptr;
    }

    if(dev_cmd)
    {
        hid_close(dev_cmd);
        dev_cmd = nullptr;
    }
}

std::string GSkillKM780Controller::GetDeviceLocation()
{
    return("HID: " + location);
}

std::string GSkillKM780Controller::GetDeviceName()
{
    return(name);
}

std::string GSkillKM780Controller::GetFirmwareVersion()
{
    return(firmware_version);
}

std::string GSkillKM780Controller::GetSerialString()
{
    wchar_t serial_string[128];
    int ret = hid_get_serial_number_string(dev_cmd, serial_string, 128);

    if(ret != 0)
    {
        return("");
    }

    return(StringUtils::wstring_to_string(serial_string));
}

void GSkillKM780Controller::SetDirectMode(bool enable)
{
    std::lock_guard<std::mutex> lock(hid_mutex);
    SetDirectModeLocked(enable);
}

void GSkillKM780Controller::SetDirectModeLocked(bool enable)
{
    if(enable)
    {
        /*---------------------------------------------------------*\
        | Command 0x06 unlocks the top hotkey LEDs from firmware    |
        | indicator overrides; Command 0x14 switches the hardware   |
        | scanout loop to read directly from the pure-SRAM RGB      |
        | framebuffer updated by Command 0x13 (zero Flash writes).  |
        \*---------------------------------------------------------*/
        SendCommandLocked(GSKILL_KM780_CMD_HOTKEY_OVERRIDE, 0x01, nullptr, 0);
        SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_MODE, 0x01, nullptr, 0);
        direct_mode_active = true;
    }
    else
    {
        SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_MODE, 0x00, nullptr, 0);
        SendCommandLocked(GSKILL_KM780_CMD_HOTKEY_OVERRIDE, 0x00, nullptr, 0);
        direct_mode_active = false;
    }
}

void GSkillKM780Controller::SendDirectColors
    (
    const uint8_t   red_plane[GSKILL_KM780_LED_COUNT],
    const uint8_t   green_plane[GSKILL_KM780_LED_COUNT],
    const uint8_t   blue_plane[GSKILL_KM780_LED_COUNT]
    )
{
    std::lock_guard<std::mutex> lock(hid_mutex);

    if(!direct_mode_active)
    {
        SetDirectModeLocked(true);
    }

    /*---------------------------------------------------------*\
    | Command 0x13 writes 3 planar 144-byte (16x9) buffers:     |
    |   sub=0x01 -> Red staging SRAM                            |
    |   sub=0x02 -> Green staging SRAM                          |
    |   sub=0x03 -> Blue + atomic commit to live PWM SRAM       |
    \*---------------------------------------------------------*/
    SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_LEDS, 0x01, red_plane,   GSKILL_KM780_LED_COUNT);
    SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_LEDS, 0x02, green_plane, GSKILL_KM780_LED_COUNT);
    SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_LEDS, 0x03, blue_plane,  GSKILL_KM780_LED_COUNT);
}

void GSkillKM780Controller::FlushAckQueueLocked()
{
    if(!dev_ack)
    {
        return;
    }

    unsigned char discard_buf[64];

    for(int i = 0; i < 16; i++)
    {
        int read_len = hid_read_timeout(dev_ack, discard_buf, sizeof(discard_buf), 0);

        if(read_len <= 0)
        {
            break;
        }
    }
}

bool GSkillKM780Controller::WaitForAckLocked(uint8_t command)
{
    if(!dev_ack)
    {
        std::this_thread::sleep_for(8ms);
        return(true);
    }

    unsigned char   ack_buf[64];
    auto            deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(GSKILL_KM780_ACK_TIMEOUT_MS);

    while(std::chrono::steady_clock::now() < deadline)
    {
        int read_len = hid_read_timeout(dev_ack, ack_buf, sizeof(ack_buf), 50);

        if(read_len < 3)
        {
            continue;
        }

        /*---------------------------------------------------------*\
        | Handle optional leading 0x00 report ID if present on a    |
        | platform backend (9 bytes instead of 8 bytes).            |
        \*---------------------------------------------------------*/
        int offset = (read_len >= GSKILL_KM780_ACK_SIZE + 1 && ack_buf[0] == 0x00 && ack_buf[1] == 0x00 && ack_buf[2] != command && ack_buf[2] != 0x03) ? 1 : 0;

        if(read_len < offset + 3)
        {
            continue;
        }

        /*---------------------------------------------------------*\
        | Command 0x14 replies with [0x00, 0x03, 0xFF, enable, ...].|
        | All other commands reply with [0x00, 0x00, command, ...]. |
        \*---------------------------------------------------------*/
        if(command == GSKILL_KM780_CMD_SET_DIRECT_MODE)
        {
            if(ack_buf[offset + 0] == 0x00 && ack_buf[offset + 1] == 0x03 && ack_buf[offset + 2] == 0xFF)
            {
                return(true);
            }
        }
        else
        {
            if(ack_buf[offset + 0] == 0x00 && ack_buf[offset + 1] == 0x00 && ack_buf[offset + 2] == command)
            {
                return(true);
            }
        }
    }

    LOG_WARNING("[G.SKILL KM780] Timed out waiting for ACK for command 0x%02X", command);
    return(false);
}

bool GSkillKM780Controller::SendCommandLocked
    (
    uint8_t         command,
    uint8_t         param2,
    const uint8_t*  payload,
    std::size_t     payload_size
    )
{
    if(!dev_cmd)
    {
        return(false);
    }

    unsigned char usb_buf[GSKILL_KM780_PACKET_SIZE];
    std::memset(usb_buf, 0x00, sizeof(usb_buf));

    usb_buf[0] = GSKILL_KM780_REPORT_ID;
    usb_buf[1] = command;
    usb_buf[2] = param2;

    if(payload && payload_size > 0)
    {
        std::size_t copy_len = payload_size;
        if(copy_len > GSKILL_KM780_PACKET_SIZE - GSKILL_KM780_PAYLOAD_OFFSET)
        {
            copy_len = GSKILL_KM780_PACKET_SIZE - GSKILL_KM780_PAYLOAD_OFFSET;
        }
        std::memcpy(&usb_buf[GSKILL_KM780_PAYLOAD_OFFSET], payload, copy_len);
    }

    FlushAckQueueLocked();

    int ret = hid_send_feature_report(dev_cmd, usb_buf, sizeof(usb_buf));

    if(ret < 0)
    {
        LOG_WARNING("[G.SKILL KM780] hid_send_feature_report failed for cmd 0x%02X (ret=%d)", command, ret);
        return(false);
    }

    return(WaitForAckLocked(command));
}
