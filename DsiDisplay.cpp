#include "DsiDisplay.h"

#include "DekiGPIO.h"  // from deki-gpio

#include <deki/LogSystem.h>
#include <deki/providers/Memory.h>

#include <algorithm>
#include <cstring>

namespace DekiDisplay
{

namespace
{
// `pixels` pixels of 3 bytes from `src` to `dst`, red and blue swapped.
void SwapRow(uint8_t* dst, const uint8_t* src, int32_t pixels)
{
    for (int32_t i = 0; i < pixels; ++i, dst += 3, src += 3)
    {
        dst[0] = src[2];
        dst[1] = src[1];
        dst[2] = src[0];
    }
}
}  // namespace

DsiDisplay::DsiDisplay(IDsiPanel& panel, int32_t width, int32_t height, uint32_t refreshPeriodUs)
    : m_Panel(panel),
      m_Width(width),
      m_Height(height),
      m_RefreshUs(refreshPeriodUs),
      m_24Bit(panel.Is24Bit()),
      m_PixelBytes(panel.Is24Bit() ? 3 : 2)
{
}

DsiDisplay::~DsiDisplay()
{
    Shutdown();
}

bool DsiDisplay::Start(const Options& options)
{
    m_Options = options;
    const int32_t buffers = m_Panel.GetFrameBufferCount();
    if (buffers < 1 || m_Width <= 0 || m_Height <= 0)
    {
        DEKI_LOG_ERROR("DsiDisplay: the panel has no frame buffer to draw into");
        return false;
    }

    // The backlight off while the buffers are cleared: PWM where the
    // platform has it and the board asks for it, the pin switched otherwise.
    m_Pwm = options.backlightPin >= 0 && options.backlightPwmHz > 0 &&
            m_Panel.StartBacklightPwm(options.backlightPin, options.backlightPwmHz, options.backlightInvert);
    DekiGpio::IDekiGPIO* gpio = DekiGpio::DekiGPIO::GetCurrent();
    if (!m_Pwm && gpio && options.backlightPin >= 0)
    {
        gpio->SetOutput(options.backlightPin, options.backlightInvert);
    }

    // Whatever the memory held at power-on: black before the light.
    const size_t bytes = static_cast<size_t>(m_Width) * m_Height * m_PixelBytes;
    for (int32_t i = 0; i < buffers; ++i)
    {
        if (uint8_t* fb = m_Panel.GetFrameBuffer(i))
        {
            std::memset(fb, 0, bytes);
        }
    }
    m_Shown = 0;
    m_Lent = -1;
    m_Panel.Show(0);
    // Until a refresh ends, the panel may still be sending what it held.
    if (!m_Panel.WaitRefresh(m_Options.refreshTimeoutMs))
    {
        SayLate();
    }

    m_Started = true;
    m_StripsOn = options.strips && buffers > 1;
    if (m_StripsOn)
    {
        m_Drawn.assign(static_cast<size_t>(m_Height), Span{});
        for (std::vector<Span>& stale : m_Stale)
        {
            stale.assign(static_cast<size_t>(m_Height), Span{ 0, m_Width });  // nothing known of any buffer yet
        }
        DekiRendering::RegisterScanOrderedDisplay(this, this);
    }
    SetBacklight(true);
    DEKI_LOG_INFO("DsiDisplay: %dx%d %s, %d frame buffer%s, a refresh every %u us, backlight %s",
                  static_cast<int>(m_Width), static_cast<int>(m_Height), m_24Bit ? "RGB888" : "RGB565",
                  static_cast<int>(buffers), buffers == 1 ? "" : "s", static_cast<unsigned>(m_RefreshUs),
                  m_Pwm ? "PWM" : (options.backlightPin >= 0 ? "on/off" : "none"));
    return true;
}

bool DsiDisplay::Initialize(int32_t, int32_t)
{
    // The panel is started by DsiPanelComponent, through Start().
    DEKI_LOG_ERROR("DsiDisplay::Initialize() called directly - use the DsiPanelComponent instead");
    return false;
}

void DsiDisplay::Shutdown()
{
    if (!m_Started)
    {
        return;
    }
    SetBacklight(false);
    if (m_StripsOn)
    {
        m_Panel.WaitRowsCopy();
        DekiRendering::RegisterScanOrderedDisplay(this, nullptr);
        FreeStripBuffers();
        m_StripsOn = false;
    }
    m_Started = false;
}

void DsiDisplay::FreeStripBuffers()
{
    for (int i = 0; i < 2; ++i)
    {
        if (m_StripMemory[i])
        {
            Deki::Memory::Free(m_StripMemory[i]);
        }
        m_StripMemory[i] = nullptr;
        m_StripBuffers[i] = nullptr;
    }
    m_StripBytes = 0;
}

void DsiDisplay::ReserveStripBuffers(size_t bytes)
{
    if (m_StripsOn)
    {
        EnsureStripBuffers(bytes);
    }
}

uint8_t* DsiDisplay::GetStripBuffer(size_t bytes)
{
    if (!m_StripsOn || !EnsureStripBuffers(bytes))
    {
        return nullptr;
    }
    // The other one. Asked for once the one before it is presented, its copy
    // into the frame was waited for as that one's started (one copy at a
    // time); asked for earlier (LendsStripAhead), that copy may still run.
    uint8_t* b = m_StripBuffers[m_NextStrip];
    if (m_CopiedLast == b)
    {
        m_Panel.WaitRowsCopy();
        m_CopiedLast = nullptr;
    }
    m_NextStrip ^= 1;
    return b;
}

bool DsiDisplay::EnsureStripBuffers(size_t bytes)
{
    if (bytes > m_StripBytes)
    {
        // Not tried again at a size they could not be had at.
        if (m_StripsFailed != 0 && bytes >= m_StripsFailed)
        {
            return false;
        }
        // Both, at the size asked, in internal RAM a DMA reads.
        m_Panel.WaitRowsCopy();
        FreeStripBuffers();
        // Each on 64-byte lines of its own (m_StripMemory).
        constexpr size_t kLine = 64;
        const size_t whole = ((bytes + kLine - 1) & ~(kLine - 1)) + kLine;
        for (int i = 0; i < 2; ++i)
        {
            m_StripMemory[i] = static_cast<uint8_t*>(Deki::Memory::AllocateDma(whole, Deki::Memory::Internal));
            const uintptr_t at = reinterpret_cast<uintptr_t>(m_StripMemory[i]);
            m_StripBuffers[i] =
                m_StripMemory[i] ? reinterpret_cast<uint8_t*>((at + kLine - 1) & ~(kLine - 1)) : nullptr;
        }
        if (!m_StripBuffers[0] || !m_StripBuffers[1])
        {
            FreeStripBuffers();
            m_StripsFailed = bytes;
            DEKI_LOG_WARNING("DsiDisplay: no internal memory for two strips of %u bytes; strips are drawn in the "
                             "renderer's own buffer and copied on the CPU. Lower strips (the Rendering settings' "
                             "strip height) fit",
                             static_cast<unsigned>(bytes));
            return false;
        }
        m_StripBytes = bytes;
    }
    return true;
}

void DsiDisplay::CopyRowsNow(int32_t index, int32_t y, int32_t rows, const uint8_t* src, int32_t stride)
{
    if (m_24Bit)
    {
        CopySwapped(index, 0, y, m_Width, rows, src, stride, false);
        return;
    }
    m_Panel.WaitRowsCopy();
    if (m_Panel.StartRowsCopy(index, y, rows, src, stride))
    {
        m_Panel.WaitRowsCopy();
        return;
    }
    uint8_t* fb = m_Panel.GetFrameBuffer(index);
    const size_t rowBytes = static_cast<size_t>(m_Width) * m_PixelBytes;
    for (int32_t r = 0; r < rows; ++r)
    {
        std::memcpy(fb + static_cast<size_t>(y + r) * rowBytes, src + static_cast<size_t>(r) * stride * 2, rowBytes);
    }
}

void DsiDisplay::CopySwapped(int32_t index, int32_t x, int32_t y, int32_t pixels, int32_t rows, const uint8_t* src,
                             int32_t stride, bool leftRunning)
{
    m_Panel.WaitRowsCopy();
    if (m_Panel.StartSwappedCopy(index, x, y, pixels, rows, src, stride))
    {
        if (!leftRunning)
        {
            m_Panel.WaitRowsCopy();
        }
        return;
    }
    uint8_t* fb = m_Panel.GetFrameBuffer(index);
    for (int32_t r = 0; r < rows; ++r)
    {
        SwapRow(fb + (static_cast<size_t>(y + r) * m_Width + x) * 3, src + static_cast<size_t>(r) * stride * 3, pixels);
    }
}

void DsiDisplay::KeepShownRows(int32_t index, int32_t y, int32_t rows)
{
    if (index == m_Shown || rows <= 0)
    {
        return;
    }
    m_Panel.WaitRowsCopy();
    if (!m_Panel.CopyRowsBetween(m_Shown, index, y, rows))
    {
        const size_t rowBytes = static_cast<size_t>(m_Width) * m_PixelBytes;
        std::memcpy(m_Panel.GetFrameBuffer(index) + static_cast<size_t>(y) * rowBytes,
                    m_Panel.GetFrameBuffer(m_Shown) + static_cast<size_t>(y) * rowBytes,
                    static_cast<size_t>(rows) * rowBytes);
    }
}

namespace
{
// Parts gathered before they are copied together: a strip's rows and what
// lies between them, or a screen's worth of kept parts in a few copies.
constexpr size_t kPartsTogether = 128;
// Of blocks that moved: a whole screen's rows go as one copy, which runs on
// while the renderer draws. In several, each would be waited for.
constexpr size_t kMovedPartsTogether = 1024;
}

void DsiDisplay::AddPart(int32_t index, const uint8_t* src, int32_t x, int32_t y, int32_t pixels)
{
    if (pixels <= 0)
    {
        return;
    }
    if (m_Parts.size() >= kPartsTogether)
    {
        CopyParts(index, false);
    }
    m_Parts.push_back(IDsiPanel::RowPart{ src, x, y, pixels });
}

void DsiDisplay::CopyParts(int32_t index, bool leftRunning)
{
    if (m_Parts.empty())
    {
        return;
    }
    m_Panel.WaitRowsCopy();
    if (m_Panel.StartPartsCopy(index, m_Parts.data(), static_cast<int32_t>(m_Parts.size())))
    {
        if (!leftRunning)
        {
            m_Panel.WaitRowsCopy();
        }
    }
    else
    {
        uint8_t* fb = m_Panel.GetFrameBuffer(index);
        for (const IDsiPanel::RowPart& p : m_Parts)
        {
            std::memcpy(fb + (static_cast<size_t>(p.y) * m_Width + p.x) * m_PixelBytes, p.src,
                        static_cast<size_t>(p.pixels) * m_PixelBytes);
        }
    }
    m_Parts.clear();
}

bool DsiDisplay::MovesPixels() const
{
    return m_Started && m_StripsOn && m_Panel.GetFrameBufferCount() > 1;
}

bool DsiDisplay::MovePixels(const Deki::Rect& dest, int32_t dx, int32_t dy)
{
    return MoveBlocks(&dest, 1, dx, dy);
}

bool DsiDisplay::MoveBlocks(const Deki::Rect* dests, int32_t count, int32_t dx, int32_t dy)
{
    // Only as a frame's first step, and from a frame that is whole: the one
    // shown, into another.
    if (!MovesPixels() || m_Assembling >= 0 || !dests || count <= 0)
    {
        return false;
    }
    int32_t top = m_Height, bottom = 0;
    for (int32_t i = 0; i < count; ++i)
    {
        const Deki::Rect& d = dests[i];
        if (d.left < 0 || d.right > m_Width || d.right <= d.left || d.top < 0 || d.bottom > m_Height ||
            d.bottom <= d.top || d.left - dx < 0 || d.right - dx > m_Width || d.top - dy < 0 ||
            d.bottom - dy > m_Height)
        {
            return false;
        }
        top = std::min(top, d.top);
        bottom = std::max(bottom, d.bottom);
    }
    const int32_t into = FreeBuffer();
    if (into == m_Shown)
    {
        return false;
    }
    m_Assembling = into;
    std::fill(m_Drawn.begin(), m_Drawn.end(), Span{});
    // The rows in one copy, left running while the renderer draws the first
    // strip: every later copy into the frame waits for the one before it. The
    // parts of a row do not overlap, so they may be copied in any order.
    const uint8_t* const shown = m_Panel.GetCopySource(m_Shown);
    const std::vector<Span>& stale = m_Stale[Slot(into)];
    m_Panel.WaitRowsCopy();
    m_Parts.clear();
    auto add = [&](const uint8_t* src, int32_t x, int32_t y, int32_t pixels)
    {
        if (m_Parts.size() >= kMovedPartsTogether)
        {
            CopyParts(into, false);
        }
        m_Parts.push_back(IDsiPanel::RowPart{ src, x, y, pixels });
    };
    for (int32_t y = top; y < bottom; ++y)
    {
        m_RowBlocks.clear();
        for (int32_t i = 0; i < count; ++i)
        {
            const Deki::Rect& d = dests[i];
            if (y < d.top || y >= d.bottom)
            {
                continue;
            }
            const Span block{ d.left, d.right };
            m_RowBlocks.insert(std::upper_bound(m_RowBlocks.begin(), m_RowBlocks.end(), block,
                                                [](const Span& a, const Span& b) { return a.left < b.left; }),
                               block);
        }
        if (m_RowBlocks.empty())
        {
            continue;
        }
        const uint8_t* const here = shown + static_cast<size_t>(y) * m_Width * m_PixelBytes;
        const uint8_t* const from = shown + static_cast<size_t>(y - dy) * m_Width * m_PixelBytes;
        const Span old = stale[static_cast<size_t>(y)];
        const int32_t left = m_RowBlocks.front().left;
        int32_t right = left;
        for (size_t i = 0; i < m_RowBlocks.size();)
        {
            // Blocks that overlap or touch are one part.
            Span part = m_RowBlocks[i++];
            while (i < m_RowBlocks.size() && m_RowBlocks[i].left <= part.right)
            {
                part.right = std::max(part.right, m_RowBlocks[i++].right);
            }
            // What lies between two, not drawn, is brought from the frame
            // shown where this buffer holds it stale: the row counts as drawn
            // from the first to the last.
            const int32_t l = std::max(right, old.left), r = std::min(part.left, old.right);
            if (r > l && part.left > left)
            {
                add(here + static_cast<size_t>(l) * m_PixelBytes, l, y, r - l);
            }
            add(from + static_cast<size_t>(part.left - dx) * m_PixelBytes, part.left, y, part.right - part.left);
            right = part.right;
        }
        m_Drawn[static_cast<size_t>(y)] = Span{ left, right };
    }
    CopyParts(into, true);
    return true;
}

bool DsiDisplay::ReadShown(const Deki::Rect& part, uint8_t* into, size_t strideBytes)
{
    if (!MovesPixels() || !into || m_Assembling == m_Shown || part.left < 0 || part.top < 0 || part.right > m_Width ||
        part.bottom > m_Height || part.right <= part.left || part.bottom <= part.top)
    {
        return false;
    }
    m_Panel.WaitRowsCopy();
    const int32_t pixels = part.right - part.left;
    const int32_t rows = part.bottom - part.top;
    if (m_Panel.CopyOut(m_Shown, part.left, part.top, pixels, rows, into, strideBytes))
    {
        return true;
    }
    const uint8_t* const shown = m_Panel.GetFrameBuffer(m_Shown);
    for (int32_t y = 0; y < rows; ++y)
    {
        uint8_t* const to = into + static_cast<size_t>(y) * strideBytes;
        const uint8_t* const from = shown + (static_cast<size_t>(part.top + y) * m_Width + part.left) * m_PixelBytes;
        if (m_24Bit)
        {
            SwapRow(to, from, pixels);
        }
        else
        {
            std::memcpy(to, from, static_cast<size_t>(pixels) * 2);
        }
    }
    return true;
}

void DsiDisplay::PresentStrip(const DekiRendering::ScanStrip& s)
{
    if (!m_Started || !m_StripsOn || !s.pixels || s.format != GetColorFormat())
    {
        return;
    }
    if (m_Assembling < 0 || s.firstOfFrame)
    {
        m_Assembling = FreeBuffer();
        std::fill(m_Drawn.begin(), m_Drawn.end(), Span{});
    }
    const int32_t top = std::max<int32_t>(0, s.strip.top);
    const int32_t bottom = std::min<int32_t>(m_Height, s.strip.bottom);
    const Deki::Rect& c = s.changed;
    if (bottom <= top || c.right <= c.left || c.bottom <= c.top)
    {
        return;  // nothing changed: its rows come from the frame shown before
    }
    const bool lent = s.pixels == m_StripBuffers[0] || s.pixels == m_StripBuffers[1];
    m_CopiedLast = lent ? s.pixels : nullptr;
    const int32_t y0 = std::max(top, c.top);
    const int32_t y1 = std::min(bottom, c.bottom);
    if (c.left <= 0 && c.right >= m_Width)
    {
        // Whole rows (the renderer sends a strip's whole width): those that
        // changed, in the background from a lent buffer while the renderer
        // draws the next strip in the other one; a buffer of the renderer's
        // own is reused at once, so copied now. The strip's other rows come
        // from the frame shown before, at Present.
        const uint8_t* from = s.pixels + static_cast<size_t>(y0 - top) * s.stride * m_PixelBytes;
        m_Panel.WaitRowsCopy();
        if (m_24Bit)
        {
            CopySwapped(m_Assembling, 0, y0, m_Width, y1 - y0, from, s.stride, lent);
        }
        else if (!m_Panel.StartRowsCopy(m_Assembling, y0, y1 - y0, from, s.stride))
        {
            CopyRowsNow(m_Assembling, y0, y1 - y0, from, s.stride);
        }
        else if (!lent)
        {
            m_Panel.WaitRowsCopy();
        }
        std::fill(m_Drawn.begin() + y0, m_Drawn.begin() + y1, Span{ 0, m_Width });
        return;
    }
    {
        // Part of it: what changed, its rows copied together (in the
        // background from a lent buffer, as whole rows are). The rest of
        // its rows come from the frame shown at EndStrips, where this
        // buffer does not hold them.
        m_Panel.WaitRowsCopy();
        const int32_t x0 = std::max<int32_t>(0, c.left);
        const int32_t x1 = std::min<int32_t>(m_Width, c.right);
        // A row may get several parts of a frame, apart: its span then runs
        // across both, so what lies between, not drawn, is brought from the
        // frame shown now where this buffer holds it stale.
        const std::vector<Span>& stale = m_Stale[Slot(m_Assembling)];
        const uint8_t* shown = m_Assembling != m_Shown ? m_Panel.GetCopySource(m_Shown) : nullptr;
        for (int32_t y = y0; y < y1; ++y)
        {
            // On a 24-bit panel what was drawn goes in on its own below,
            // swapped; only what is kept is gathered here.
            if (!m_24Bit)
            {
                AddPart(m_Assembling, s.pixels + (static_cast<size_t>(y - top) * s.stride + x0) * 2, x0, y, x1 - x0);
            }
            Span& d = m_Drawn[static_cast<size_t>(y)];
            if (d.Empty())
            {
                d = Span{ x0, x1 };
                continue;
            }
            // Overlapping or touching, there is no gap.
            const Span gap = d.right <= x0 ? Span{ d.right, x0 } : (x1 <= d.left ? Span{ x1, d.left } : Span{});
            const Span old = stale[static_cast<size_t>(y)];
            const int32_t l = std::max(gap.left, old.left), r = std::min(gap.right, old.right);
            if (shown && r > l)
            {
                AddPart(m_Assembling, shown + (static_cast<size_t>(y) * m_Width + l) * m_PixelBytes, l, y, r - l);
            }
            d = Span{ std::min(d.left, x0), std::max(d.right, x1) };
        }
        CopyParts(m_Assembling, lent && !m_24Bit);
        if (m_24Bit)
        {
            CopySwapped(m_Assembling, x0, y0, x1 - x0, y1 - y0,
                        s.pixels + (static_cast<size_t>(y0 - top) * s.stride + x0) * 3, s.stride, lent);
        }
    }
}

void DsiDisplay::SayLate()
{
    if (!m_SaidLate)
    {
        m_SaidLate = true;
        DEKI_LOG_WARNING("DsiDisplay: the panel did not finish a refresh within %u ms; frames are drawn without "
                         "waiting for it and may tear",
                         static_cast<unsigned>(m_Options.refreshTimeoutMs));
    }
}

void DsiDisplay::WaitForLastFrameTaken()
{
    // With two buffers a frame waits for one to draw in, and that is this
    // wait. With three there is always one to draw in, so a game a little
    // faster than the panel would show a frame while the panel is still
    // sending the one before the last: the last is then never on screen, a
    // frame drawn and not seen and a skip in anything that moves. So the
    // frame is drawn without waiting, and shown once a refresh has started
    // from the last one. A game slower than the panel never waits here.
    if (!m_Started || m_Panel.GetFrameBufferCount() < 3)
    {
        return;
    }
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        const uint32_t busy = m_Panel.GetBusyMask();
        if ((busy & (busy - 1)) == 0)
        {
            // one buffer: the panel is sending the frame shown last
            return;
        }
        if (!m_Panel.WaitRefresh(m_Options.refreshTimeoutMs))
        {
            SayLate();
            return;
        }
    }
}

int32_t DsiDisplay::FreeBuffer()
{
    const int32_t buffers = m_Panel.GetFrameBufferCount();
    if (buffers <= 1)
    {
        return 0;  // drawn while shown
    }
    // The first after the one shown that the panel is not reading; with
    // two buffers there is none until the refresh sending the other ends.
    for (int attempt = 0; attempt < 3; ++attempt)
    {
        const uint32_t busy = m_Panel.GetBusyMask();
        for (int32_t step = 1; step < buffers; ++step)
        {
            const int32_t i = (m_Shown + step) % buffers;
            if ((busy & (1u << i)) == 0)
            {
                return i;
            }
        }
        if (!m_Panel.WaitRefresh(m_Options.refreshTimeoutMs))
        {
            break;
        }
    }
    SayLate();
    return (m_Shown + 1) % buffers;
}

uint8_t* DsiDisplay::GetRenderBuffer(int32_t* width, int32_t* height)
{
    // A 24-bit panel's buffers are blue first, and the game draws red first.
    if (!m_Started || m_24Bit)
    {
        return nullptr;
    }
    if (width)
    {
        *width = m_Width;
    }
    if (height)
    {
        *height = m_Height;
    }
    // One the panel is not reading, the same until the next Present.
    if (m_Lent < 0)
    {
        m_Lent = FreeBuffer();
    }
    return m_Panel.GetFrameBuffer(m_Lent);
}

void DsiDisplay::Present(const uint8_t* framebuffer, int width, int height, Deki::ColorFormat format)
{
    if (!m_Started || !framebuffer)
    {
        return;
    }
    EndStrips();  // a frame begun in strips is shown first, whole
    if (width != m_Width || height != m_Height || format != GetColorFormat())
    {
        if (!m_SaidFormat)
        {
            m_SaidFormat = true;
            DEKI_LOG_ERROR("DsiDisplay: a %dx%d frame in format %d cannot be shown on the %dx%d %s panel", width,
                           height, static_cast<int>(format), static_cast<int>(m_Width), static_cast<int>(m_Height),
                           m_24Bit ? "RGB888" : "RGB565");
        }
        return;
    }

    int32_t index = -1;
    for (int32_t i = 0; i < m_Panel.GetFrameBufferCount(); ++i)
    {
        if (m_Panel.GetFrameBuffer(i) == framebuffer)
        {
            index = i;
            break;
        }
    }
    if (index < 0)
    {
        // Drawn in a buffer of the game's own (it did not take the one lent
        // to it): copied into a free one.
        index = m_Lent >= 0 ? m_Lent : FreeBuffer();
        const size_t bytes = static_cast<size_t>(m_Width) * m_Height * m_PixelBytes;
        if (!m_SaidCopying)
        {
            m_SaidCopying = true;
            DEKI_LOG_INFO("DsiDisplay: the game draws into a buffer of its own, so each frame is copied (%u bytes)",
                          static_cast<unsigned>(bytes));
        }
        if (m_24Bit)
        {
            CopySwapped(index, 0, 0, m_Width, m_Height, framebuffer, m_Width, false);
        }
        else
        {
            std::memcpy(m_Panel.GetFrameBuffer(index), framebuffer, bytes);
        }
    }

    WaitForLastFrameTaken();
    m_Panel.Show(index);
    MarkShown(index, nullptr);
    m_Lent = -1;
}

void DsiDisplay::EndStrips()
{
    if (!m_Started || m_Assembling < 0)
    {
        return;
    }
    m_Panel.WaitRowsCopy();
    // What no strip brought: from the frame shown, but only what this buffer
    // does not already hold as shown.
    KeepStaleParts(m_Assembling);
    m_Panel.WaitRowsCopy();
    WaitForLastFrameTaken();
    m_Panel.Show(m_Assembling);
    MarkShown(m_Assembling, m_Drawn.data());
    m_Assembling = -1;
    m_Lent = -1;
}

void DsiDisplay::KeepStaleParts(int32_t index)
{
    if (index == m_Shown)
    {
        return;
    }
    const std::vector<Span>& stale = m_Stale[Slot(index)];
    const uint8_t* const from = m_Panel.GetCopySource(m_Shown);
    const size_t rowBytes = static_cast<size_t>(m_Width) * m_PixelBytes;
    // Parts of rows are gathered and copied together; whole rows, as they
    // come. They never cover the same pixels.
    auto piece = [&](int32_t y, int32_t left, int32_t right)
    {
        AddPart(index, from + static_cast<size_t>(y) * rowBytes + static_cast<size_t>(left) * m_PixelBytes, left, y,
                right - left);
    };
    int32_t run = -1;  // the first of the whole rows waiting to be copied together
    for (int32_t y = 0; y <= m_Height; ++y)
    {
        const Span s = y < m_Height ? stale[static_cast<size_t>(y)] : Span{};
        const Span d = y < m_Height ? m_Drawn[static_cast<size_t>(y)] : Span{};
        const bool wholeRow = y < m_Height && d.Empty() && s.left <= 0 && s.right >= m_Width;
        if (wholeRow)
        {
            run = run < 0 ? y : run;
            continue;
        }
        if (run >= 0)
        {
            KeepShownRows(index, run, y - run);
            m_Panel.WaitRowsCopy();
            run = -1;
        }
        if (y == m_Height || s.Empty())
        {
            continue;
        }
        if (d.Empty())
        {
            piece(y, s.left, s.right);
        }
        else
        {
            piece(y, s.left, std::min(s.right, d.left));
            piece(y, std::max(s.left, d.right), s.right);
        }
    }
    CopyParts(index, false);
}

void DsiDisplay::MarkShown(int32_t index, const Span* drawn)
{
    // The buffer shown now is the frame; every other one now may differ from
    // it where it did before and where this frame drew (everywhere, for a
    // whole frame).
    m_Shown = index;
    if (m_Stale[0].size() != static_cast<size_t>(m_Height))
    {
        return;  // not drawing in strips: nothing is kept
    }
    const int32_t buffers = std::min(m_Panel.GetFrameBufferCount(), kMaxBuffers);
    for (int32_t b = 0; b < buffers; ++b)
    {
        std::vector<Span>& stale = m_Stale[b];
        if (b == Slot(index))
        {
            std::fill(stale.begin(), stale.end(), Span{});
            continue;
        }
        for (int32_t y = 0; y < m_Height; ++y)
        {
            Span& s = stale[static_cast<size_t>(y)];
            const Span d = drawn ? drawn[y] : Span{ 0, m_Width };
            if (d.Empty())
            {
                continue;
            }
            s = s.Empty() ? d : Span{ std::min(s.left, d.left), std::max(s.right, d.right) };
        }
    }
}

void DsiDisplay::GetDisplaySize(int32_t* width, int32_t* height) const
{
    if (width)
    {
        *width = m_Width;
    }
    if (height)
    {
        *height = m_Height;
    }
}

void DsiDisplay::SetBacklight(bool on)
{
    m_LightOn = on;
    if (m_Pwm)
    {
        m_Panel.SetBacklightLevel(on ? std::min(m_Options.brightness, m_Options.maxBrightness) : 0.0f);
        return;
    }
    DekiGpio::IDekiGPIO* gpio = DekiGpio::DekiGPIO::GetCurrent();
    if (gpio && m_Options.backlightPin >= 0)
    {
        gpio->Write(m_Options.backlightPin, on != m_Options.backlightInvert);
    }
}

void DsiDisplay::SetBrightness(float brightness)
{
    m_Options.brightness = brightness < 0.0f ? 0.0f : (brightness > 1.0f ? 1.0f : brightness);
    if (m_Pwm && m_LightOn)
    {
        m_Panel.SetBacklightLevel(std::min(m_Options.brightness, m_Options.maxBrightness));
    }
}

uint32_t DsiDisplay::GetRefreshPeriodUs() const
{
    return m_Panel.GetFrameBufferCount() > 1 ? m_RefreshUs : 0u;
}

bool DsiDisplay::GetFramesShown(uint64_t* frames, uint64_t* lastShownUs) const
{
    return m_Panel.GetFramesShown(frames, lastShownUs);
}

}  // namespace DekiDisplay
