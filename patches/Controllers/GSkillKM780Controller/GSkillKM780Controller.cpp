/*---------------------------------------------------------*\
| GSkillKM780Controller.cpp                                 |
|                                                           |
|   Driver for G.SKILL Ripjaws KM780 RGB keyboard           |
|                                                           |
|   MaySilence                                  08 Dec 2026 |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "GSkillKM780Controller.h"
#include "LogManager.h"
#include "StringUtils.h"

using namespace std::chrono_literals;

/*---------------------------------------------------------*\
| Smooth HSV -> RGB helper for 23/24-step hardware palettes |
\*---------------------------------------------------------*/
static uint8_t km780_clamp_u8(int v)
{
    if(v < 0)   return(0);
    if(v > 255) return(255);
    return((uint8_t)v);
}

static void km780_hsv_to_rgb(float hue_deg, float sat, float val, uint8_t& r, uint8_t& g, uint8_t& b)
{
    float h = std::fmod(hue_deg, 360.0f);
    if(h < 0.0f)
    {
        h += 360.0f;
    }

    float c = val * sat;
    float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = val - c;

    float rf = 0.0f, gf = 0.0f, bf = 0.0f;

    if(h < 60.0f)       { rf = c; gf = x; bf = 0; }
    else if(h < 120.0f) { rf = x; gf = c; bf = 0; }
    else if(h < 180.0f) { rf = 0; gf = c; bf = x; }
    else if(h < 240.0f) { rf = 0; gf = x; bf = c; }
    else if(h < 300.0f) { rf = x; gf = 0; bf = c; }
    else                { rf = c; gf = 0; bf = x; }

    r = km780_clamp_u8((int)std::lround((rf + m) * 255.0f));
    g = km780_clamp_u8((int)std::lround((gf + m) * 255.0f));
    b = km780_clamp_u8((int)std::lround((bf + m) * 255.0f));
}

static const uint8_t km780_default_6_colors[6][3] =
{
    { 255,   0,   0 },
    { 255, 255,   0 },
    {   0, 255,   0 },
    {   0, 255, 255 },
    {   0,   0, 255 },
    { 255,   0, 255 },
};

static void write_u32_le(uint8_t* dst, uint32_t value)
{
    dst[0] = (uint8_t)(value & 0xFF);
    dst[1] = (uint8_t)((value >> 8) & 0xFF);
    dst[2] = (uint8_t)((value >> 16) & 0xFF);
    dst[3] = (uint8_t)((value >> 24) & 0xFF);
}

GSkillKM780Controller::GSkillKM780Controller
    (
    hid_device*         dev_cmd_handle,
    hid_device*         dev_ack_handle,
    const char*         path,
    uint16_t            release_number,
    std::string         dev_name
    )
{
    dev_cmd                 = dev_cmd_handle;
    dev_ack                 = dev_ack_handle;
    location                = path;
    name                    = dev_name;
    direct_mode_active      = false;
    has_last_direct_frame   = false;
    pending_valid           = false;
    stop_worker             = false;

    std::memset(last_red,      0x00, sizeof(last_red));
    std::memset(last_green,    0x00, sizeof(last_green));
    std::memset(last_blue,     0x00, sizeof(last_blue));
    std::memset(pending_red,   0x00, sizeof(pending_red));
    std::memset(pending_green, 0x00, sizeof(pending_green));
    std::memset(pending_blue,  0x00, sizeof(pending_blue));

    char ver_buf[16];
    std::snprintf(ver_buf, sizeof(ver_buf), "%02X.%02X", (release_number >> 8) & 0xFF, release_number & 0xFF);
    firmware_version        = ver_buf;

    direct_worker_thread    = std::thread(&GSkillKM780Controller::DirectWorkerLoop, this);
}

GSkillKM780Controller::~GSkillKM780Controller()
{
    {
        std::lock_guard<std::mutex> lock(frame_mutex);
        stop_worker = true;
    }
    frame_cv.notify_all();

    if(direct_worker_thread.joinable())
    {
        direct_worker_thread.join();
    }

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
    std::lock_guard<std::mutex> lock(hid_mutex);

    wchar_t serial_string[128];
    int ret = hid_get_serial_number_string(dev_cmd, serial_string, 128);

    if(ret != 0)
    {
        return("");
    }

    return(StringUtils::wstring_to_string(serial_string));
}

void GSkillKM780Controller::CancelPendingDirectFrame()
{
    std::lock_guard<std::mutex> lock(frame_mutex);
    pending_valid = false;
}

void GSkillKM780Controller::SetDirectMode(bool enable)
{
    if(!enable)
    {
        CancelPendingDirectFrame();
    }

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
        if(!direct_mode_active)
        {
            SendCommandLocked(GSKILL_KM780_CMD_HOTKEY_OVERRIDE, 0x01, 0x00, 0x00, 0x00, nullptr, 0);
            SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_MODE, 0x01, 0x00, 0x00, 0x00, nullptr, 0);
            direct_mode_active      = true;
            has_last_direct_frame   = false;
        }
    }
    else
    {
        SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_MODE, 0x00, 0x00, 0x00, 0x00, nullptr, 0);
        SendCommandLocked(GSKILL_KM780_CMD_HOTKEY_OVERRIDE, 0x00, 0x00, 0x00, 0x00, nullptr, 0);
        direct_mode_active      = false;
        has_last_direct_frame   = false;
    }
}

void GSkillKM780Controller::ReloadHardwareMode()
{
    CancelPendingDirectFrame();

    std::lock_guard<std::mutex> lock(hid_mutex);

    SetDirectModeLocked(false);

    /*---------------------------------------------------------*\
    | Firmware 0x4B7E skips all SPI Flash writes when param3!=0 |
    | for command 0x08 and immediately sets the mode-reload     |
    | flag [0x10000260+6]=1 -> BL 0x8E50, cleanly restoring the |
    | active onboard profile lighting with zero Flash wear.     |
    \*---------------------------------------------------------*/
    uint8_t profile = GetCurrentProfileLocked();
    SendCommandLocked(GSKILL_KM780_CMD_SET_EFFECT_DB, profile, 0xFF, 0x00, 0x00, nullptr, 0);
}

void GSkillKM780Controller::SendDirectColors
    (
    const uint8_t   red_plane[GSKILL_KM780_LED_COUNT],
    const uint8_t   green_plane[GSKILL_KM780_LED_COUNT],
    const uint8_t   blue_plane[GSKILL_KM780_LED_COUNT]
    )
{
    {
        std::lock_guard<std::mutex> lock(frame_mutex);
        std::memcpy(pending_red,   red_plane,   GSKILL_KM780_LED_COUNT);
        std::memcpy(pending_green, green_plane, GSKILL_KM780_LED_COUNT);
        std::memcpy(pending_blue,  blue_plane,  GSKILL_KM780_LED_COUNT);
        pending_valid = true;
    }
    frame_cv.notify_one();
}

void GSkillKM780Controller::DirectWorkerLoop()
{
    auto next_send_time = std::chrono::steady_clock::now();

    while(true)
    {
        uint8_t local_red[GSKILL_KM780_LED_COUNT];
        uint8_t local_green[GSKILL_KM780_LED_COUNT];
        uint8_t local_blue[GSKILL_KM780_LED_COUNT];
        bool    should_exit = false;

        {
            std::unique_lock<std::mutex> lock(frame_mutex);
            frame_cv.wait(lock, [this]() { return pending_valid || stop_worker; });

            if(!pending_valid && stop_worker)
            {
                break;
            }

            /*---------------------------------------------------------*\
            | Pace continuous streams so SysTick gets clean 111 Hz LED  |
            | refresh windows; any frames arriving during the wait are  |
            | coalesced into the latest pending buffer automatically.   |
            \*---------------------------------------------------------*/
            auto now = std::chrono::steady_clock::now();
            if(!stop_worker && now < next_send_time)
            {
                frame_cv.wait_until(lock, next_send_time, [this]() { return stop_worker; });
            }

            if(!pending_valid)
            {
                if(stop_worker)
                {
                    break;
                }
                continue;
            }

            std::memcpy(local_red,   pending_red,   GSKILL_KM780_LED_COUNT);
            std::memcpy(local_green, pending_green, GSKILL_KM780_LED_COUNT);
            std::memcpy(local_blue,  pending_blue,  GSKILL_KM780_LED_COUNT);
            pending_valid   = false;
            should_exit     = stop_worker;
        }

        auto frame_start = std::chrono::steady_clock::now();

        {
            std::lock_guard<std::mutex> hid_lock(hid_mutex);
            TransmitDirectFrameLocked(local_red, local_green, local_blue);
        }

        auto frame_end  = std::chrono::steady_clock::now();
        auto min_target = frame_start + std::chrono::milliseconds(GSKILL_KM780_MIN_FRAME_INTERVAL_MS);
        auto tail_gap   = frame_end   + std::chrono::milliseconds(20);
        next_send_time  = (min_target > tail_gap) ? min_target : tail_gap;

        if(should_exit)
        {
            break;
        }
    }
}

void GSkillKM780Controller::TransmitDirectFrameLocked
    (
    const uint8_t   red_plane[GSKILL_KM780_LED_COUNT],
    const uint8_t   green_plane[GSKILL_KM780_LED_COUNT],
    const uint8_t   blue_plane[GSKILL_KM780_LED_COUNT]
    )
{
    if(!direct_mode_active)
    {
        SetDirectModeLocked(true);
    }

    /*---------------------------------------------------------*\
    | Exact-frame deduplication: skip USB completely when the   |
    | framebuffer is unchanged (eliminates idle flicker).       |
    \*---------------------------------------------------------*/
    if(has_last_direct_frame
       && std::memcmp(red_plane,   last_red,   GSKILL_KM780_LED_COUNT) == 0
       && std::memcmp(green_plane, last_green, GSKILL_KM780_LED_COUNT) == 0
       && std::memcmp(blue_plane,  last_blue,  GSKILL_KM780_LED_COUNT) == 0)
    {
        return;
    }

    /*---------------------------------------------------------*\
    | Command 0x13 staging SRAM (0x10000B10) persists across    |
    | frames for Red (sub=0x01) and Green (sub=0x02); Blue      |
    | (sub=0x03) commits all 3 planes atomically to live PWM.   |
    | Skipping unchanged R/G planes + inserting a 9 ms full     |
    | 9-row scan gap between packets dramatically cuts flicker. |
    \*---------------------------------------------------------*/
    bool send_red   = !has_last_direct_frame || (std::memcmp(red_plane,   last_red,   GSKILL_KM780_LED_COUNT) != 0);
    bool send_green = !has_last_direct_frame || (std::memcmp(green_plane, last_green, GSKILL_KM780_LED_COUNT) != 0);

    if(send_red)
    {
        SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_LEDS, 0x01, 0x00, 0x00, 0x00, red_plane, GSKILL_KM780_LED_COUNT);
        std::this_thread::sleep_for(std::chrono::milliseconds(GSKILL_KM780_INTER_PACKET_GAP_MS));
    }

    if(send_green)
    {
        SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_LEDS, 0x02, 0x00, 0x00, 0x00, green_plane, GSKILL_KM780_LED_COUNT);
        std::this_thread::sleep_for(std::chrono::milliseconds(GSKILL_KM780_INTER_PACKET_GAP_MS));
    }

    SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_LEDS, 0x03, 0x00, 0x00, 0x00, blue_plane, GSKILL_KM780_LED_COUNT);

    std::memcpy(last_red,   red_plane,   GSKILL_KM780_LED_COUNT);
    std::memcpy(last_green, green_plane, GSKILL_KM780_LED_COUNT);
    std::memcpy(last_blue,  blue_plane,  GSKILL_KM780_LED_COUNT);
    has_last_direct_frame = true;
}

uint8_t GSkillKM780Controller::GetCurrentProfileLocked()
{
    uint8_t report[GSKILL_KM780_PACKET_SIZE];
    if(QueryReportLocked(GSKILL_KM780_CMD_GET_CURRENT_PROFILE, 0x00, 0x00, 0x00, 0x00, report))
    {
        uint8_t profile = report[2];
        if(profile >= 1 && profile <= 3)
        {
            return(profile);
        }
    }

    return(1);
}

bool GSkillKM780Controller::UpdateRippleBgLocked
    (
    uint8_t         profile,
    uint8_t         bg_type,
    const uint8_t   bg_red[GSKILL_KM780_LED_COUNT],
    const uint8_t   bg_green[GSKILL_KM780_LED_COUNT],
    const uint8_t   bg_blue[GSKILL_KM780_LED_COUNT]
    )
{
    uint8_t cur_r[GSKILL_KM780_PACKET_SIZE];
    uint8_t cur_g[GSKILL_KM780_PACKET_SIZE];
    uint8_t cur_b[GSKILL_KM780_PACKET_SIZE];

    bool read_ok = QueryReportLocked(GSKILL_KM780_CMD_GET_RIPPLE_BG, profile, 0x00, 0x01, bg_type, cur_r)
                && QueryReportLocked(GSKILL_KM780_CMD_GET_RIPPLE_BG, profile, 0x00, 0x02, bg_type, cur_g)
                && QueryReportLocked(GSKILL_KM780_CMD_GET_RIPPLE_BG, profile, 0x00, 0x03, bg_type, cur_b);

    if(read_ok
       && std::memcmp(&cur_r[GSKILL_KM780_PAYLOAD_OFFSET], bg_red,   GSKILL_KM780_LED_COUNT) == 0
       && std::memcmp(&cur_g[GSKILL_KM780_PAYLOAD_OFFSET], bg_green, GSKILL_KM780_LED_COUNT) == 0
       && std::memcmp(&cur_b[GSKILL_KM780_PAYLOAD_OFFSET], bg_blue,  GSKILL_KM780_LED_COUNT) == 0)
    {
        return(false);
    }

    SendCommandLocked(GSKILL_KM780_CMD_SET_RIPPLE_BG, profile, 0x00, 0x01, bg_type, bg_red,   GSKILL_KM780_LED_COUNT);
    SendCommandLocked(GSKILL_KM780_CMD_SET_RIPPLE_BG, profile, 0x00, 0x02, bg_type, bg_green, GSKILL_KM780_LED_COUNT);
    SendCommandLocked(GSKILL_KM780_CMD_SET_RIPPLE_BG, profile, 0x00, 0x03, bg_type, bg_blue,  GSKILL_KM780_LED_COUNT);
    return(true);
}

void GSkillKM780Controller::SetHardwareEffect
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
    )
{
    CancelPendingDirectFrame();

    std::lock_guard<std::mutex> lock(hid_mutex);

    if(direct_mode_active)
    {
        SetDirectModeLocked(false);
    }

    const uint8_t profile   = GetCurrentProfileLocked();
    const uint8_t hw_bright = (brightness > GSKILL_KM780_HW_BRIGHTNESS_MAX) ? (uint8_t)GSKILL_KM780_HW_BRIGHTNESS_MAX : brightness;

    /*---------------------------------------------------------*\
    | 1. Read-Modify-Write Profile Info (0x82 -> 0x02) so the   |
    |    user's keymap (payload[112..255]) & macros stay intact.|
    \*---------------------------------------------------------*/
    uint8_t prof_report[GSKILL_KM780_PACKET_SIZE];
    if(!QueryReportLocked(GSKILL_KM780_CMD_GET_PROFILE_INFO, profile, 0x00, 0x00, 0x00, prof_report))
    {
        LOG_WARNING("[G.SKILL KM780] Failed to read profile %u info; aborting hardware mode change", profile);
        return;
    }

    uint8_t orig_prof[GSKILL_KM780_PAYLOAD_SIZE];
    uint8_t new_prof[GSKILL_KM780_PAYLOAD_SIZE];
    std::memcpy(orig_prof, &prof_report[GSKILL_KM780_PAYLOAD_OFFSET], GSKILL_KM780_PAYLOAD_SIZE);

    /*---------------------------------------------------------*\
    | Sanity-check profile header (0x10000DD1 is always 0x01)   |
    | so an external HID writer racing on the shared 264-byte   |
    | firmware report buffer can never corrupt user keymaps.    |
    \*---------------------------------------------------------*/
    if(orig_prof[0] != 0x01)
    {
        LOG_WARNING("[G.SKILL KM780] Unexpected profile %u header byte 0x%02X; aborting hardware mode write to protect keymap", profile, orig_prof[0]);
        return;
    }

    std::memcpy(new_prof,  orig_prof,                                 GSKILL_KM780_PAYLOAD_SIZE);

    new_prof[2] = hw_mode;      /* 0x10000DD3: Sub-slot 0 active effect mode */
    new_prof[3] = hw_bright;    /* 0x10000DD4: Hardware brightness (0..4)    */

    bool triggered_reload = false;

    /*---------------------------------------------------------*\
    | 2. Update effect-specific palette / background databases  |
    |    using Read-Compare-Skip to avoid unnecessary Flash     |
    |    sector erases.                                         |
    \*---------------------------------------------------------*/
    if(hw_mode == GSKILL_KM780_HW_MODE_WAVE
       || hw_mode == GSKILL_KM780_HW_MODE_RIPPLE
       || hw_mode == GSKILL_KM780_HW_MODE_REACTIVE
       || hw_mode == GSKILL_KM780_HW_MODE_BREATHING)
    {
        uint8_t db_report[GSKILL_KM780_PACKET_SIZE];
        uint8_t orig_db[GSKILL_KM780_PAYLOAD_SIZE];
        uint8_t new_db[GSKILL_KM780_PAYLOAD_SIZE];

        if(!QueryReportLocked(GSKILL_KM780_CMD_GET_EFFECT_DB, profile, 0x00, 0x00, 0x00, db_report))
        {
            LOG_WARNING("[G.SKILL KM780] Failed to read effect DB for profile %u; aborting", profile);
            return;
        }
        std::memcpy(orig_db, &db_report[GSKILL_KM780_PAYLOAD_OFFSET], GSKILL_KM780_PAYLOAD_SIZE);
        std::memcpy(new_db, orig_db, sizeof(new_db));

        if(hw_mode == GSKILL_KM780_HW_MODE_WAVE)
        {
            new_prof[4] = direction;    /* 0x10000DD5: Wave direction (0..4) */
            write_u32_le(&new_prof[7], speed);

            for(int i = 0; i < 23; i++)
            {
                uint8_t r = 0, g = 0, b = 0;
                if(random_colors || colors.empty())
                {
                    km780_hsv_to_rgb((360.0f * i) / 23.0f, 1.0f, 1.0f, r, g, b);
                }
                else if(colors.size() == 1)
                {
                    float phase = 0.5f - 0.5f * std::cos((2.0f * 3.14159265f * i) / 23.0f);
                    r = (uint8_t)std::lround(RGBGetRValue(colors[0]) * phase);
                    g = (uint8_t)std::lround(RGBGetGValue(colors[0]) * phase);
                    b = (uint8_t)std::lround(RGBGetBValue(colors[0]) * phase);
                }
                else
                {
                    float phase = 0.5f - 0.5f * std::cos((2.0f * 3.14159265f * i) / 23.0f);
                    r = (uint8_t)std::lround(RGBGetRValue(colors[0]) * (1.0f - phase) + RGBGetRValue(colors[1]) * phase);
                    g = (uint8_t)std::lround(RGBGetGValue(colors[0]) * (1.0f - phase) + RGBGetGValue(colors[1]) * phase);
                    b = (uint8_t)std::lround(RGBGetBValue(colors[0]) * (1.0f - phase) + RGBGetBValue(colors[1]) * phase);
                }
                new_db[0x00 + i] = r;
                new_db[0x17 + i] = g;
                new_db[0x2E + i] = b;
            }
        }
        else if(hw_mode == GSKILL_KM780_HW_MODE_RIPPLE || hw_mode == GSKILL_KM780_HW_MODE_REACTIVE)
        {
            if(hw_mode == GSKILL_KM780_HW_MODE_RIPPLE)
            {
                write_u32_le(&new_prof[19], speed);
            }
            else
            {
                write_u32_le(&new_prof[31], speed);
            }

            /* Ripple/Reactive 24-entry palette: R=0x45..0x5C, G=0x5D..0x74, B=0x75..0x8C */
            for(int i = 0; i < 24; i++)
            {
                uint8_t r = 0, g = 0, b = 0;
                if(random_colors || colors.empty())
                {
                    km780_hsv_to_rgb((360.0f * i) / 24.0f, 1.0f, 1.0f, r, g, b);
                }
                else
                {
                    RGBColor c = colors[i % colors.size()];
                    r = RGBGetRValue(c);
                    g = RGBGetGValue(c);
                    b = RGBGetBValue(c);
                }
                new_db[0x45 + i] = r;
                new_db[0x5D + i] = g;
                new_db[0x75 + i] = b;
            }

            if(bg_red && bg_green && bg_blue)
            {
                uint8_t bg_type = (hw_mode == GSKILL_KM780_HW_MODE_RIPPLE) ? 0x00 : 0x01;
                if(UpdateRippleBgLocked(profile, bg_type, bg_red, bg_green, bg_blue))
                {
                    triggered_reload = true;
                }
            }
        }
        else if(hw_mode == GSKILL_KM780_HW_MODE_BREATHING)
        {
            write_u32_le(&new_prof[43], speed);

            /* Breathing 23-entry palette: R=0x90..0xA6, G=0xA7..0xBD, B=0xBE..0xD4 */
            uint8_t count = 6;
            if(random_colors || colors.empty())
            {
                count = 6;
                for(int i = 0; i < 6; i++)
                {
                    new_db[0x90 + i] = km780_default_6_colors[i][0];
                    new_db[0xA7 + i] = km780_default_6_colors[i][1];
                    new_db[0xBE + i] = km780_default_6_colors[i][2];
                }
            }
            else
            {
                count = (colors.size() > 23) ? 23 : (uint8_t)colors.size();
                for(int i = 0; i < count; i++)
                {
                    new_db[0x90 + i] = RGBGetRValue(colors[i]);
                    new_db[0xA7 + i] = RGBGetGValue(colors[i]);
                    new_db[0xBE + i] = RGBGetBValue(colors[i]);
                }
            }
            new_prof[67] = count; /* 0x10000E14: Breathing color count */
        }

        if(std::memcmp(orig_db, new_db, GSKILL_KM780_PAYLOAD_SIZE) != 0)
        {
            /* Note: CMD 0x08 write requires param3=0x00 and param4=slot (0) */
            SendCommandLocked(GSKILL_KM780_CMD_SET_EFFECT_DB, profile, 0x00, 0x00, 0x00, new_db, GSKILL_KM780_PAYLOAD_SIZE);
            triggered_reload = true;
        }
    }
    else if(hw_mode == GSKILL_KM780_HW_MODE_CYCLE
            || hw_mode == GSKILL_KM780_HW_MODE_CHANGELING
            || hw_mode == GSKILL_KM780_HW_MODE_CHECKPOINT)
    {
        uint8_t extra_report[GSKILL_KM780_PACKET_SIZE];
        uint8_t orig_extra[GSKILL_KM780_PAYLOAD_SIZE];
        uint8_t new_extra[GSKILL_KM780_PAYLOAD_SIZE];

        if(!QueryReportLocked(GSKILL_KM780_CMD_GET_EXTRA_EFFECT_DB, profile, 0x00, 0x00, 0x00, extra_report))
        {
            LOG_WARNING("[G.SKILL KM780] Failed to read extra effect DB for profile %u; aborting", profile);
            return;
        }
        std::memcpy(orig_extra, &extra_report[GSKILL_KM780_PAYLOAD_OFFSET], GSKILL_KM780_PAYLOAD_SIZE);
        std::memcpy(new_extra, orig_extra, sizeof(new_extra));

        uint8_t count = (random_colors || colors.empty()) ? 6 : ((colors.size() > 23) ? 23 : (uint8_t)colors.size());
        uint8_t spd   = (speed > 255) ? 255 : (uint8_t)speed;

        std::size_t r_off = 0x90, g_off = 0xA7, b_off = 0xBE;
        if(hw_mode == GSKILL_KM780_HW_MODE_CYCLE)
        {
            new_extra[0x8E] = count;
            new_extra[0x8F] = spd;
            r_off = 0x90; g_off = 0xA7; b_off = 0xBE;
        }
        else if(hw_mode == GSKILL_KM780_HW_MODE_CHANGELING)
        {
            new_extra[0x00] = count;
            new_extra[0x01] = spd;
            r_off = 0x02; g_off = 0x19; b_off = 0x30;
        }
        else
        {
            new_extra[0x47] = spd;
            new_extra[0x48] = count;
            r_off = 0x49; g_off = 0x60; b_off = 0x77;
        }

        for(int i = 0; i < count; i++)
        {
            if(random_colors || colors.empty())
            {
                new_extra[r_off + i] = km780_default_6_colors[i % 6][0];
                new_extra[g_off + i] = km780_default_6_colors[i % 6][1];
                new_extra[b_off + i] = km780_default_6_colors[i % 6][2];
            }
            else
            {
                new_extra[r_off + i] = RGBGetRValue(colors[i]);
                new_extra[g_off + i] = RGBGetGValue(colors[i]);
                new_extra[b_off + i] = RGBGetBValue(colors[i]);
            }
        }

        if(std::memcmp(orig_extra, new_extra, GSKILL_KM780_PAYLOAD_SIZE) != 0)
        {
            SendCommandLocked(GSKILL_KM780_CMD_SET_EXTRA_EFFECT_DB, profile, 0x00, 0x00, 0x00, new_extra, GSKILL_KM780_PAYLOAD_SIZE);
            triggered_reload = true;
        }
    }
    else if(hw_mode == GSKILL_KM780_HW_MODE_RAIN)
    {
        uint8_t rain_report[GSKILL_KM780_PACKET_SIZE];
        uint8_t orig_rain[GSKILL_KM780_PAYLOAD_SIZE];
        uint8_t new_rain[GSKILL_KM780_PAYLOAD_SIZE];

        if(!QueryReportLocked(GSKILL_KM780_CMD_GET_RAIN_DB, profile, 0x00, 0x00, 0x00, rain_report))
        {
            LOG_WARNING("[G.SKILL KM780] Failed to read rain DB for profile %u; aborting", profile);
            return;
        }
        std::memcpy(orig_rain, &rain_report[GSKILL_KM780_PAYLOAD_OFFSET], GSKILL_KM780_PAYLOAD_SIZE);
        std::memcpy(new_rain, orig_rain, sizeof(new_rain));

        uint8_t count   = (random_colors || colors.empty()) ? 6 : ((colors.size() > 23) ? 23 : (uint8_t)colors.size());
        new_rain[0x00]  = count;
        new_rain[0x01]  = (speed < 1) ? 1 : ((speed > 255) ? 255 : (uint8_t)speed);
        new_rain[0x47]  = 0x00;
        new_rain[0x48]  = 0x06;

        for(int i = 0; i < count; i++)
        {
            if(random_colors || colors.empty())
            {
                new_rain[0x02 + i] = km780_default_6_colors[i % 6][0];
                new_rain[0x19 + i] = km780_default_6_colors[i % 6][1];
                new_rain[0x30 + i] = km780_default_6_colors[i % 6][2];
            }
            else
            {
                new_rain[0x02 + i] = RGBGetRValue(colors[i]);
                new_rain[0x19 + i] = RGBGetGValue(colors[i]);
                new_rain[0x30 + i] = RGBGetBValue(colors[i]);
            }
        }

        if(std::memcmp(orig_rain, new_rain, GSKILL_KM780_PAYLOAD_SIZE) != 0)
        {
            SendCommandLocked(GSKILL_KM780_CMD_SET_RAIN_DB, profile, 0x00, 0x00, 0x00, new_rain, GSKILL_KM780_PAYLOAD_SIZE);
            triggered_reload = true;
        }
    }

    /*---------------------------------------------------------*\
    | 3. Write updated Profile Info (0x02) if changed, or issue |
    |    zero-Flash RAM reload (0x08 param3=0xFF) if identical. |
    \*---------------------------------------------------------*/
    if(std::memcmp(orig_prof, new_prof, GSKILL_KM780_PAYLOAD_SIZE) != 0)
    {
        SendCommandLocked(GSKILL_KM780_CMD_SET_PROFILE_INFO, profile, 0x00, 0x00, 0x00, new_prof, GSKILL_KM780_PAYLOAD_SIZE);
    }
    else if(!triggered_reload)
    {
        SendCommandLocked(GSKILL_KM780_CMD_SET_EFFECT_DB, profile, 0xFF, 0x00, 0x00, nullptr, 0);
    }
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
        | Async mode-reload events [0x02, 0x04, ...] are skipped.   |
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
    uint8_t         param3,
    uint8_t         param4,
    uint8_t         param5,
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
    usb_buf[3] = param3;
    usb_buf[4] = param4;
    usb_buf[5] = param5;

    if(payload && payload_size > 0)
    {
        std::size_t copy_len = (payload_size > GSKILL_KM780_PAYLOAD_SIZE) ? (std::size_t)GSKILL_KM780_PAYLOAD_SIZE : payload_size;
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

bool GSkillKM780Controller::QueryReportLocked
    (
    uint8_t         command,
    uint8_t         param2,
    uint8_t         param3,
    uint8_t         param4,
    uint8_t         param5,
    uint8_t         out_report[GSKILL_KM780_PACKET_SIZE]
    )
{
    for(int attempt = 0; attempt < 3; attempt++)
    {
        if(!SendCommandLocked(command, param2, param3, param4, param5, nullptr, 0))
        {
            continue;
        }

        std::memset(out_report, 0x00, GSKILL_KM780_PACKET_SIZE);
        out_report[0] = GSKILL_KM780_REPORT_ID;

        int ret = hid_get_feature_report(dev_cmd, out_report, GSKILL_KM780_PACKET_SIZE);

        if(ret < GSKILL_KM780_PAYLOAD_OFFSET)
        {
            LOG_WARNING("[G.SKILL KM780] hid_get_feature_report failed for cmd 0x%02X (ret=%d)", command, ret);
            continue;
        }

        /*---------------------------------------------------------*\
        | Validate echoed report header (0x536C) to guard against   |
        | another process overwriting the shared firmware buffer    |
        | between our Set_Report and Get_Report calls.              |
        \*---------------------------------------------------------*/
        if(out_report[0] != GSKILL_KM780_REPORT_ID || out_report[1] != command)
        {
            LOG_WARNING("[G.SKILL KM780] Report header mismatch for cmd 0x%02X (got 0x%02X 0x%02X), retrying",
                        command, out_report[0], out_report[1]);
            continue;
        }

        if(command != GSKILL_KM780_CMD_GET_CURRENT_PROFILE
           && command != GSKILL_KM780_CMD_GET_DIRECT_MODE
           && out_report[2] != param2)
        {
            LOG_WARNING("[G.SKILL KM780] Profile echo mismatch for cmd 0x%02X (want %u, got %u), retrying",
                        command, param2, out_report[2]);
            continue;
        }

        return(true);
    }

    return(false);
}
/*---------------------------------------------------------*\
| GSkillKM780Controller.cpp                                 |
|                                                           |
|   Driver for G.SKILL Ripjaws KM780 RGB keyboard           |
|                                                           |
|   MaySilence                                  08 Dec 2026 |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "GSkillKM780Controller.h"
#include "LogManager.h"
#include "StringUtils.h"

using namespace std::chrono_literals;

/*---------------------------------------------------------*\
| Smooth HSV -> RGB helper for 23/24-step hardware palettes |
\*---------------------------------------------------------*/
static uint8_t km780_clamp_u8(int v)
{
    if(v < 0)   return(0);
    if(v > 255) return(255);
    return((uint8_t)v);
}

static void km780_hsv_to_rgb(float hue_deg, float sat, float val, uint8_t& r, uint8_t& g, uint8_t& b)
{
    float h = std::fmod(hue_deg, 360.0f);
    if(h < 0.0f)
    {
        h += 360.0f;
    }

    float c = val * sat;
    float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = val - c;

    float rf = 0.0f, gf = 0.0f, bf = 0.0f;

    if(h < 60.0f)       { rf = c; gf = x; bf = 0; }
    else if(h < 120.0f) { rf = x; gf = c; bf = 0; }
    else if(h < 180.0f) { rf = 0; gf = c; bf = x; }
    else if(h < 240.0f) { rf = 0; gf = x; bf = c; }
    else if(h < 300.0f) { rf = x; gf = 0; bf = c; }
    else                { rf = c; gf = 0; bf = x; }

    r = km780_clamp_u8((int)std::lround((rf + m) * 255.0f));
    g = km780_clamp_u8((int)std::lround((gf + m) * 255.0f));
    b = km780_clamp_u8((int)std::lround((bf + m) * 255.0f));
}

static const uint8_t km780_default_6_colors[6][3] =
{
    { 255,   0,   0 },
    { 255, 255,   0 },
    {   0, 255,   0 },
    {   0, 255, 255 },
    {   0,   0, 255 },
    { 255,   0, 255 },
};

static void write_u32_le(uint8_t* dst, uint32_t value)
{
    dst[0] = (uint8_t)(value & 0xFF);
    dst[1] = (uint8_t)((value >> 8) & 0xFF);
    dst[2] = (uint8_t)((value >> 16) & 0xFF);
    dst[3] = (uint8_t)((value >> 24) & 0xFF);
}

GSkillKM780Controller::GSkillKM780Controller
    (
    hid_device*         dev_cmd_handle,
    hid_device*         dev_ack_handle,
    const char*         path,
    uint16_t            release_number,
    std::string         dev_name
    )
{
    dev_cmd                 = dev_cmd_handle;
    dev_ack                 = dev_ack_handle;
    location                = path;
    name                    = dev_name;
    direct_mode_active      = false;
    has_last_direct_frame   = false;
    pending_valid           = false;
    stop_worker             = false;

    std::memset(last_red,      0x00, sizeof(last_red));
    std::memset(last_green,    0x00, sizeof(last_green));
    std::memset(last_blue,     0x00, sizeof(last_blue));
    std::memset(pending_red,   0x00, sizeof(pending_red));
    std::memset(pending_green, 0x00, sizeof(pending_green));
    std::memset(pending_blue,  0x00, sizeof(pending_blue));

    char ver_buf[16];
    std::snprintf(ver_buf, sizeof(ver_buf), "%02X.%02X", (release_number >> 8) & 0xFF, release_number & 0xFF);
    firmware_version        = ver_buf;

    direct_worker_thread    = std::thread(&GSkillKM780Controller::DirectWorkerLoop, this);
}

GSkillKM780Controller::~GSkillKM780Controller()
{
    {
        std::lock_guard<std::mutex> lock(frame_mutex);
        stop_worker = true;
    }
    frame_cv.notify_all();

    if(direct_worker_thread.joinable())
    {
        direct_worker_thread.join();
    }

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
    std::lock_guard<std::mutex> lock(hid_mutex);

    wchar_t serial_string[128];
    int ret = hid_get_serial_number_string(dev_cmd, serial_string, 128);

    if(ret != 0)
    {
        return("");
    }

    return(StringUtils::wstring_to_string(serial_string));
}

void GSkillKM780Controller::CancelPendingDirectFrame()
{
    std::lock_guard<std::mutex> lock(frame_mutex);
    pending_valid = false;
}

void GSkillKM780Controller::SetDirectMode(bool enable)
{
    if(!enable)
    {
        CancelPendingDirectFrame();
    }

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
        if(!direct_mode_active)
        {
            SendCommandLocked(GSKILL_KM780_CMD_HOTKEY_OVERRIDE, 0x01, 0x00, 0x00, 0x00, nullptr, 0);
            SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_MODE, 0x01, 0x00, 0x00, 0x00, nullptr, 0);
            direct_mode_active      = true;
            has_last_direct_frame   = false;
        }
    }
    else
    {
        SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_MODE, 0x00, 0x00, 0x00, 0x00, nullptr, 0);
        SendCommandLocked(GSKILL_KM780_CMD_HOTKEY_OVERRIDE, 0x00, 0x00, 0x00, 0x00, nullptr, 0);
        direct_mode_active      = false;
        has_last_direct_frame   = false;
    }
}

void GSkillKM780Controller::ReloadHardwareMode()
{
    CancelPendingDirectFrame();

    std::lock_guard<std::mutex> lock(hid_mutex);

    SetDirectModeLocked(false);

    /*---------------------------------------------------------*\
    | Firmware 0x4B7E skips all SPI Flash writes when param3!=0 |
    | for command 0x08 and immediately sets the mode-reload     |
    | flag [0x10000260+6]=1 -> BL 0x8E50, cleanly restoring the |
    | active onboard profile lighting with zero Flash wear.     |
    \*---------------------------------------------------------*/
    uint8_t profile = GetCurrentProfileLocked();
    SendCommandLocked(GSKILL_KM780_CMD_SET_EFFECT_DB, profile, 0xFF, 0x00, 0x00, nullptr, 0);
}

void GSkillKM780Controller::SendDirectColors
    (
    const uint8_t   red_plane[GSKILL_KM780_LED_COUNT],
    const uint8_t   green_plane[GSKILL_KM780_LED_COUNT],
    const uint8_t   blue_plane[GSKILL_KM780_LED_COUNT]
    )
{
    {
        std::lock_guard<std::mutex> lock(frame_mutex);
        std::memcpy(pending_red,   red_plane,   GSKILL_KM780_LED_COUNT);
        std::memcpy(pending_green, green_plane, GSKILL_KM780_LED_COUNT);
        std::memcpy(pending_blue,  blue_plane,  GSKILL_KM780_LED_COUNT);
        pending_valid = true;
    }
    frame_cv.notify_one();
}

void GSkillKM780Controller::DirectWorkerLoop()
{
    auto next_send_time = std::chrono::steady_clock::now();

    while(true)
    {
        uint8_t local_red[GSKILL_KM780_LED_COUNT];
        uint8_t local_green[GSKILL_KM780_LED_COUNT];
        uint8_t local_blue[GSKILL_KM780_LED_COUNT];
        bool    should_exit = false;

        {
            std::unique_lock<std::mutex> lock(frame_mutex);
            frame_cv.wait(lock, [this]() { return pending_valid || stop_worker; });

            if(!pending_valid && stop_worker)
            {
                break;
            }

            /*---------------------------------------------------------*\
            | Pace continuous streams so SysTick gets clean 111 Hz LED  |
            | refresh windows; any frames arriving during the wait are  |
            | coalesced into the latest pending buffer automatically.   |
            \*---------------------------------------------------------*/
            auto now = std::chrono::steady_clock::now();
            if(!stop_worker && now < next_send_time)
            {
                frame_cv.wait_until(lock, next_send_time, [this]() { return stop_worker; });
            }

            if(!pending_valid)
            {
                if(stop_worker)
                {
                    break;
                }
                continue;
            }

            std::memcpy(local_red,   pending_red,   GSKILL_KM780_LED_COUNT);
            std::memcpy(local_green, pending_green, GSKILL_KM780_LED_COUNT);
            std::memcpy(local_blue,  pending_blue,  GSKILL_KM780_LED_COUNT);
            pending_valid   = false;
            should_exit     = stop_worker;
        }

        auto frame_start = std::chrono::steady_clock::now();

        {
            std::lock_guard<std::mutex> hid_lock(hid_mutex);
            TransmitDirectFrameLocked(local_red, local_green, local_blue);
        }

        auto frame_end  = std::chrono::steady_clock::now();
        auto min_target = frame_start + std::chrono::milliseconds(GSKILL_KM780_MIN_FRAME_INTERVAL_MS);
        auto tail_gap   = frame_end   + std::chrono::milliseconds(20);
        next_send_time  = (min_target > tail_gap) ? min_target : tail_gap;

        if(should_exit)
        {
            break;
        }
    }
}

void GSkillKM780Controller::TransmitDirectFrameLocked
    (
    const uint8_t   red_plane[GSKILL_KM780_LED_COUNT],
    const uint8_t   green_plane[GSKILL_KM780_LED_COUNT],
    const uint8_t   blue_plane[GSKILL_KM780_LED_COUNT]
    )
{
    if(!direct_mode_active)
    {
        SetDirectModeLocked(true);
    }

    /*---------------------------------------------------------*\
    | Exact-frame deduplication: skip USB completely when the   |
    | framebuffer is unchanged (eliminates idle flicker).       |
    \*---------------------------------------------------------*/
    if(has_last_direct_frame
       && std::memcmp(red_plane,   last_red,   GSKILL_KM780_LED_COUNT) == 0
       && std::memcmp(green_plane, last_green, GSKILL_KM780_LED_COUNT) == 0
       && std::memcmp(blue_plane,  last_blue,  GSKILL_KM780_LED_COUNT) == 0)
    {
        return;
    }

    /*---------------------------------------------------------*\
    | Command 0x13 staging SRAM (0x10000B10) persists across    |
    | frames for Red (sub=0x01) and Green (sub=0x02); Blue      |
    | (sub=0x03) commits all 3 planes atomically to live PWM.   |
    | Skipping unchanged R/G planes + inserting a 9 ms full     |
    | 9-row scan gap between packets dramatically cuts flicker. |
    \*---------------------------------------------------------*/
    bool send_red   = !has_last_direct_frame || (std::memcmp(red_plane,   last_red,   GSKILL_KM780_LED_COUNT) != 0);
    bool send_green = !has_last_direct_frame || (std::memcmp(green_plane, last_green, GSKILL_KM780_LED_COUNT) != 0);

    if(send_red)
    {
        SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_LEDS, 0x01, 0x00, 0x00, 0x00, red_plane, GSKILL_KM780_LED_COUNT);
        std::this_thread::sleep_for(std::chrono::milliseconds(GSKILL_KM780_INTER_PACKET_GAP_MS));
    }

    if(send_green)
    {
        SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_LEDS, 0x02, 0x00, 0x00, 0x00, green_plane, GSKILL_KM780_LED_COUNT);
        std::this_thread::sleep_for(std::chrono::milliseconds(GSKILL_KM780_INTER_PACKET_GAP_MS));
    }

    SendCommandLocked(GSKILL_KM780_CMD_SET_DIRECT_LEDS, 0x03, 0x00, 0x00, 0x00, blue_plane, GSKILL_KM780_LED_COUNT);

    std::memcpy(last_red,   red_plane,   GSKILL_KM780_LED_COUNT);
    std::memcpy(last_green, green_plane, GSKILL_KM780_LED_COUNT);
    std::memcpy(last_blue,  blue_plane,  GSKILL_KM780_LED_COUNT);
    has_last_direct_frame = true;
}

uint8_t GSkillKM780Controller::GetCurrentProfileLocked()
{
    uint8_t report[GSKILL_KM780_PACKET_SIZE];
    if(QueryReportLocked(GSKILL_KM780_CMD_GET_CURRENT_PROFILE, 0x00, 0x00, 0x00, 0x00, report))
    {
        uint8_t profile = report[2];
        if(profile >= 1 && profile <= 3)
        {
            return(profile);
        }
    }

    return(1);
}

bool GSkillKM780Controller::UpdateRippleBgLocked
    (
    uint8_t         profile,
    uint8_t         bg_type,
    const uint8_t   bg_red[GSKILL_KM780_LED_COUNT],
    const uint8_t   bg_green[GSKILL_KM780_LED_COUNT],
    const uint8_t   bg_blue[GSKILL_KM780_LED_COUNT]
    )
{
    uint8_t cur_r[GSKILL_KM780_PACKET_SIZE];
    uint8_t cur_g[GSKILL_KM780_PACKET_SIZE];
    uint8_t cur_b[GSKILL_KM780_PACKET_SIZE];

    bool read_ok = QueryReportLocked(GSKILL_KM780_CMD_GET_RIPPLE_BG, profile, 0x00, 0x01, bg_type, cur_r)
                && QueryReportLocked(GSKILL_KM780_CMD_GET_RIPPLE_BG, profile, 0x00, 0x02, bg_type, cur_g)
                && QueryReportLocked(GSKILL_KM780_CMD_GET_RIPPLE_BG, profile, 0x00, 0x03, bg_type, cur_b);

    if(read_ok
       && std::memcmp(&cur_r[GSKILL_KM780_PAYLOAD_OFFSET], bg_red,   GSKILL_KM780_LED_COUNT) == 0
       && std::memcmp(&cur_g[GSKILL_KM780_PAYLOAD_OFFSET], bg_green, GSKILL_KM780_LED_COUNT) == 0
       && std::memcmp(&cur_b[GSKILL_KM780_PAYLOAD_OFFSET], bg_blue,  GSKILL_KM780_LED_COUNT) == 0)
    {
        return(false);
    }

    SendCommandLocked(GSKILL_KM780_CMD_SET_RIPPLE_BG, profile, 0x00, 0x01, bg_type, bg_red,   GSKILL_KM780_LED_COUNT);
    SendCommandLocked(GSKILL_KM780_CMD_SET_RIPPLE_BG, profile, 0x00, 0x02, bg_type, bg_green, GSKILL_KM780_LED_COUNT);
    SendCommandLocked(GSKILL_KM780_CMD_SET_RIPPLE_BG, profile, 0x00, 0x03, bg_type, bg_blue,  GSKILL_KM780_LED_COUNT);
    return(true);
}

void GSkillKM780Controller::SetHardwareEffect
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
    )
{
    CancelPendingDirectFrame();

    std::lock_guard<std::mutex> lock(hid_mutex);

    if(direct_mode_active)
    {
        SetDirectModeLocked(false);
    }

    const uint8_t profile   = GetCurrentProfileLocked();
    const uint8_t hw_bright = (brightness > GSKILL_KM780_HW_BRIGHTNESS_MAX) ? (uint8_t)GSKILL_KM780_HW_BRIGHTNESS_MAX : brightness;

    /*---------------------------------------------------------*\
    | 1. Read-Modify-Write Profile Info (0x82 -> 0x02) so the   |
    |    user's keymap (payload[112..255]) & macros stay intact.|
    \*---------------------------------------------------------*/
    uint8_t prof_report[GSKILL_KM780_PACKET_SIZE];
    if(!QueryReportLocked(GSKILL_KM780_CMD_GET_PROFILE_INFO, profile, 0x00, 0x00, 0x00, prof_report))
    {
        LOG_WARNING("[G.SKILL KM780] Failed to read profile %u info; aborting hardware mode change", profile);
        return;
    }

    uint8_t orig_prof[GSKILL_KM780_PAYLOAD_SIZE];
    uint8_t new_prof[GSKILL_KM780_PAYLOAD_SIZE];
    std::memcpy(orig_prof, &prof_report[GSKILL_KM780_PAYLOAD_OFFSET], GSKILL_KM780_PAYLOAD_SIZE);
    std::memcpy(new_prof,  orig_prof,                                 GSKILL_KM780_PAYLOAD_SIZE);

    new_prof[2] = hw_mode;      /* 0x10000DD3: Sub-slot 0 active effect mode */
    new_prof[3] = hw_bright;    /* 0x10000DD4: Hardware brightness (0..4)    */

    bool triggered_reload = false;

    /*---------------------------------------------------------*\
    | 2. Update effect-specific palette / background databases  |
    |    using Read-Compare-Skip to avoid unnecessary Flash     |
    |    sector erases.                                         |
    \*---------------------------------------------------------*/
    if(hw_mode == GSKILL_KM780_HW_MODE_WAVE
       || hw_mode == GSKILL_KM780_HW_MODE_RIPPLE
       || hw_mode == GSKILL_KM780_HW_MODE_REACTIVE
       || hw_mode == GSKILL_KM780_HW_MODE_BREATHING)
    {
        uint8_t db_report[GSKILL_KM780_PACKET_SIZE];
        uint8_t orig_db[GSKILL_KM780_PAYLOAD_SIZE];
        uint8_t new_db[GSKILL_KM780_PAYLOAD_SIZE];

        if(QueryReportLocked(GSKILL_KM780_CMD_GET_EFFECT_DB, profile, 0x00, 0x00, 0x00, db_report))
        {
            std::memcpy(orig_db, &db_report[GSKILL_KM780_PAYLOAD_OFFSET], GSKILL_KM780_PAYLOAD_SIZE);
        }
        else
        {
            std::memset(orig_db, 0x00, sizeof(orig_db));
        }
        std::memcpy(new_db, orig_db, sizeof(new_db));

        if(hw_mode == GSKILL_KM780_HW_MODE_WAVE)
        {
            new_prof[4] = direction;    /* 0x10000DD5: Wave direction (0..4) */
            write_u32_le(&new_prof[7], speed);

            for(int i = 0; i < 23; i++)
            {
                uint8_t r = 0, g = 0, b = 0;
                if(random_colors || colors.empty())
                {
                    km780_hsv_to_rgb((360.0f * i) / 23.0f, 1.0f, 1.0f, r, g, b);
                }
                else if(colors.size() == 1)
                {
                    float phase = 0.5f - 0.5f * std::cos((2.0f * 3.14159265f * i) / 23.0f);
                    r = (uint8_t)std::lround(RGBGetRValue(colors[0]) * phase);
                    g = (uint8_t)std::lround(RGBGetGValue(colors[0]) * phase);
                    b = (uint8_t)std::lround(RGBGetBValue(colors[0]) * phase);
                }
                else
                {
                    float phase = 0.5f - 0.5f * std::cos((2.0f * 3.14159265f * i) / 23.0f);
                    r = (uint8_t)std::lround(RGBGetRValue(colors[0]) * (1.0f - phase) + RGBGetRValue(colors[1]) * phase);
                    g = (uint8_t)std::lround(RGBGetGValue(colors[0]) * (1.0f - phase) + RGBGetGValue(colors[1]) * phase);
                    b = (uint8_t)std::lround(RGBGetBValue(colors[0]) * (1.0f - phase) + RGBGetBValue(colors[1]) * phase);
                }
                new_db[0x00 + i] = r;
                new_db[0x17 + i] = g;
                new_db[0x2E + i] = b;
            }
        }
        else if(hw_mode == GSKILL_KM780_HW_MODE_RIPPLE || hw_mode == GSKILL_KM780_HW_MODE_REACTIVE)
        {
            if(hw_mode == GSKILL_KM780_HW_MODE_RIPPLE)
            {
                write_u32_le(&new_prof[19], speed);
            }
            else
            {
                write_u32_le(&new_prof[31], speed);
            }

            /* Ripple/Reactive 24-entry palette: R=0x45..0x5C, G=0x5D..0x74, B=0x75..0x8C */
            for(int i = 0; i < 24; i++)
            {
                uint8_t r = 0, g = 0, b = 0;
                if(random_colors || colors.empty())
                {
                    km780_hsv_to_rgb((360.0f * i) / 24.0f, 1.0f, 1.0f, r, g, b);
                }
                else
                {
                    RGBColor c = colors[i % colors.size()];
                    r = RGBGetRValue(c);
                    g = RGBGetGValue(c);
                    b = RGBGetBValue(c);
                }
                new_db[0x45 + i] = r;
                new_db[0x5D + i] = g;
                new_db[0x75 + i] = b;
            }

            if(bg_red && bg_green && bg_blue)
            {
                uint8_t bg_type = (hw_mode == GSKILL_KM780_HW_MODE_RIPPLE) ? 0x00 : 0x01;
                if(UpdateRippleBgLocked(profile, bg_type, bg_red, bg_green, bg_blue))
                {
                    triggered_reload = true;
                }
            }
        }
        else if(hw_mode == GSKILL_KM780_HW_MODE_BREATHING)
        {
            write_u32_le(&new_prof[43], speed);

            /* Breathing 23-entry palette: R=0x90..0xA6, G=0xA7..0xBD, B=0xBE..0xD4 */
            uint8_t count = 6;
            if(random_colors || colors.empty())
            {
                count = 6;
                for(int i = 0; i < 6; i++)
                {
                    new_db[0x90 + i] = km780_default_6_colors[i][0];
                    new_db[0xA7 + i] = km780_default_6_colors[i][1];
                    new_db[0xBE + i] = km780_default_6_colors[i][2];
                }
            }
            else
            {
                count = (colors.size() > 23) ? 23 : (uint8_t)colors.size();
                for(int i = 0; i < count; i++)
                {
                    new_db[0x90 + i] = RGBGetRValue(colors[i]);
                    new_db[0xA7 + i] = RGBGetGValue(colors[i]);
                    new_db[0xBE + i] = RGBGetBValue(colors[i]);
                }
            }
            new_prof[67] = count; /* 0x10000E14: Breathing color count */
        }

        if(std::memcmp(orig_db, new_db, GSKILL_KM780_PAYLOAD_SIZE) != 0)
        {
            /* Note: CMD 0x08 write requires param3=0x00 and param4=slot (0) */
            SendCommandLocked(GSKILL_KM780_CMD_SET_EFFECT_DB, profile, 0x00, 0x00, 0x00, new_db, GSKILL_KM780_PAYLOAD_SIZE);
            triggered_reload = true;
        }
    }
    else if(hw_mode == GSKILL_KM780_HW_MODE_CYCLE
            || hw_mode == GSKILL_KM780_HW_MODE_CHANGELING
            || hw_mode == GSKILL_KM780_HW_MODE_CHECKPOINT)
    {
        uint8_t extra_report[GSKILL_KM780_PACKET_SIZE];
        uint8_t orig_extra[GSKILL_KM780_PAYLOAD_SIZE];
        uint8_t new_extra[GSKILL_KM780_PAYLOAD_SIZE];

        if(QueryReportLocked(GSKILL_KM780_CMD_GET_EXTRA_EFFECT_DB, profile, 0x00, 0x00, 0x00, extra_report))
        {
            std::memcpy(orig_extra, &extra_report[GSKILL_KM780_PAYLOAD_OFFSET], GSKILL_KM780_PAYLOAD_SIZE);
        }
        else
        {
            std::memset(orig_extra, 0x00, sizeof(orig_extra));
        }
        std::memcpy(new_extra, orig_extra, sizeof(new_extra));

        uint8_t count = (random_colors || colors.empty()) ? 6 : ((colors.size() > 23) ? 23 : (uint8_t)colors.size());
        uint8_t spd   = (speed > 255) ? 255 : (uint8_t)speed;

        std::size_t r_off = 0x90, g_off = 0xA7, b_off = 0xBE;
        if(hw_mode == GSKILL_KM780_HW_MODE_CYCLE)
        {
            new_extra[0x8E] = count;
            new_extra[0x8F] = spd;
            r_off = 0x90; g_off = 0xA7; b_off = 0xBE;
        }
        else if(hw_mode == GSKILL_KM780_HW_MODE_CHANGELING)
        {
            new_extra[0x00] = count;
            new_extra[0x01] = spd;
            r_off = 0x02; g_off = 0x19; b_off = 0x30;
        }
        else
        {
            new_extra[0x47] = spd;
            new_extra[0x48] = count;
            r_off = 0x49; g_off = 0x60; b_off = 0x77;
        }

        for(int i = 0; i < count; i++)
        {
            if(random_colors || colors.empty())
            {
                new_extra[r_off + i] = km780_default_6_colors[i % 6][0];
                new_extra[g_off + i] = km780_default_6_colors[i % 6][1];
                new_extra[b_off + i] = km780_default_6_colors[i % 6][2];
            }
            else
            {
                new_extra[r_off + i] = RGBGetRValue(colors[i]);
                new_extra[g_off + i] = RGBGetGValue(colors[i]);
                new_extra[b_off + i] = RGBGetBValue(colors[i]);
            }
        }

        if(std::memcmp(orig_extra, new_extra, GSKILL_KM780_PAYLOAD_SIZE) != 0)
        {
            SendCommandLocked(GSKILL_KM780_CMD_SET_EXTRA_EFFECT_DB, profile, 0x00, 0x00, 0x00, new_extra, GSKILL_KM780_PAYLOAD_SIZE);
            triggered_reload = true;
        }
    }
    else if(hw_mode == GSKILL_KM780_HW_MODE_RAIN)
    {
        uint8_t rain_report[GSKILL_KM780_PACKET_SIZE];
        uint8_t orig_rain[GSKILL_KM780_PAYLOAD_SIZE];
        uint8_t new_rain[GSKILL_KM780_PAYLOAD_SIZE];

        if(QueryReportLocked(GSKILL_KM780_CMD_GET_RAIN_DB, profile, 0x00, 0x00, 0x00, rain_report))
        {
            std::memcpy(orig_rain, &rain_report[GSKILL_KM780_PAYLOAD_OFFSET], GSKILL_KM780_PAYLOAD_SIZE);
        }
        else
        {
            std::memset(orig_rain, 0x00, sizeof(orig_rain));
        }
        std::memcpy(new_rain, orig_rain, sizeof(new_rain));

        uint8_t count   = (random_colors || colors.empty()) ? 6 : ((colors.size() > 23) ? 23 : (uint8_t)colors.size());
        new_rain[0x00]  = count;
        new_rain[0x01]  = (speed < 1) ? 1 : ((speed > 255) ? 255 : (uint8_t)speed);
        new_rain[0x47]  = 0x00;
        new_rain[0x48]  = 0x06;

        for(int i = 0; i < count; i++)
        {
            if(random_colors || colors.empty())
            {
                new_rain[0x02 + i] = km780_default_6_colors[i % 6][0];
                new_rain[0x19 + i] = km780_default_6_colors[i % 6][1];
                new_rain[0x30 + i] = km780_default_6_colors[i % 6][2];
            }
            else
            {
                new_rain[0x02 + i] = RGBGetRValue(colors[i]);
                new_rain[0x19 + i] = RGBGetGValue(colors[i]);
                new_rain[0x30 + i] = RGBGetBValue(colors[i]);
            }
        }

        if(std::memcmp(orig_rain, new_rain, GSKILL_KM780_PAYLOAD_SIZE) != 0)
        {
            SendCommandLocked(GSKILL_KM780_CMD_SET_RAIN_DB, profile, 0x00, 0x00, 0x00, new_rain, GSKILL_KM780_PAYLOAD_SIZE);
            triggered_reload = true;
        }
    }

    /*---------------------------------------------------------*\
    | 3. Write updated Profile Info (0x02) if changed, or issue |
    |    zero-Flash RAM reload (0x08 param3=0xFF) if identical. |
    \*---------------------------------------------------------*/
    if(std::memcmp(orig_prof, new_prof, GSKILL_KM780_PAYLOAD_SIZE) != 0)
    {
        SendCommandLocked(GSKILL_KM780_CMD_SET_PROFILE_INFO, profile, 0x00, 0x00, 0x00, new_prof, GSKILL_KM780_PAYLOAD_SIZE);
    }
    else if(!triggered_reload)
    {
        SendCommandLocked(GSKILL_KM780_CMD_SET_EFFECT_DB, profile, 0xFF, 0x00, 0x00, nullptr, 0);
    }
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
        | Async mode-reload events [0x02, 0x04, ...] are skipped.   |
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
    uint8_t         param3,
    uint8_t         param4,
    uint8_t         param5,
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
    usb_buf[3] = param3;
    usb_buf[4] = param4;
    usb_buf[5] = param5;

    if(payload && payload_size > 0)
    {
        std::size_t copy_len = (payload_size > GSKILL_KM780_PAYLOAD_SIZE) ? (std::size_t)GSKILL_KM780_PAYLOAD_SIZE : payload_size;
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

bool GSkillKM780Controller::QueryReportLocked
    (
    uint8_t         command,
    uint8_t         param2,
    uint8_t         param3,
    uint8_t         param4,
    uint8_t         param5,
    uint8_t         out_report[GSKILL_KM780_PACKET_SIZE]
    )
{
    if(!SendCommandLocked(command, param2, param3, param4, param5, nullptr, 0))
    {
        return(false);
    }

    std::memset(out_report, 0x00, GSKILL_KM780_PACKET_SIZE);
    out_report[0] = GSKILL_KM780_REPORT_ID;

    int ret = hid_get_feature_report(dev_cmd, out_report, GSKILL_KM780_PACKET_SIZE);

    if(ret < GSKILL_KM780_PAYLOAD_OFFSET)
    {
        LOG_WARNING("[G.SKILL KM780] hid_get_feature_report failed for cmd 0x%02X (ret=%d)", command, ret);
        return(false);
    }

    return(true);
}
