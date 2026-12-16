// ADIS ADR firmware — drivers/ssd1306_display.cpp
#include "drivers/ssd1306_display.h"

#if defined(ARDUINO)

namespace adis {
namespace drivers {

// SKELETON (Rule 11): no SSD1306 register init / framebuffer push is written
// here. Implement against a pinned OLED library (Adafruit_SSD1306 or U8g2) — the
// 128x64 panel init, the 6x8 text rows, and setInvertDisplay(m.invert) for the
// fault indication — then set ready_ = true. Until then the panel is reported
// absent and show() does nothing, so the (host-tested) display MODEL is wired but
// inert, like the RFM95 radio stub.
bool Ssd1306Display::begin() {
  ready_ = false;
  return ready_;
}

void Ssd1306Display::show(const DisplayModel& m) { (void)m; }

}  // namespace drivers
}  // namespace adis

#endif  // ARDUINO
