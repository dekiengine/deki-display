# Changelog

Notable changes to `deki-display`. Engine and editor changes are in the
[engine changelog](https://github.com/dekiengine/deki-engine/blob/master/CHANGELOG.md).

A package's `minEngine` names the engine version it needs. Before 1.0 a
breaking change bumps the minor across the editor, the engine and every
package together, so a package with no changes of its own is still released
alongside one that has them.

## Unreleased

### Fixed
- **A backlight that flickers when held high** no longer does so at full
  brightness: `blMaxBrightness` on `DsiPanelComponent`
  (`DsiDisplay::Options::maxBrightness`) is the most its PWM is driven,
  whatever a game gives `SetBrightness`. Before, a game that dimmed the
  screen and set it back to 1 held the pin high, whatever `blBrightness` was.
  100 by default, as before.

## 0.72.0

### Added
- **HDMI** (`HdmiDisplayComponent`): a board with an LT8912B bridge on its
  MIPI-DSI link, such as the Olimex ESP32-P4-PC, shows the game on a monitor,
  at 1280x720 or 800x600 and 60 Hz.
- **24-bit DSI** (`DsiPanelConfig::pixels24Bit`, `IDsiPanel::Is24Bit`): the
  game draws in RGB888, and `DsiDisplay` swaps each pixel to the blue-first
  order DSI sends as it copies it in (`IDsiPanel::StartSwappedCopy`, by DMA
  where the platform has it). RGB565 panels are unchanged.
- `IDsiPanel::GetCopySource`: a frame buffer only for the panel's own copies to
  read, which then need not go through the CPU's cache.

## 0.71.0

### Added
- **DSI panels move several blocks in one frame** (`MoveBlocks`): the tiles
  or rows of a list that scrolls, copied together from the frame shown.
- **DSI panels hand back the frame they show** (`ReadShown`), so a popup is
  drawn over it instead of over a page drawn again.

## 0.70.0

### Changed
- **DSI panels move a sliding page** from the frame they show into the next
  one (`MovePixels`), with two frame buffers or more, so the renderer draws
  only the edge that comes into view.

## 0.60.0

### Added
- **An AMOLED panel dims** (`PanelDisplay::SetBrightness`): its own
  brightness, as a share of the panel's usual. `DsiDisplay`'s brightness is
  now the engine's `IDisplay::SetBrightness`, so game code can dim either
  without knowing which display it has.

### Changed
- **Parts of rows go to the platform's copier too.** A strip that changed
  only in part, and the parts of rows a frame buffer keeps from the frame
  shown, were copied on the CPU; they are now gathered and handed over as
  one copy (`IDsiPanel::StartPartsCopy`, with `RowPart`), the strip's
  going on while the next strip is drawn. A panel without it is unchanged.
- **A DSI display's strip buffers start on a cache line of their own**
  (64 bytes), so a platform's hardware can draw into them: the ESP32-P4's
  pixel accelerator refuses a target that shares a line with other memory.
- Code moved off C idioms, with no change in behaviour: `()` in place of
  `(void)` in parameter lists, `std::size` in place of `sizeof` division.

### Fixed
- **A MIPI-DSI screen stays drawn with WiFi on.** Its strip buffers are taken
  at start (`ReserveStripBuffers`), not at the first frame, after WiFi had
  taken the internal memory.
- **With three frame buffers no frame is drawn and never shown.** Drawing
  never waits with three, so a game a little faster than the panel showed a
  frame while the panel was still sending the one before the last, and the
  last never reached the screen: a skip, once or twice a second, in anything
  that moves. A frame is now shown once a refresh has started from the one
  before it. Drawing still never waits, and a game slower than the panel
  never waits at all.
- **Frames are timed to the refresh the panel really gets.** A platform
  whose refresh follows another pixel clock than the one asked for says
  which (`IDsiPanel::GetPixelClockHz`), and the refresh period comes from
  that. The ESP32-P4 does not: it divides its clock to 48 MHz for a 51 MHz
  panel but times the lines from the clock asked for, so the Elecrow 9"
  refreshes 55.9 times a second as its timing says (measured: 17 885 us).

## 0.50.1

Needs deki-rendering 0.50.1.

### Changed
- `minEngine` 0.50.1: built against engine 0.50.1. A build of this package
  from before does not load and is rebuilt.

### Fixed
- **A full first scene no longer leaves the board almost no DMA memory.**
  PanelDisplay made its bands (15 KB of internal RAM on a T-Deck) on the
  first frame, after the first scene had loaded. A scene with many objects
  had by then filled internal RAM down to the 16 KB kept for drivers, and
  the bands took most of that: 1.1 KB was left for SD-card transfers and
  audio. The bands are now made before any scene loads: when rendering says
  frames are whole, or at start-up on a panel that does not wait for its
  refresh (every frame goes through the bands there).

## 0.50.0

### Fixed
- PanelDisplay builds where the C++ library has no threads (a Raspberry Pi
  Pico build: Arm's arm-none-eabi library is built for one). Its lock and
  wake-ups are `PanelSync.h`'s, which do nothing there; with no present
  worker on such a platform, frames are sent as they are drawn.
- A GT911 set to pulse its INT line for each report (rising or falling
  edge, in its 0x804D switch) missed touches: the driver read a report only
  while INT was low, and a pulse comes and goes between two frames. It now
  reads how INT is set at start-up: held at a level, it reads while INT says
  a report waits (low or high, as set); pulsing, it reads the status every
  frame, as without INT. A controller whose setting cannot be read is read
  as before.

### Added
- `DsiPanelComponent` and `DsiDisplay`: MIPI-DSI panels in video mode. The
  game draws into a frame buffer the panel is not reading and Present shows
  it from the next refresh: no copy, no tearing. With two buffers each frame
  waits for the refresh still sending the other; with three (`frameBuffers`)
  there is always one free and it never waits, for a frame's memory more (on
  the Elecrow 9" that took Tiny Farm from 18.7 to 26.2 fps). The panel's start-up (`initSequence`), link and video timing are
  set in the boot scene. The platform gives the panel through `MipiDsi`'s
  factory (deki-esp32-integration does on the ESP32-P4). Runs on the Elecrow
  CrowPanel Advanced 9".
- A DSI panel's backlight can be driven with PWM (`blPwmHz`, `blBrightness`;
  `DsiDisplay::SetBrightness`) where the platform has it, on and off otherwise.
- `TouchPanelComponent` lays touch over a DSI panel too, at its size.
- A DSI panel can take frames in strips (`drawInStrips`, off by default):
  each strip is drawn in one of two buffers in internal RAM and copied into
  the frame being put together while the next is drawn, by the platform's
  DMA where it has one (`IDsiPanel::StartRowsCopy`); rows no strip brought
  come from the frame shown before. For frame buffers in PSRAM. On the
  Elecrow 9" (ESP32-P4, strips drawn on both cores) Tiny Farm runs at 60 fps
  in strips of 28 rows with the panel at 55 MHz, against 44.2 in whole
  frames. A frame redrawn in parts (the project's `redrawChanges`) copies
  from the frame shown only the rows its buffer does not already hold, those
  the frames since it was last drawn changed, not every row it did not draw:
  a frame changing a few rows no longer costs a whole frame's copy. It takes
  part of a strip as it is (`SendsPartOfAStrip`), so only what changed is
  drawn, not the strip's whole rows; each buffer keeps which columns of each
  row it holds stale, and copies from the frame shown only those the frame
  did not draw itself: a widget animating in one place copies nothing. A row
  may get several parts of a frame; what lies between them comes from the
  frame shown.

### Changed
- `minEngine` 0.50.0: uses what is new in engine 0.50.0, so an older editor keeps
  this package's previous version.

## 0.40.0

### Changed
- `minEngine` 0.40.0: built against engine 0.40.0. A build of this package
  from before does not load and is rebuilt.

### Fixed
- A panel no longer goes black when the game has used up the internal RAM.
  The display frees its DMA bands once the panel is cleared, so a frame drawn
  in strips can have that RAM, and takes them back on the first present. When
  that RAM had gone since, every present failed and logged an error. It now
  takes smaller bands, down to a row, and logs a warning once; sending is a
  little slower with fewer rows.

## 0.30.3

### Fixed
- The present worker signals that it has stopped while it still holds the
  lock, so a display destroyed right after async present is turned off no
  longer races the worker's last signal.

## 0.30.0

### Changed
- `minEngine` 0.30.0: built against engine 0.30.0. A build of this package
  from before does not load and is rebuilt.
- A turned panel sending frames from the other core lends a frame copy to
  draw a whole frame in (`PanelDisplay::LendFrame`, for
  `IScanOrderedDisplay::LendFrame`) and sends it with no copy: the frame's
  copy took the drawing core 5 ms a frame on a T-Deck. A frame lent comes
  back with its Present, one with nothing to send included, and waiting for
  the worker does not wait for it.

## 0.22.0

### Changed
- Translations are keyed by the editor's names with their acronyms ("I2C Port",
  "SPI Host" rather than "I 2c Port", "Spi Host"), which the 0.22 editor shows.
- `minEngine` 0.22.0: built against engine 0.22.0. A build of this package
  from before does not load and is rebuilt.

## 0.21.0

### Added
- **Swap Bytes** on `DisplayPanelComponent` (`PanelDisplay::Options::swapBytes`):
  each pixel's two bytes go out the other way round, for a panel that reads
  them so. The symptom is dark colours turning pink and white turning green.
  Frames are then swapped in a copy, which costs a little time per frame; off,
  nothing changes.

### Changed
- `minEngine` 0.21.0: built against engine 0.21.0. A build of this package
  from before does not load and is rebuilt.
- A frame where several things moved is sent from the other core too, as a
  whole frame or one changed rectangle already was: the changed rows go into
  a frame copy and the drawing core draws on. They were sent as drawn, which
  kept the drawing core busy for as long as the wire took. On a T-Deck Plus
  the demo's effects scene presents in 3.5 ms instead of 4.3 ms.
- A panel that shows each frame on its refresh (a TE pin or its scanline)
  tells the engine how long a refresh takes, and the engine times frames to
  it. On a T-Deck Plus, whose panel refreshes at 60.2 Hz, a game at 60
  frames a second showed one frame twice every five seconds, a small
  stutter in anything scrolling; it no longer does. The frame readout's
  present time now includes the wait for the panel.

### Fixed
- A panel with no reset line starts from its own defaults. Restarting the
  chip does not reset the panel, so it kept whatever the firmware before had
  set, such as a byte order or gamma no part of this start-up sets: a T-Deck
  that had run firmware leaving its panel little-endian showed dark colours
  pink. Without a reset pin the controller now gets a software reset (0x01)
  first, then 120 ms, as ESP-IDF's driver does; not twice where the start-up
  begins with one, and not on the SSD1351, which has none. Boot takes 120 ms
  longer on such boards.

## 0.20.0

### Changed
- `minEngine` 0.20.0: built against engine 0.20.0. A build of this package from before does not load and is rebuilt.

### Added
- The package: `DisplayPanelComponent`, which starts a panel on a deki-spi
  bus from the boot scene and gives the engine `PanelDisplay`, a
  `Deki::IDisplay` presenting whole frames and changed rectangles with the UI
  overlay blended over them; `PanelController`, a MIPI DCS controller driven
  by a table per controller (ST7789 first, its start-up and MADCTL ported
  from LovyanGFX); `SpiPanelIO`, 4-wire SPI with pixels queued for DMA; and
  `initSequence`, a board's own start-up for its panel module, as text.
- Async present (`asyncPresent`): each frame is sent from the other core
  while the next is drawn. A whole frame is copied, swapped into the wire's
  byte order as it is copied, to one of two copies in external DMA memory,
  and sent from there by DMA in parts as long as the bus takes, with no bands
  in internal RAM; a strip is copied to one of two copies in internal DMA
  memory and swapped in place a chunk at a time. The worker holds the bus
  across back-to-back frames and strips, with each one's window commands
  queued behind the one before, so the wire does not wait between them; a
  copy goes back to the drawing core as soon as its last part is sent. The
  platform runs the worker through `PanelDisplay::SetWorkerBackend`
  (deki-esp32-integration: a FreeRTOS task pinned to the other core). On a
  LilyGO T-Deck Plus at 80 MHz with the frame rate uncapped: 63.2 fps in
  whole frames with 83.6 KB of internal RAM free, 61.0 in strips of 40 rows
  (LovyanGFX: 62.6 with 73.8 KB, and 60.2).
- Touch: `TouchPanelComponent` starts a GT911 (`GT911Touch`, ported from
  LovyanGFX's driver) on a deki-i2c bus, shared with whatever else is on it,
  and gives deki-input `PanelTouchInput`: a press, moves and a release at
  screen pixels, turned with the display by `TouchMapper` (LovyanGFX's
  default calibration and rotation, so a board's touch bounds carry over).
  Without an INT pin, a point that stops changing is released and not pressed
  again until it moves.
- QSPI panels: `DisplayPanelComponent`'s `busType` `QSPI` drives an AMOLED
  through `QspiPanelIO` (each register write framed 0x02, pixels 0x32 on four
  lines, as LovyanGFX frames them). The RM67162 is the first: its start-up,
  MADCTL and offsets ported from LovyanGFX, rows widened to even, and
  brightness by command where an LCD has a backlight.
- The CST816S/T touch controller (`TouchController::CST816`). It sleeps, and
  does not answer on I2C, until touched: it is set up when it first answers,
  and a read it does not answer is no touch.
- Async present works with render buffers (`usePsram`, `doubleBuffer`) too:
  the worker sends a copy, so the engine never draws into what is being
  sent.
- Tear-free presenting: `DisplayPanelComponent`'s `tePin`, the panel's
  tearing-effect output. A panel refreshes its own rows one after another,
  and a frame written while the refresh passes shows half of each frame.
  With TE on (`0x35`), each frame starts as the panel starts a refresh, and
  goes in the panel's own row order, which a write outruns the refresh in.
  A screen shown turned is turned as it is sent: the controller stays at its
  own orientation, and the renderer is asked for strips of columns in the
  order the panel refreshes them (deki-rendering's `IScanOrderedDisplay`).
  With async present the worker does the turning, a band at a time while
  the band before it is on the wire. Whole frames and strips both. A TE
  line that never pulses is said once in the log, and frames go on without
  waiting. On a LilyGO T-Display S3 AMOLED (its panel refreshes at
  59.6 Hz): 59.5 fps in strips with no tearing, and 28.6 in whole frames,
  which take 25 ms to draw in PSRAM.
- More controllers, each a table ported from LovyanGFX 1.2.29: ILI9341,
  ST7735 (the B version), ST7735S (the R version), GC9A01, ST7789P3, ST7796,
  ILI9488 and SSD1351 on SPI or a parallel bus, and the CO5300 AMOLED on
  QSPI. A controller names its own commands (`ControllerCommands`): the
  SSD1351's window is a byte a coordinate, its column and row commands trade
  places when turned, and its remap takes MADCTL's place. The GC9A01 opens
  its rows before a turned window's columns, as LovyanGFX does. Checked
  against LovyanGFX's bytes in tests; none has run on a board yet.
- 18 bits a pixel: the ILI9488 takes no RGB565 over SPI, so its pixels go out
  as RGB666 through `Rgb666PanelIO`, which widens each piece into its own DMA
  buffers while the piece before is sent, and COLMOD is 0x66.
- Parallel panels: `busType` `Parallel8` and `Parallel16`, an 8080 bus of 8
  or 16 data lines with DC, WR and RD pins and its write clock
  (`parallelWriteHz`). The platform drives the bus (`ParallelBus`, a factory
  it registers; `ParallelPanelIO` speaks to it), and the component starts it
  itself. On 16 lines a pixel goes as memory holds it, so a little-endian
  frame needs no byte swap.
- Touch: the FT5x06 family (FT5206, FT6206, FT6336 and others) on I2C, and
  the XPT2046 resistive controller on SPI, both ported from LovyanGFX. The
  XPT2046's raw readings need calibrating in the touch bounds. A controller
  whose count or pressure says when the finger has gone
  (`ITouchController::MayRepeatLastTouch` false) is not released for holding
  still.
- Tear-free: a frame that missed its refresh's start is started for the
  longest write any frame has taken (`PanelDisplay::LongestWriteUs`), not the
  shorter of the last two. The frame that opens a new scene is late (the
  scene loads in it) and changes the whole screen, while the frames before it
  changed a little: started for theirs, it began too late, the refresh caught
  it, and the screen tore across.
- Tear-free with no TE line: `scanlineSync` reads the panel's scanline
  (Get_Scanline, 0x45) back through the panel IO (`IPanelIO::Read`) at its
  own clock (`spiReadHz`), on MISO or, with `readsOnMosi`, on the panel's
  data line. `ScanlineClock` finds two refresh starts, where the count drops
  from the last row to the blanking (it holds there; the low byte rolling
  over at row 256 does not), and keeps the clock right with each start it
  catches. On a LilyGO T-Deck Plus: 60.2 Hz found, every demo scene at 60
  fps with frames in step with the refresh.
- A frame that takes about a refresh to go out, or up to two, is started
  just behind the refresh rather than at once (`PanelDisplay::WritesBehind`):
  it never catches the refresh's rows up, and the next refresh shows it
  whole. Before, such a frame was taken to tear wherever it started.
- A turned frame is read a screen row at a time while it is turned, a run of
  neighbouring pixels from each, instead of one pixel per screen row: a whole
  frame in PSRAM, turned on the way out, went from 47.8 fps to 60 on the
  T-Deck Plus.
- `asyncPresent` and `scanlineSync` are on by default: a board gets frames
  sent from the other core, and tear-free frames without a TE line, where it
  can. Where it cannot (one core, no PSRAM for the copies, a panel that
  cannot be read back) frames are sent as they are drawn, and the boot log
  says so as information, not an error. Scenes that set them keep what they
  set.
