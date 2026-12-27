#pragma once

#include "MipiDsi.h"

#include <cstdint>
#include <string>

namespace DekiI2c
{
class IDekiI2C;
}

namespace DekiDisplay
{

/// A picture an HDMI monitor takes: what is streamed to the bridge, and what
/// the bridge tells the monitor of it.
struct HdmiMode
{
    /// Size, timing and link of the stream. Its totals are the monitor's too.
    DsiPanelConfig stream;
    // The sync pulses are high.
    bool hsyncHigh = true;
    bool vsyncHigh = false;
    /// The picture's shape in the AVI infoframe: 0 not said, 1 for 4:3, 2 for
    /// 16:9.
    uint8_t aspect = 0;

    uint16_t TotalAcross() const
    {
        return static_cast<uint16_t>(stream.width + stream.hsyncPulse + stream.hBackPorch + stream.hFrontPorch);
    }
    uint16_t TotalDown() const
    {
        return static_cast<uint16_t>(stream.height + stream.vsyncPulse + stream.vBackPorch + stream.vFrontPorch);
    }
};

/// Lontium's LT8912B, which makes HDMI from a MIPI-DSI video stream. It is
/// set up over I2C, before the stream starts, and takes only 24 bits a pixel
/// (DsiPanelConfig::pixels24Bit; with 16 it finds no picture).
///
/// It is at three I2C addresses, 0x48 to 0x4A, one for each block of its
/// registers. The monitor's own description (EDID) is on the same bus, at 0x50.
class Lt8912b
{
public:
    explicit Lt8912b(DekiI2c::IDekiI2C& bus)
        : m_Bus(bus)
    {
    }

    /// The chip answers.
    bool Probe();
    /// Sets it up for `mode`. False when a register was not taken.
    bool Setup(const HdmiMode& mode);
    /// It has found `mode` in the stream it gets: it counts the lines of a
    /// frame.
    bool SeesStream(const HdmiMode& mode);
    /// A monitor is plugged in.
    bool MonitorPresent();
    /// The monitor's name from its EDID, empty when it cannot be read or has
    /// none.
    std::string MonitorName();

    /// The name in a 128-byte EDID block, empty when it is not one or has none.
    static std::string NameFromEdid(const uint8_t* edid);

private:
    void Write(uint8_t address, uint8_t index, uint8_t value);
    // Two registers, the low byte in the first.
    void Write16(uint8_t address, uint8_t index, int32_t value);

    DekiI2c::IDekiI2C& m_Bus;
    bool m_Ok = true;
};

}  // namespace DekiDisplay
