/*---------------------------------------------------------*\
| RGBController_GSkillKM780.h                               |
|                                                           |
|   RGBController for G.SKILL Ripjaws KM780 RGB keyboard    |
|                                                           |
|   MaySilence                                  07 Dec 2026 |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#pragma once

#include "RGBController.h"
#include "GSkillKM780Controller.h"

class RGBController_GSkillKM780 : public RGBController
{
public:
    RGBController_GSkillKM780(GSkillKM780Controller* controller_ptr);
    ~RGBController_GSkillKM780();

    void        SetupZones();

    void        DeviceUpdateLEDs();
    void        DeviceUpdateZoneLEDs(int zone);
    void        DeviceUpdateSingleLED(int led);

    void        DeviceUpdateMode();

private:
    GSkillKM780Controller*  controller;

    void        SendUniformColor(RGBColor color, unsigned int brightness);
};
