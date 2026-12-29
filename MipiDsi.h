#pragma once

#include "DekiDisplayPackage.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace DekiDisplay
{

/// How a MIPI-DSI panel in video mode is driven: its size, its DSI link, and
/// the timing of the frames streamed to it.
///
/// A video-mode panel has no memory of its own to write a window into: the
/// chip streams it whole frames, continuously, from frame buffers it holds.
struct DsiPanelConfig
{
    int32_t width = 0;
    int32_t height = 0;

    /// Data lanes the panel is wired with (1, 2 or 4).
    uint8_t dataLanes = 2;
    /// Bit rate of each lane.
    uint32_t laneMbps = 500;
    /// Pixel clock of the video stream.
    uint32_t pixelClockHz = 0;

    // Video timing, in pixels across and lines down.
    uint16_t hsyncPulse = 0;
    uint16_t hBackPorch = 0;
    uint16_t hFrontPorch = 0;
    uint16_t vsyncPulse = 0;
    uint16_t vBackPorch = 0;
    uint16_t vFrontPorch = 0;

    /// Frame buffers, 1 to 3. With 2 a frame is drawn while the other is
    /// shown, but the next waits for the refresh still sending the one before
    /// it. With 3 there is always one the panel is not reading, so drawing
    /// never waits. 1 saves the memory, and frames tear.
    uint8_t frameBuffers = 2;

    /// Send 24 bits a pixel, from frame buffers of 24 bits a pixel
    /// (IDsiPanel::Is24Bit), rather than 16. An HDMI bridge takes nothing
    /// else.
    bool pixels24Bit = false;

    /// Keep the lanes in high-speed mode through the blanking, where they
    /// otherwise drop to low power each line. An HDMI bridge that makes its
    /// clock from the DSI lanes' needs it.
    bool highSpeedBlanking = false;

    /// The time one refresh takes at this timing, 0 when it is not set.
    uint32_t RefreshPeriodUs() const
    {
        if (pixelClockHz == 0)
        {
            return 0;
        }
        const uint64_t across = static_cast<uint64_t>(width) + hsyncPulse + hBackPorch + hFrontPorch;
        const uint64_t down = static_cast<uint64_t>(height) + vsyncPulse + vBackPorch + vFrontPorch;
        return static_cast<uint32_t>(across * down * 1000000ull / pixelClockHz);
    }
};

/// A MIPI-DSI panel as the platform drives it: commands over the DSI link,
/// then a video stream from frame buffers the platform holds: in RGB565, or in
/// 24 bits a pixel, blue in the first byte (Is24Bit), as DSI sends them.
class IDsiPanel
{
public:
    virtual ~IDsiPanel() = default;

    /// Sends a DCS command and its `n` parameter bytes over the link. The
    /// panel's start-up goes this way, before Start.
    virtual bool Command(uint8_t cmd, const uint8_t* params, size_t n) = 0;

    /// Starts the video stream, from frame buffer 0.
    virtual bool Start() = 0;

    virtual int32_t GetFrameBufferCount() const = 0;
    /// The frame buffers hold 3 bytes a pixel, in the order blue, green, red.
    /// ColorFormat::RGB888, which the game draws in then, is red first: what
    /// it drew is swapped on its way in (StartSwappedCopy), and what is read
    /// back is swapped again.
    virtual bool Is24Bit() const { return false; }
    /// Frame buffer `index`, width * height pixels, for the CPU to read and
    /// write until the next copy into it starts.
    virtual uint8_t* GetFrameBuffer(int32_t index) const = 0;
    /// The same, only for the panel's own copies to read (StartPartsCopy), so
    /// that what they write need not be kept from the CPU's cache.
    virtual const uint8_t* GetCopySource(int32_t index) const { return GetFrameBuffer(index); }

    /// Shows frame buffer `index` from the next refresh on, once what the
    /// CPU wrote to it has reached memory. Returns at once. A buffer shown
    /// and replaced before a refresh began is never sent.
    virtual bool Show(int32_t index) = 0;

    /// The buffers the panel may still read, one bit each: the one being sent
    /// now and the one shown last, which the next refresh sends. Any other
    /// may be drawn into.
    virtual uint32_t GetBusyMask() const = 0;

    /// Waits for the refresh being sent to end, up to `timeoutMs`; false when
    /// none ended in time.
    virtual bool WaitRefresh(uint32_t timeoutMs) = 0;

    /// How many Shows have gone up (their buffer started being sent to the
    /// panel) since Start, and when the latest did (microseconds on the
    /// platform's clock).
    virtual bool GetFramesShown(uint64_t* frames, uint64_t* lastUs) const = 0;

    /// The pixel clock the panel's refresh really follows, when it is off
    /// the one asked for. 0 when it is the one asked for or the platform
    /// cannot say. Not the clock a chip clocks pixels out with where the
    /// lines are timed by another (the ESP32-P4: the DSI lanes' clock).
    virtual uint32_t GetPixelClockHz() const { return 0; }

    /// Drives the backlight on `pin` with PWM at `hz`, off for now. False
    /// when the platform cannot; the display then switches the pin on and
    /// off.
    virtual bool StartBacklightPwm(int32_t pin, uint32_t hz, bool invert)
    {
        (void)pin;
        (void)hz;
        (void)invert;
        return false;
    }
    /// The PWM backlight's brightness, 0 (off) to 1 (always on).
    virtual bool SetBacklightLevel(float level)
    {
        (void)level;
        return false;
    }

    /// Starts copying `rows` whole rows of RGB565 (`srcStridePixels` apart)
    /// into frame buffer `index` from row `y`, going on until WaitRowsCopy;
    /// one at a time, so a second waits for the first. False, having started
    /// nothing, when the platform cannot: the caller copies them itself. Not
    /// for a 24-bit panel (StartSwappedCopy).
    virtual bool StartRowsCopy(int32_t index, int32_t y, int32_t rows, const uint8_t* src, int32_t srcStridePixels)
    {
        (void)index;
        (void)y;
        (void)rows;
        (void)src;
        (void)srcStridePixels;
        return false;
    }
    /// For a 24-bit panel: starts copying `rows` runs of `pixels` RGB888
    /// pixels (`srcStridePixels` apart) into frame buffer `index`, the first
    /// at (x, y), swapping each one's red and blue. It goes on until
    /// WaitRowsCopy; one at a time, so a second waits for the first. False,
    /// having started nothing, when the platform cannot: the caller swaps
    /// them itself.
    virtual bool StartSwappedCopy(int32_t index, int32_t x, int32_t y, int32_t pixels, int32_t rows, const uint8_t* src,
                                  int32_t srcStridePixels)
    {
        (void)index;
        (void)x;
        (void)y;
        (void)pixels;
        (void)rows;
        (void)src;
        (void)srcStridePixels;
        return false;
    }
    /// Waits for the copy StartRowsCopy, StartSwappedCopy or StartPartsCopy
    /// started, if one is going.
    virtual void WaitRowsCopy() {}
    /// A run of pixels for StartPartsCopy: `pixels` pixels at `src`, as the
    /// frame buffers hold them, to go to (x, y) of a frame buffer.
    struct RowPart
    {
        const uint8_t* src;
        int32_t x;
        int32_t y;
        int32_t pixels;
    };
    /// Starts copying `count` runs of pixels, each from anywhere (a strip,
    /// another frame buffer), into frame buffer `index`, as one copy going on
    /// until WaitRowsCopy. Nothing may read or write the rows it copies to
    /// before then. False, having started nothing, when the platform cannot
    /// or they are too few to be worth it: the caller copies them itself.
    virtual bool StartPartsCopy(int32_t index, const RowPart* parts, int32_t count)
    {
        (void)index;
        (void)parts;
        (void)count;
        return false;
    }
    /// Copies whole rows [y, y + rows) of frame buffer `from` into frame
    /// buffer `to`, and returns once they are there. False when the platform
    /// cannot: the caller copies them itself.
    virtual bool CopyRowsBetween(int32_t from, int32_t to, int32_t y, int32_t rows)
    {
        (void)from;
        (void)to;
        (void)y;
        (void)rows;
        return false;
    }
    /// Copies `rows` runs of `pixels` pixels of frame buffer `from`, the
    /// first at (x, y), to `dst`, `dstStride` bytes apart, and returns once
    /// they are there: in RGB565, or from a 24-bit panel in RGB888, swapped.
    /// False when the platform cannot: the caller copies them itself.
    virtual bool CopyOut(int32_t from, int32_t x, int32_t y, int32_t pixels, int32_t rows, uint8_t* dst,
                         size_t dstStride)
    {
        (void)from;
        (void)x;
        (void)y;
        (void)pixels;
        (void)rows;
        (void)dst;
        (void)dstStride;
        return false;
    }
};

/// Makes MIPI-DSI panels: the platform package registers a factory, and
/// DsiPanelComponent asks it for the panel the board has.
class DEKI_DISPLAY_API MipiDsi
{
public:
    /// The panel for `config`, or nullptr when it cannot be started (the
    /// factory logs why).
    using Factory = std::unique_ptr<IDsiPanel> (*)(const DsiPanelConfig& config);

    static void SetFactory(Factory factory);
    static bool HasFactory();
    /// The factory's panel for `config`; nullptr without a factory.
    static std::unique_ptr<IDsiPanel> Create(const DsiPanelConfig& config);

private:
    static Factory s_Factory;
};

}  // namespace DekiDisplay
