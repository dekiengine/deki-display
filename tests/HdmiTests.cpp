// deki-display's HDMI output off a device: the LT8912B on a fake I2C bus that
// keeps its registers, and a fake DSI panel.
//
// - HdmiDisplayComponent: the bridge is set up before the stream starts, the
//   stream is what the bridge is told, and the engine gets a 24-bit display;
//   it starts with no monitor plugged in, and not without the bridge or its
//   bus; a boot scene runs where there is no DSI.
// - Lt8912b: the monitor's name out of its EDID.

#include <gtest/gtest.h>

#include "DsiDisplay.h"
#include "DsiPanelComponent.h"
#include "HdmiDisplayComponent.h"
#include "Lt8912b.h"
#include "MipiDsi.h"
#include "StartedDsi.h"

#include "DekiI2C.h"

#include <deki/Engine.h>

#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace DekiDisplay;

namespace
{

class FakeBridgeBus : public DekiI2c::IDekiI2C
{
public:
    bool present = true;
    // The register writes it takes before it stops answering, -1 for all.
    int takes = -1;
    int writes = 0;
    std::map<int, uint8_t> regs;
    std::vector<uint8_t> edid;

    static int At(uint8_t addr, uint8_t reg) { return (addr << 8) | reg; }
    int Word(uint8_t addr, uint8_t reg) { return regs[At(addr, reg)] | (regs[At(addr, reg + 1)] << 8); }

    const char* GetPackageId() const override { return "i2c"; }
    const char* GetPackageName() const override { return "Fake LT8912B bus"; }
    void Configure(const Deki::PackageConfig&) override {}
    bool Initialize() override { return true; }
    void Shutdown() override {}
    void Update(float) override {}
    Deki::PackageState GetState() const override { return Deki::PackageState::Running; }
    const char* GetLastError() const override { return ""; }
    int GetPort() const override { return 1; }
    int GetSdaPin() const override { return 7; }
    int GetSclPin() const override { return 8; }
    int GetFrequencyHz() const override { return 100000; }
    bool Probe(uint8_t addr) override { return present && addr >= 0x48 && addr <= 0x4A; }
    bool Read(uint8_t addr, uint8_t reg, uint8_t* dst, size_t len) override
    {
        if (addr == 0x50)
        {
            if (edid.size() < reg + len)
            {
                return false;
            }
            std::memcpy(dst, edid.data() + reg, len);
            return true;
        }
        for (size_t i = 0; i < len; ++i)
        {
            dst[i] = regs[At(addr, static_cast<uint8_t>(reg + i))];
        }
        return true;
    }
    bool Write(uint8_t addr, uint8_t reg, const uint8_t* src, size_t len) override
    {
        if (takes >= 0 && writes >= takes)
        {
            return false;
        }
        ++writes;
        for (size_t i = 0; i < len; ++i)
        {
            regs[At(addr, static_cast<uint8_t>(reg + i))] = src[i];
        }
        return true;
    }
};

FakeBridgeBus* g_Bus = nullptr;
DsiPanelConfig g_Asked;
int g_WritesAtStart = -1;

class FakePanel : public IDsiPanel
{
public:
    explicit FakePanel(const DsiPanelConfig& c)
        : m_24Bit(c.pixels24Bit)
    {
        for (int i = 0; i < c.frameBuffers; ++i)
        {
            m_Buffers.emplace_back(static_cast<size_t>(c.width) * c.height * (m_24Bit ? 3 : 2));
        }
    }
    bool Command(uint8_t, const uint8_t*, size_t) override { return false; }
    bool Start() override
    {
        g_WritesAtStart = g_Bus->writes;
        return true;
    }
    int32_t GetFrameBufferCount() const override { return static_cast<int32_t>(m_Buffers.size()); }
    uint8_t* GetFrameBuffer(int32_t i) const override { return const_cast<uint8_t*>(m_Buffers[i].data()); }
    bool Is24Bit() const override { return m_24Bit; }
    bool Show(int32_t) override { return true; }
    uint32_t GetBusyMask() const override { return 1; }
    bool WaitRefresh(uint32_t) override { return true; }
    bool GetFramesShown(uint64_t*, uint64_t*) const override { return false; }

private:
    bool m_24Bit;
    std::vector<std::vector<uint8_t>> m_Buffers;
};

std::unique_ptr<IDsiPanel> MakePanel(const DsiPanelConfig& config)
{
    g_Asked = config;
    return std::make_unique<FakePanel>(config);
}

std::vector<uint8_t> EdidNamed(const char* name)
{
    std::vector<uint8_t> e(128, 0);
    std::memset(e.data() + 1, 0xFF, 6);
    // the third descriptor
    uint8_t* d = e.data() + 54 + 36;
    d[3] = 0xFC;
    std::memset(d + 5, ' ', 13);
    const size_t n = std::strlen(name);
    std::memcpy(d + 5, name, n);
    if (n < 13)
    {
        d[5 + n] = '\n';
    }
    // The first is a timing: its clock is not 0.
    e[54] = 0x01;
    e[57] = 0xFC;
    return e;
}

class HdmiTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        g_Bus = &m_Bus;
        g_WritesAtStart = -1;
        g_Asked = {};
        DekiI2c::DekiI2C::RegisterBus(1, &m_Bus);
        MipiDsi::SetFactory(&MakePanel);
        // the lines it counts, as the 1280x720 stream gives them
        SeeLines(741);
    }
    void TearDown() override
    {
        StartedDsi::Stop();
        MipiDsi::SetFactory(nullptr);
        DekiI2c::DekiI2C::RegisterBus(1, nullptr);
        g_Bus = nullptr;
    }
    void SeeLines(int lines)
    {
        m_Bus.regs[FakeBridgeBus::At(0x48, 0x9E)] = static_cast<uint8_t>(lines & 0xFF);
        m_Bus.regs[FakeBridgeBus::At(0x48, 0x9F)] = static_cast<uint8_t>(lines >> 8);
    }
    static bool RunSetup(HdmiDisplayComponent& c)
    {
        int result = -1;
        c.Setup([&](bool ok) { result = ok ? 1 : 0; });
        EXPECT_NE(result, -1);
        return result == 1;
    }
    FakeBridgeBus m_Bus;
};

}  // namespace

TEST_F(HdmiTest, TheBridgeIsSetUpForTheStreamBeforeItStarts)
{
    HdmiDisplayComponent c;
    c.i2cPort = 1;
    ASSERT_TRUE(RunSetup(c));

    EXPECT_EQ(g_Asked.width, 1280);
    EXPECT_EQ(g_Asked.height, 720);
    EXPECT_EQ(g_Asked.frameBuffers, 3);
    EXPECT_TRUE(g_Asked.pixels24Bit);
    EXPECT_TRUE(g_Asked.highSpeedBlanking);
    // 1800 x 741 clocks at 80 MHz: 59.98 Hz.
    EXPECT_EQ(g_Asked.RefreshPeriodUs(), 16672u);

    EXPECT_GT(g_WritesAtStart, 100);
    EXPECT_EQ(g_WritesAtStart, m_Bus.writes);

    EXPECT_EQ(m_Bus.Word(0x49, 0x1C), 1280);
    EXPECT_EQ(m_Bus.Word(0x49, 0x34), 1800);
    EXPECT_EQ(m_Bus.Word(0x49, 0x36), 741);
    EXPECT_EQ(m_Bus.Word(0x49, 0x3E), 408);
    EXPECT_EQ(m_Bus.Word(0x49, 0x38), 13);
    // sync: across high, down low; the output on
    EXPECT_EQ(m_Bus.regs[FakeBridgeBus::At(0x48, 0xAB)], 2);
    EXPECT_EQ(m_Bus.regs[FakeBridgeBus::At(0x48, 0x33)], 0x0E);

    const Deki::IDisplay* display = Deki::Engine::GetInstance().GetDisplay();
    ASSERT_NE(display, nullptr);
    EXPECT_EQ(display->GetColorFormat(), Deki::ColorFormat::RGB888);
    int32_t width = 0, height = 0;
    EXPECT_TRUE(DsiPanelComponent::GetStartedSize(width, height));
    EXPECT_EQ(width, 1280);
    EXPECT_EQ(height, 720);

    // One DSI bus, so one display on it.
    HdmiDisplayComponent second;
    second.i2cPort = 1;
    EXPECT_FALSE(RunSetup(second));
}

// The infoframe's bytes and its header's add up to 0, or a monitor drops it.
TEST_F(HdmiTest, TheInfoframeAddsUp)
{
    for (HdmiResolution r : { HdmiResolution::Size1280x720, HdmiResolution::Size800x600 })
    {
        const HdmiMode mode = HdmiDisplayComponent::ModeFor(r);
        Lt8912b bridge(m_Bus);
        ASSERT_TRUE(bridge.Setup(mode));
        int sum = 0x82 + 0x02 + 0x0D;
        for (uint8_t reg = 0x43; reg <= 0x47; ++reg)
        {
            sum += m_Bus.regs[FakeBridgeBus::At(0x4A, reg)];
        }
        EXPECT_EQ(sum & 0xFF, 0);
        // near enough 60 Hz for any monitor
        EXPECT_NEAR(1000000.0 / mode.stream.RefreshPeriodUs(), 60.0, 0.5);
        EXPECT_EQ(240000000u % mode.stream.pixelClockHz, 0u);
    }
}

TEST_F(HdmiTest, ItStartsWithNoMonitorAndNamesTheOneThereIs)
{
    Lt8912b bridge(m_Bus);
    EXPECT_FALSE(bridge.MonitorPresent());
    EXPECT_EQ(bridge.MonitorName(), "");
    m_Bus.regs[FakeBridgeBus::At(0x48, 0xC1)] = 0x80;
    m_Bus.edid = EdidNamed("DELL U2720Q");
    EXPECT_TRUE(bridge.MonitorPresent());
    EXPECT_EQ(bridge.MonitorName(), "DELL U2720Q");
    // as long as a name can be, with no line feed
    m_Bus.edid = EdidNamed("Thirteen char");
    EXPECT_EQ(bridge.MonitorName(), "Thirteen char");
    m_Bus.edid[0] = 0x12;
    EXPECT_EQ(bridge.MonitorName(), "");
}

TEST_F(HdmiTest, WithoutTheBridgeOrItsBusItDoesNotStart)
{
    HdmiDisplayComponent c;
    c.i2cPort = 2;
    EXPECT_FALSE(RunSetup(c));
    c.i2cPort = 1;
    m_Bus.present = false;
    EXPECT_FALSE(RunSetup(c));
    m_Bus.present = true;
    m_Bus.takes = 60;
    EXPECT_FALSE(RunSetup(c));
    EXPECT_EQ(g_WritesAtStart, -1);
    EXPECT_FALSE(StartedDsi::IsStarted());
}

TEST_F(HdmiTest, ABootSceneRunsWhereThereIsNoDsi)
{
    MipiDsi::SetFactory(nullptr);
    HdmiDisplayComponent c;
    EXPECT_TRUE(RunSetup(c));
    EXPECT_EQ(m_Bus.writes, 0);
}
