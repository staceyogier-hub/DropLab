// ADIS ADR firmware — hal/display.h
// Sync Master status display interface. No Arduino, no register values.
//
// The 4-line content + fault-invert flag is produced by the framework-free
// MasterController (core/master_app.h, host-tested); this interface only pushes
// that model to a panel. The concrete SSD1306 driver lives in drivers/.
#pragma once

#include "core/master_app.h"  // DisplayModel

namespace adis {
namespace hal {

class IDisplay {
 public:
  virtual ~IDisplay() = default;
  virtual bool begin() = 0;                   // true once the panel is up
  virtual void show(const DisplayModel& m) = 0;  // render the 4 lines + invert
};

}  // namespace hal
}  // namespace adis
