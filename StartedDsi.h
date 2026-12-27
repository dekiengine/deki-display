#pragma once

#include "DsiDisplay.h"
#include "MipiDsi.h"

#include <cstdint>
#include <functional>

namespace DekiDisplay::StartedDsi
{

// The DSI panel a boot scene started, whichever component did: a panel of its
// own (DsiPanelComponent) or an HDMI bridge on the same link
// (HdmiDisplayComponent). A chip has one DSI bus, so there is one.

/// Starts the platform's panel for `config` and gives its display, set up
/// with `options`, to the engine as `name`. `prepare` runs once the link is
/// up and before the video stream starts; false from it stops the start. False
/// when it did not start, said in the log.
bool Start(DsiPanelConfig config, const DsiDisplay::Options& options, const char* name,
           const std::function<bool(IDsiPanel&)>& prepare);

bool IsStarted();

/// Takes the display back from the engine and stops the panel, if one is
/// started.
void Stop();

/// The display's size. False when none is started.
bool GetSize(int32_t& width, int32_t& height);

}  // namespace DekiDisplay::StartedDsi
