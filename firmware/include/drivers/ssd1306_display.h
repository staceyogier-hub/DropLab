// ADIS ADR firmware — drivers/ssd1306_display.h
//
// Concrete hal::IDisplay for the SSD1306 128x64 I2C OLED (SDA 18 / SCL 19).
//
// SKELETON (Rule 11): the SSD1306 init + framebuffer push is NOT written here —
// implement it against a PINNED library (e.g. adafruit/Adafruit SSD1306 or
// olikraus/U8g2), not guessed. Until then begin() reports the panel absent and
// show() is a no-op, exactly like the RFM95 radio stub. The display MODEL
// (core/master_app.h DisplayModel: 4 lines + fault-invert) is complete and
// host-tested; only this physical layer is outstanding. Teensy-only.
#pragma once

#include "hal/display.h"

namespace adis {
namespace drivers {

class Ssd1306Display : public hal::IDisplay {
 public:
  bool begin() override;                    // UNVERIFIED stub: false until written
  void show(const DisplayModel& m) override;  // no-op until the driver is written
  bool ready() const { return ready_; }

 private:
  bool ready_ = false;
};

}  // namespace drivers
}  // namespace adis
