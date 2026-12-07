/*---------------------------------------------------------*\
| GSkillKM780ControllerDetect.cpp                           |
|                                                           |
|   Detector for G.SKILL Ripjaws KM780 RGB keyboard         |
|                                                           |
|   MaySilence                                  07 Dec 2026 |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <set>
#include <string>
#include <hidapi.h>
#include "DetectionManager.h"
#include "GSkillKM780Controller.h"
#include "RGBController_GSkillKM780.h"

static std::set<std::string> gskill_km780_used_paths;

void ResetGSkillKM780Paths()
{
    gskill_km780_used_paths.clear();
}

DetectedControllers DetectGSkillKM780Controllers(hid_device_info* info, const std::string& name)
{
    DetectedControllers detected_controllers;

    if(!info || !info->path)
    {
        return(detected_controllers);
    }

    std::string cmd_path = info->path;

    if(gskill_km780_used_paths.find(cmd_path) != gskill_km780_used_paths.end())
    {
        return(detected_controllers);
    }

    hid_device* dev_cmd = hid_open_path(info->path);

    if(!dev_cmd)
    {
        return(detected_controllers);
    }

    /*---------------------------------------------------------*\
    | Locate the companion Interrupt IN ACK interface (MI_02,   |
    | UsagePage 0xFF00, Usage 0xFF00) on the same keyboard.     |
    \*---------------------------------------------------------*/
    hid_device*         dev_ack     = nullptr;
    std::string         ack_path;
    hid_device_info*    info_full   = hid_enumerate(info->vendor_id, info->product_id);
    hid_device_info*    info_cur    = info_full;

    while(info_cur)
    {
        if(info_cur->path
        && info_cur->interface_number == GSKILL_KM780_ACK_INTERFACE
        && info_cur->usage_page       == GSKILL_KM780_ACK_USAGE_PAGE
        && info_cur->usage            == GSKILL_KM780_ACK_USAGE
        && gskill_km780_used_paths.find(info_cur->path) == gskill_km780_used_paths.end())
        {
            dev_ack = hid_open_path(info_cur->path);
            if(dev_ack)
            {
                ack_path = info_cur->path;
                break;
            }
        }

        info_cur = info_cur->next;
    }

    hid_free_enumeration(info_full);

    gskill_km780_used_paths.insert(cmd_path);
    if(!ack_path.empty())
    {
        gskill_km780_used_paths.insert(ack_path);
    }

    GSkillKM780Controller*      controller     = new GSkillKM780Controller(dev_cmd, dev_ack, info->path, info->release_number, name);
    RGBController_GSkillKM780*  rgb_controller = new RGBController_GSkillKM780(controller);

    detected_controllers.push_back(rgb_controller);

    return(detected_controllers);
}

REGISTER_PRE_DETECTION_HOOK(ResetGSkillKM780Paths);

REGISTER_HID_DETECTOR_IPU("G.SKILL Ripjaws KM780 RGB", DetectGSkillKM780Controllers, GSKILL_VID, GSKILL_KM780_RGB_PID, 1, 0xFF01, 0x0001);
