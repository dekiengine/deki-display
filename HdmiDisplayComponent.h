#pragma once

#include <cstdint>
#include <deki/SetupComponent.h>
#include <deki/reflection/Property.h>
#include "DekiDisplayPackage.h"
#include "Lt8912b.h"

namespace DekiDisplay
{

/// The pictures HdmiDisplayComponent sends. Scenes store the name.
enum class HdmiResolution : uint8_t
{
    Size1280x720 = 0,
    Size800x600 = 1
};

/// Starts a board's HDMI output from the boot scene and gives it to the engine
/// as its display: an LT8912B on the chip's MIPI-DSI link, which makes HDMI
/// from the video stream it gets (the Olimex ESP32-P4-PC's).
///
/// The game draws in RGB888, 24 bits a pixel: the bridge takes nothing less.
/// The picture is sent whether or not a monitor is plugged in, so one can be
/// plugged in later.
///
/// Comes after the I2C Bus component for the bridge's bus, in
/// PlatformSetupComponent's list. On a platform with no DSI (the editor, the
/// simulator) it reports success and starts nothing.
DEKI_CATEGORY("Display")
DEKI_DESCRIPTION("Shows the game on an HDMI monitor, through an LT8912B bridge on the chip's MIPI-DSI link.")
class DEKI_DISPLAY_API HdmiDisplayComponent : public Deki::SetupComponent
{
public:
    DEKI_EXPORT
    DEKI_TOOLTIP("The picture's size, 60 times a second. The platform's screen size should be the same, so the editor "
                 "shows what the monitor will")
    HdmiResolution resolution = HdmiResolution::Size1280x720;

    DEKI_EXPORT
    DEKI_TOOLTIP("The I2C port the bridge is on (an I2C Bus component must start that port before this one)")
    DEKI_RANGE(0, 3)
    int32_t i2cPort = 0;

    DEKI_EXPORT
    DEKI_TOOLTIP("Frame buffers. Two: one is drawn while the other is shown, so nothing tears, but each frame waits "
                 "for the refresh still sending the one before. Three: there is always one free, so drawing never "
                 "waits, for a frame's memory more. One saves a frame's memory, and frames are drawn while they are "
                 "shown")
    DEKI_RANGE(1, 3)
    int32_t frameBuffers = 3;

    void Setup(SetupCallback onComplete) override;
    const char* GetSetupName() const override { return "HDMI Display"; }

    /// The timing and link of `resolution`.
    static HdmiMode ModeFor(HdmiResolution resolution);
};

}  // namespace DekiDisplay
