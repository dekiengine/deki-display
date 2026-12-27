#include "StartedDsi.h"

#include <deki/Engine.h>
#include <deki/LogSystem.h>

#include <memory>
#include <utility>

namespace DekiDisplay::StartedDsi
{

namespace
{
// Kept for the life of the program, like the other drivers the boot scene
// starts.
struct Panel
{
    std::unique_ptr<IDsiPanel> panel;
    std::unique_ptr<DsiDisplay> display;
};
std::unique_ptr<Panel> s_Panel;
}  // namespace

bool IsStarted()
{
    return s_Panel != nullptr;
}

void Stop()
{
    if (!s_Panel)
    {
        return;
    }
    Deki::Engine& engine = Deki::Engine::GetInstance();
    if (engine.GetDisplay() == s_Panel->display.get())
    {
        // shuts the display down
        engine.SetDisplay(nullptr, "");
    }
    s_Panel.reset();
}

bool GetSize(int32_t& width, int32_t& height)
{
    if (!s_Panel)
    {
        return false;
    }
    s_Panel->display->GetDisplaySize(&width, &height);
    return true;
}

bool Start(DsiPanelConfig config, const DsiDisplay::Options& options, const char* name,
           const std::function<bool(IDsiPanel&)>& prepare)
{
    if (s_Panel)
    {
        DEKI_LOG_ERROR("%s: a DSI display is already started; one per board", name);
        return false;
    }
    auto started = std::make_unique<Panel>();
    started->panel = MipiDsi::Create(config);
    if (!started->panel)
    {
        // the platform said why
        return false;
    }
    // Frames are timed to the refresh the panel really gets: one timed to
    // a faster clock than the platform made is drawn and never shown.
    const uint32_t realHz = started->panel->GetPixelClockHz();
    if (realHz != 0 && realHz != config.pixelClockHz)
    {
        DEKI_LOG_INFO("%s: the platform makes the pixel clock %u kHz, not %u kHz", name,
                      static_cast<unsigned>(realHz / 1000), static_cast<unsigned>(config.pixelClockHz / 1000));
        config.pixelClockHz = realHz;
    }
    if (!prepare(*started->panel) || !started->panel->Start())
    {
        return false;
    }
    started->display =
        std::make_unique<DsiDisplay>(*started->panel, config.width, config.height, config.RefreshPeriodUs());
    if (!started->display->Start(options))
    {
        return false;
    }
    s_Panel = std::move(started);
    Deki::Engine::GetInstance().SetDisplay(s_Panel->display.get(), name);
    return true;
}

}  // namespace DekiDisplay::StartedDsi
