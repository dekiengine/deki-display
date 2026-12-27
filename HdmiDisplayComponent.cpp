#include "HdmiDisplayComponent.h"

#include "DekiI2C.h"  // from deki-i2c
#include "StartedDsi.h"

#include <deki/Engine.h>
#include <deki/LogSystem.h>
#include <deki/SceneSystem.h>
#include <deki/Time.h>

#include <algorithm>

namespace DekiDisplay
{

HdmiMode HdmiDisplayComponent::ModeFor(HdmiResolution resolution)
{
    // Olimex's timings for the ESP32-P4-PC, whose pixel clocks the chip makes
    // exactly (240 MHz over a whole number).
    HdmiMode m;
    DsiPanelConfig& s = m.stream;
    s.dataLanes = 2;
    s.laneMbps = 1500;
    s.pixels24Bit = true;
    s.highSpeedBlanking = true;
    switch (resolution)
    {
        case HdmiResolution::Size800x600:
            s.width = 800;
            s.height = 600;
            s.pixelClockHz = 40000000;
            s.hFrontPorch = 40;
            s.hsyncPulse = 128;
            s.hBackPorch = 88;
            s.vFrontPorch = 1;
            s.vsyncPulse = 4;
            s.vBackPorch = 23;
            m.vsyncHigh = true;
            m.aspect = 1;
            break;
        case HdmiResolution::Size1280x720:
            s.width = 1280;
            s.height = 720;
            s.pixelClockHz = 80000000;
            s.hFrontPorch = 408;
            s.hsyncPulse = 32;
            s.hBackPorch = 80;
            s.vFrontPorch = 3;
            s.vsyncPulse = 5;
            s.vBackPorch = 13;
            m.aspect = 2;
            break;
    }
    return m;
}

void HdmiDisplayComponent::Setup(SetupCallback onComplete)
{
    auto finish = [&](bool ok)
    {
        if (onComplete)
        {
            onComplete(ok);
        }
    };

    // No DSI on this platform (the editor, the simulator): there is no HDMI to
    // start, and the boot scene carries on without it.
    if (!MipiDsi::HasFactory())
    {
        DEKI_LOG_INFO("HdmiDisplayComponent: no MIPI-DSI on this platform; no HDMI started");
        finish(true);
        return;
    }
    DekiI2c::IDekiI2C* bus = DekiI2c::DekiI2C::GetBus(i2cPort);
    if (!bus)
    {
        DEKI_LOG_ERROR("HdmiDisplayComponent: no I2C bus on port %d - add an I2C Bus component for it before HDMI",
                       static_cast<int>(i2cPort));
        finish(false);
        return;
    }
    Lt8912b bridge(*bus);
    if (!bridge.Probe())
    {
        DEKI_LOG_ERROR("HdmiDisplayComponent: no LT8912B answers on I2C port %d (0x48 to 0x4A)",
                       static_cast<int>(i2cPort));
        finish(false);
        return;
    }

    HdmiMode mode = ModeFor(resolution);
    mode.stream.frameBuffers = static_cast<uint8_t>(std::clamp<int32_t>(frameBuffers, 1, 3));
    DsiDisplay::Options options;
    options.strips = true;
    const bool started = StartedDsi::Start(mode.stream, options, "DekiDisplay HDMI",
                                           [&](IDsiPanel&)
                                           {
                                               if (!bridge.Setup(mode))
                                               {
                                                   DEKI_LOG_ERROR("HdmiDisplayComponent: the LT8912B did not take its "
                                                                  "settings over I2C");
                                                   return false;
                                               }
                                               return true;
                                           });
    if (!started)
    {
        finish(false);
        return;
    }

    // The bridge counts the stream's lines over a few frames.
    bool seen = bridge.SeesStream(mode);
    for (int i = 0; i < 15 && !seen; ++i)
    {
        Deki::Time::Delay(20);
        seen = bridge.SeesStream(mode);
    }
    if (!seen)
    {
        DEKI_LOG_WARNING("HdmiDisplayComponent: the LT8912B does not find the picture in the stream it gets; the "
                         "monitor will show nothing");
    }
    if (bridge.MonitorPresent())
    {
        const std::string name = bridge.MonitorName();
        DEKI_LOG_INFO("HdmiDisplayComponent: %dx%d to the monitor%s%s", static_cast<int>(mode.stream.width),
                      static_cast<int>(mode.stream.height), name.empty() ? "" : " ", name.c_str());
    }
    else
    {
        DEKI_LOG_WARNING("HdmiDisplayComponent: no monitor is plugged in; %dx%d is sent anyway",
                         static_cast<int>(mode.stream.width), static_cast<int>(mode.stream.height));
    }
    // The display outlives scene changes.
    if (GetOwner())
    {
        Deki::Engine::GetInstance().GetSceneSystem().MarkPersistent(GetOwner());
    }
    finish(true);
}

}  // namespace DekiDisplay
