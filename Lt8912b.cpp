#include "Lt8912b.h"

#include "IDekiI2C.h"  // from deki-i2c

#include <deki/Time.h>

// The register values and their order are from Espressif's esp_lcd_lt8912b
// driver (NOTICE).

namespace DekiDisplay
{

namespace
{
// The chip's three blocks of registers, and the monitor's EDID.
constexpr uint8_t kMain = 0x48;
constexpr uint8_t kDsi = 0x49;
constexpr uint8_t kInfo = 0x4A;
constexpr uint8_t kEdid = 0x50;

struct Register
{
    uint8_t address;
    uint8_t index;
    uint8_t value;
};

constexpr Register kStartUp[] = {
    // Clocks on
    { kMain, 0x02, 0xF7 },
    { kMain, 0x08, 0xFF },
    { kMain, 0x09, 0xFF },
    { kMain, 0x0A, 0xFF },
    { kMain, 0x0B, 0x7C },
    { kMain, 0x0C, 0xFF },
    // HDMI transmitter
    { kMain, 0x31, 0xE1 },
    { kMain, 0x32, 0xE1 },
    { kMain, 0x33, 0x0C },
    { kMain, 0x37, 0x00 },
    { kMain, 0x38, 0x22 },
    { kMain, 0x60, 0x82 },
    // CEC
    { kMain, 0x39, 0x45 },
    { kMain, 0x3A, 0x00 },
    { kMain, 0x3B, 0x00 },
    // HDMI PLL
    { kMain, 0x44, 0x31 },
    { kMain, 0x55, 0x44 },
    { kMain, 0x57, 0x01 },
    { kMain, 0x5A, 0x02 },
    // DSI receiver: lanes not swapped, equaliser
    { kMain, 0x3E, 0xD6 },
    { kMain, 0x3F, 0xD4 },
    { kMain, 0x41, 0x3C },
    // DSI receiver: two lanes, in order, and its sync delays
    { kDsi, 0x10, 0x01 },
    { kDsi, 0x11, 0x10 },
    { kDsi, 0x13, 0x02 },
    { kDsi, 0x14, 0x00 },
    { kDsi, 0x15, 0x00 },
    { kDsi, 0x1A, 0x03 },
    { kDsi, 0x1B, 0x03 },
    // The pixel clock, made from the stream and kept in step with it
    { kDsi, 0x4E, 0x93 },
    { kDsi, 0x4F, 0x3E },
    { kDsi, 0x50, 0x29 },
    { kDsi, 0x51, 0x80 },
    { kDsi, 0x1E, 0x4F },
    { kDsi, 0x1F, 0x5E },
    { kDsi, 0x20, 0x01 },
    { kDsi, 0x21, 0x2C },
    { kDsi, 0x22, 0x01 },
    { kDsi, 0x23, 0xFA },
    { kDsi, 0x24, 0x00 },
    { kDsi, 0x25, 0xC8 },
    { kDsi, 0x26, 0x00 },
    { kDsi, 0x27, 0x5E },
    { kDsi, 0x28, 0x01 },
    { kDsi, 0x29, 0x2C },
    { kDsi, 0x2A, 0x01 },
    { kDsi, 0x2B, 0xFA },
    { kDsi, 0x2C, 0x00 },
    { kDsi, 0x2D, 0xC8 },
    { kDsi, 0x2E, 0x00 },
    { kDsi, 0x42, 0x64 },
    { kDsi, 0x43, 0x00 },
    { kDsi, 0x44, 0x04 },
    { kDsi, 0x45, 0x00 },
    { kDsi, 0x46, 0x59 },
    { kDsi, 0x47, 0x00 },
    { kDsi, 0x48, 0xF2 },
    { kDsi, 0x49, 0x06 },
    { kDsi, 0x4A, 0x00 },
    { kDsi, 0x4B, 0x72 },
    { kDsi, 0x4C, 0x45 },
    { kDsi, 0x4D, 0x00 },
    { kDsi, 0x52, 0x08 },
    { kDsi, 0x53, 0x00 },
    { kDsi, 0x54, 0xB2 },
    { kDsi, 0x55, 0x00 },
    { kDsi, 0x56, 0xE4 },
    { kDsi, 0x57, 0x0D },
    { kDsi, 0x58, 0x00 },
    { kDsi, 0x59, 0xE4 },
    { kDsi, 0x5A, 0x8A },
    { kDsi, 0x5B, 0x00 },
    { kDsi, 0x5C, 0x34 },
    { kDsi, 0x51, 0x00 },
};

constexpr Register kOutput[] = {
    // HDMI rather than DVI, and its sound input
    { kMain, 0xB2, 0x01 },
    { kInfo, 0x06, 0x08 },
    { kInfo, 0x07, 0xF0 },
    { kInfo, 0x34, 0xD2 },
    { kInfo, 0x0F, 0x2B },
    // LVDS bypassed, and the core PLL reset
    { kMain, 0x44, 0x30 },
    { kMain, 0x51, 0x05 },
    { kMain, 0x50, 0x24 },
    { kMain, 0x51, 0x2D },
    { kMain, 0x52, 0x04 },
    { kMain, 0x69, 0x0E },
    { kMain, 0x69, 0x8E },
    { kMain, 0x6A, 0x00 },
    { kMain, 0x6C, 0xB8 },
    { kMain, 0x6B, 0x51 },
    { kMain, 0x04, 0xFB },
    { kMain, 0x04, 0xFF },
    // No scaling; LVDS off, HDMI on
    { kMain, 0x7F, 0x00 },
    { kMain, 0xA8, 0x13 },
    { kMain, 0x44, 0x31 },
    { kMain, 0x33, 0x0E },
};
}  // namespace

void Lt8912b::Write(uint8_t address, uint8_t index, uint8_t value)
{
    m_Ok = m_Bus.Write(address, index, &value, 1) && m_Ok;
}

void Lt8912b::Write16(uint8_t address, uint8_t index, int32_t value)
{
    Write(address, index, static_cast<uint8_t>(value & 0xFF));
    Write(address, static_cast<uint8_t>(index + 1), static_cast<uint8_t>((value >> 8) & 0xFF));
}

bool Lt8912b::Probe()
{
    return m_Bus.Probe(kMain) && m_Bus.Probe(kDsi) && m_Bus.Probe(kInfo);
}

bool Lt8912b::Setup(const HdmiMode& mode)
{
    m_Ok = true;
    for (const Register& r : kStartUp)
    {
        Write(r.address, r.index, r.value);
    }

    // The stream's timing.
    const DsiPanelConfig& s = mode.stream;
    Write(kDsi, 0x18, static_cast<uint8_t>(s.hsyncPulse));
    Write(kDsi, 0x19, static_cast<uint8_t>(s.vsyncPulse));
    Write16(kDsi, 0x1C, s.width);
    Write(kDsi, 0x2F, 0x0C);
    Write16(kDsi, 0x34, mode.TotalAcross());
    Write16(kDsi, 0x36, mode.TotalDown());
    Write16(kDsi, 0x38, s.vBackPorch);
    Write16(kDsi, 0x3A, s.vFrontPorch);
    Write16(kDsi, 0x3C, s.hBackPorch);
    Write16(kDsi, 0x3E, s.hFrontPorch);

    // The AVI infoframe: RGB, the picture's shape, no numbered video mode.
    // They add up to 0 with the checksum; 0x5F is that of the header and RGB.
    const uint8_t shape = static_cast<uint8_t>((mode.aspect << 4) | 0x08);
    Write(kInfo, 0x3C, 0x41);
    Write(kMain, 0xAB, static_cast<uint8_t>((mode.hsyncHigh ? 2 : 0) | (mode.vsyncHigh ? 1 : 0)));
    Write(kInfo, 0x43, static_cast<uint8_t>(0x5F - shape));
    Write(kInfo, 0x44, 0x10);
    Write(kInfo, 0x45, shape);
    Write(kInfo, 0x46, 0x00);
    Write(kInfo, 0x47, 0x00);

    // The receiver and the clock maker started again with it.
    Write(kMain, 0x03, 0x7F);
    Deki::Time::Delay(10);
    Write(kMain, 0x03, 0xFF);
    Write(kMain, 0x05, 0xFB);
    Deki::Time::Delay(10);
    Write(kMain, 0x05, 0xFF);

    for (const Register& r : kOutput)
    {
        Write(r.address, r.index, r.value);
    }
    return m_Ok;
}

bool Lt8912b::SeesStream(const HdmiMode& mode)
{
    uint8_t low = 0, high = 0;
    return m_Bus.Read(kMain, 0x9E, &low, 1) && m_Bus.Read(kMain, 0x9F, &high, 1) &&
           (low | (high << 8)) == mode.TotalDown();
}

bool Lt8912b::MonitorPresent()
{
    uint8_t status = 0;
    return m_Bus.Read(kMain, 0xC1, &status, 1) && (status & 0x80) != 0;
}

std::string Lt8912b::MonitorName()
{
    uint8_t edid[128] = {};
    return m_Bus.Read(kEdid, 0, edid, sizeof(edid)) ? NameFromEdid(edid) : std::string();
}

std::string Lt8912b::NameFromEdid(const uint8_t* edid)
{
    static constexpr uint8_t kHeader[8] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    for (int i = 0; i < 8; ++i)
    {
        if (edid[i] != kHeader[i])
        {
            return {};
        }
    }
    // Four descriptors of 18 bytes; the name's starts 00 00 00 FC 00 and is up
    // to 13 characters, ended by a line feed.
    for (int at = 54; at < 126; at += 18)
    {
        const uint8_t* const d = edid + at;
        if (d[0] != 0 || d[1] != 0 || d[2] != 0 || d[3] != 0xFC)
        {
            continue;
        }
        std::string name;
        for (int i = 5; i < 18 && d[i] != '\n'; ++i)
        {
            if (d[i] >= 0x20 && d[i] < 0x7F)
            {
                name += static_cast<char>(d[i]);
            }
        }
        return name;
    }
    return {};
}

}  // namespace DekiDisplay
