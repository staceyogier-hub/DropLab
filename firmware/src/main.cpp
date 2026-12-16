// ADIS ADR firmware — src/main.cpp (ADR node entry point)
//
// Wires the whole node together: a hardware-timed IntervalTimer scheduler (Rule
// 2) fires the Sampler from an ISR; the Sampler pushes into the SPSC ring (Rule
// 3); the main loop drains the ring, feeding each sample's trigger scalars to
// the NodeController (core/node_state.h). The controller owns the capture state
// machine (IDLE/CONFIG/ARMED/LOGGING/POST/OFFLOAD) and trigger logic (Rule 7);
// it returns NodeOutcomes that this file applies to the LogWriter/SdLogSink
// (open a fresh file, flush pre-trigger history, write the trigger record,
// close). A USB-serial console drives it; a 1 Hz-flush keeps a power loss cheap
// (Rule 7); the hardware watchdog restarts a stalled node, which then re-arms
// onto a NEW file so a restart during a capture yields a second, non-overlapping
// file.
//
// SKELETON boundaries (Rule 11): the sensor HAL inputs are null unless the
// -D ADIS_FAKE_SENSORS bench flag substitutes on-target fakes, so without it the
// node reports its required sensors ABSENT and refuses to arm (honest — no
// invented sensor behaviour). The radio driver (drivers/rfm95_radio) is a stub,
// so the (host-tested) control-link logic is wired but inert until that physical
// layer is written. The Sync Master build has its own entry point in
// syncmaster.cpp.

#include "config.h"

#if ADIS_ROLE != ADIS_ROLE_SYNCMASTER

#include <Arduino.h>
#include <EEPROM.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include "app/bus_guard.h"
#include "app/drdy_scheduler.h"
#include "app/interval_scheduler.h"
#include "app/node_watchdog.h"
#include "app/power.h"
#include "app/sampling.h"
#include "app/serial_console.h"
#include "app/teensy_clock.h"
#include "board_pins.h"
#include "core/calibration.h"
#include "core/console_parser.h"
#include "core/dock_state.h"
#include "core/control_packet.h"
#include "core/log_format.h"
#include "core/log_naming.h"
#include "core/log_writer.h"
#include "core/node_state.h"
#include "core/radio_link.h"
#include "core/time_anchor.h"
#include "core/timebase.h"
#include "drivers/ads1220_load_adc.h"
#include "drivers/battery_adc.h"
#include "drivers/rfm95_radio.h"
#include "drivers/sd_log_sink.h"
#include "platform.h"

#if defined(ADIS_FAKE_SENSORS)
#include "app/fake_target_sensors.h"
#endif

namespace {
using namespace adis;

// Firmware version (major<<16)|(minor<<8)|patch, stamped into the log header.
constexpr std::uint32_t kFirmwareVersion = (1u << 16) | (1u << 8) | 0u;  // 1.1.0
const char* const kVersionString = "1.1.0";

// This node's index in the Sync Master roll-call (0..kExpectedNodeCount-1).
// --- hardware + core objects ---
TeensyClock g_clock;
Timebase g_time;  // disciplined UTC timebase (Rule 6); defaults from config.h
drivers::SdLogSink g_sink;
LogWriter g_writer(g_sink);
// Name of the capture file currently open, for the console `arm` reply / status.
char g_open_name[lognaming::kMaxLogNameLen] = {0};
// Force nodes (CANOPY/EXTRACT/TENSION) clock each sample off the ADS1220 DRDY edge
// (open question #3, resolved); STRUCT keeps the IntervalTimer. The fake-sensor
// bench images have no real DRDY, so they stay on the IntervalTimer too.
#if (ADIS_ROLE == ADIS_ROLE_TENSION) && !defined(ADIS_FAKE_SENSORS)
// Rev B: one DRDY interrupt PER load channel (pins 15/23/24/25/28). Each ADS1220
// runs on its own internal oscillator, so there is no shared sample clock.
DrdyScheduler g_scheduler(g_clock, pins::kLoadAdcDrdy, config::kLoadChannels);
#elif ((ADIS_ROLE == ADIS_ROLE_CANOPY) || (ADIS_ROLE == ADIS_ROLE_EXTRACT)) && \
    !defined(ADIS_FAKE_SENSORS)
DrdyScheduler g_scheduler(g_clock, pins::kLoadAdcDrdy0);  // one load channel
#else
IntervalTimerScheduler g_scheduler(g_clock);
#endif
NodeController g_ctrl;
CalibrationStore g_cal;
// Dock / charge interlock (Rev B, active-low CHG_STAT pin 4 + DOCK_DET pin 8).
// A docked node is on/near charge in the aircraft or handling area: it must not
// arm and its transmitter must be inhibited (core/dock_state.h). Polled in loop().
DockState g_dock;
bool g_charger_fault_prev = false;
// RFM95W on SPI1 (its own bus, main-loop only). MISO1 must be moved to pin 39
// (the SPI1 default MISO1 is pin 1, the GNSS serial pin). Stub until SX127x init.
drivers::Rfm95Radio g_radio(SPI1, pins::kRadioCs, pins::kRadioRst,
                            pins::kRadioInt, pins::kRadioMiso1);
NodeLink g_link;

#if defined(ADIS_FAKE_SENSORS)
faketarget::FakeHighG g_fhg;
faketarget::FakeImu g_fimu;
faketarget::FakeBaro g_fbaro;
faketarget::FakeLoadAdc g_fload(config::kLoadChannels);
faketarget::FakeBattery g_battmon;
#else
drivers::BatteryAdc g_battmon(pins::kBatterySense);
#endif
PowerMonitor g_power(g_battmon, config::kLowBatteryVolts);

// Real ADS1220 load links for the TENSION role (see drivers/ads1220_load_adc.h).
// Motion-role sensor drivers (high-g/IMU/baro) are not written yet, so those
// real builds still report their sensors absent.
#if !defined(ADIS_FAKE_SENSORS) && (ADIS_ROLE == ADIS_ROLE_TENSION)
drivers::Ads1220LoadAdc g_load(pins::kLoadAdcCs, config::kLoadChannels,
                               pins::kLoadAdcDrdy0, g_cal);
// Rev B: the ADS1220s run on independent internal oscillators (no shared clock),
// so the per-channel MEASURED rate (Sampler::channelRateHz, stamped into the log
// header) replaces the old once-a-second shared-clock "out of step" cross-check.
#endif

Sampler::Inputs makeInputs() {
  Sampler::Inputs in;
  in.clock = &g_clock;
  in.time = &g_time;
#if defined(ADIS_FAKE_SENSORS)
  if (config::kHasHighG) in.highg = &g_fhg;
  if (config::kHasImu) in.imu = &g_fimu;
  if (config::kHasBaro) in.baro = &g_fbaro;
  if (config::kHasLoadAdc) in.load = &g_fload;
#elif ADIS_ROLE == ADIS_ROLE_TENSION
  in.load = &g_load;  // real ADS1220 load links
#endif
  return in;  // other real sensor drivers are TBD -> null without the bench flag
}
Sampler g_sampler(makeInputs());

// How much post-trigger data to pre-allocate for, beyond the pre-trigger window.
constexpr float kPostTriggerSeconds = config::kPostTriggerSeconds;

std::uint32_t g_last_flush_ms = 0;

// SD write-latency instrumentation (diagnostic; logged as a type-4 record once
// per flush — see docs/log-format.md). Sample timestamps cannot show write
// latency (samples are stamped at acquisition in the ISR, not when they reach
// the card), so we time the SD write bursts and the flush directly and log the
// per-interval worst case for tools/adr_report.py to histogram.
std::uint32_t g_wlat_max_us = 0;   // worst write burst since the last record
std::uint16_t g_wlat_bursts = 0;   // write bursts counted in this interval
void recordWriteBurst(std::uint32_t us) {
  if (us > g_wlat_max_us) g_wlat_max_us = us;
  if (g_wlat_bursts < 0xFFFFu) ++g_wlat_bursts;
}

// --- EEPROM persistence (re-arm + next file index + radio inhibit across a
// watchdog reset). tx_inhibit is stored so a watchdog restart does NOT silently
// re-enable the node transmitter; a blank EEPROM defaults it to 1 (INHIBITED). --
struct PersistState {
  std::uint32_t magic;
  std::uint32_t next_index;
  std::uint8_t armed;
  std::uint8_t tx_inhibit;  // 1 = node transmitter inhibited (safe power-up default)
};
// Magic bumped "ADR1"->"ADR2" with the layout change, so a board carrying the old
// 3-field record re-initialises to the safe defaults (transmitter INHIBITED).
constexpr std::uint32_t kPersistMagic = 0x41445232u;  // "ADR2"
constexpr int kPersistAddr = 0;
PersistState g_ps{kPersistMagic, 0, 0, 1};  // tx_inhibit = 1 (INHIBITED) by default

void persist() { EEPROM.put(kPersistAddr, g_ps); }

std::int64_t nowUtcUs() {
  return static_cast<std::int64_t>(
      std::llround(g_time.toUtc(g_clock.ticks()) * 1.0e6));
}

logfmt::HeaderInfo buildHeader() {
  logfmt::HeaderInfo h;
  h.firmware_version = kFirmwareVersion;
  h.role = ADIS_ROLE;
  h.row_rate_hz = config::kSampleRateHz;
  h.time_source = static_cast<std::uint8_t>(g_time.state());
  h.start_utc_us = nowUtcUs();
  h.est_time_error_us =
      static_cast<std::int64_t>(std::llround(g_time.estErrorS() * 1.0e6));
  const char* id = g_cal.hasNodeId() ? g_cal.nodeId() : config::kRoleName;
  std::snprintf(h.node_id, sizeof h.node_id, "%s", id);  // safe copy + NUL
  if (g_cal.hasNodeId())
    std::snprintf(h.calibration_id, sizeof h.calibration_id, "%s",
                  g_cal.nodeId());
  g_sampler.describeChannels(h);

  // Calibration provenance (Rule 8 / item 4): a TENSION capture carries the
  // exact per-channel zero + scale it used, and is marked calibrated only when
  // EVERY active load channel actually has a non-zero scale — so an
  // uncalibrated capture is flagged, never silently scaled by defaults that
  // look real. Motion roles carry no per-channel load calibration, so the
  // arrays stay zero and the flag stays false (honest: these columns are raw).
#if ADIS_ROLE == ADIS_ROLE_TENSION
  for (std::uint16_t c = 0;
       c < config::kLoadChannels && c < logfmt::kMaxChannels; ++c) {
    h.cal_zero[c] = g_cal.channel(static_cast<std::uint8_t>(c)).zero_count;
    h.cal_scale[c] = g_cal.channel(static_cast<std::uint8_t>(c)).kN_per_count;
    // Per-channel measured rate seen so far (0 until enough edges; sampling runs
    // from setup(), so by arm time this reflects the device's real rate). Rule 11:
    // the value is UNVERIFIED until a real ADS1220 drives the DRDY edges.
    h.channel_rate_hz[c] = g_sampler.channelRateHz(c);
  }
  h.calibration_in_use = g_cal.calibrated(config::kLoadChannels);
#else
  h.calibration_in_use = false;
#endif
  return h;
}

std::uint64_t preallocBytes() {
  const float secs = config::kPretriggerSeconds + kPostTriggerSeconds;
  const std::uint64_t rows =
      static_cast<std::uint64_t>(static_cast<float>(config::kSampleRateHz) * secs);
  return logfmt::kHeaderSize +
         rows * logfmt::sampleRecordSize(Sampler::channelCount()) +
         logfmt::kFooterSize;
}

// Apply a controller decision to the log/SD layer.
void applyOutcome(const NodeOutcome& o) {
  if (o.open_file) {
    // Non-destructive naming (open question #10): "<id>_<index>.BIN" where <id>
    // is this file's own header node_id and <index> is the monotonic,
    // EEPROM-persisted counter. Pick the first index >= the counter whose name
    // does NOT already exist on the card, so a wrap or an EEPROM reset can never
    // overwrite an older capture; openPath() then opens it O_EXCL.
    const char* id = g_cal.hasNodeId() ? g_cal.nodeId() : config::kRoleName;
    std::uint32_t used = o.file_index;
    char name[lognaming::kMaxLogNameLen];
    const bool got = lognaming::nextFreeIndex(
        id, o.file_index, [](const char* p) { return g_sink.exists(p); },
        10000u, &used);
    if (got && lognaming::formatLogName(name, sizeof name, id, used) > 0 &&
        g_sink.openPath(name)) {
      std::snprintf(g_open_name, sizeof g_open_name, "%s", name);
      // If the header/pre-allocation cannot be written (card full or failing at
      // arm), do NOT enter a capture believing a file is open: raise a fault so
      // the node refuses to arm rather than log nothing (Rule 4).
      if (!g_writer.begin(buildHeader(), preallocBytes())) {
        g_sink.close();
        g_ctrl.setCardReady(false);
        g_ctrl.setFault(true);
        Serial.println(F("FAULT: could not open/preallocate log file (card full?)"));
      }
    } else {
      g_ctrl.setCardReady(false);
      g_ctrl.setFault(true);
      Serial.println(F("FAULT: could not create log file on SD (card full?)"));
    }
    // Persist the NEXT index past the one actually used so a reboot continues
    // the monotonic sequence and skips the file just written.
    g_ctrl.seedFileIndex(used + 1u);
    g_ps.next_index = g_ctrl.nextFileIndex();
    g_wlat_max_us = 0;  // fresh write-latency accounting for the new file
    g_wlat_bursts = 0;
    persist();
  }
  if (o.flush_pretrigger && g_writer.open()) g_sampler.flushPretrigger(g_writer);
  if (o.write_trigger && g_writer.open()) {
    g_writer.writeTrigger(
        static_cast<std::int64_t>(std::llround(o.trigger.t_s * 1.0e6)),
        static_cast<std::uint8_t>(o.trigger.source), 0, o.trigger.value);
  }
  if (o.close_file && g_writer.open()) {
    g_writer.finish(nowUtcUs(), g_sampler.overruns());
    g_sink.close();
  }
  if (o.persist_armed_changed) {
    g_ps.armed = o.persist_armed_value ? 1u : 0u;
    persist();
  }
}

// Card-full / SD write failure handling (Rule 4). drainToWriter() stops at a
// failed record write but can only return a count, so the capture would
// otherwise run on writing nothing. If the writer latched a write failure,
// stop the capture cleanly: finish the file best-effort (the footer write may
// itself fail, but the sink is still closed), raise a fault, and drive the
// controller back to IDLE so the operator sees a stopped, closed capture rather
// than a silently empty one. Returns true if it stopped a capture.
bool stopOnWriteFailure() {
  if (!g_writer.open() || !g_writer.writeFailed()) return false;
  Serial.println(F("FAULT: SD write failed mid-capture (card full?) — stopping"));
  g_writer.finish(nowUtcUs(), g_sampler.overruns());  // best-effort footer + close
  g_sink.close();
  g_ctrl.setFault(true);
  g_ctrl.setCardReady(false);
  // Walk the state machine out of the capture (LOGGING -> POST -> IDLE). The
  // close_file side effects are no-ops now the writer is closed (guarded by
  // g_writer.open()), but this returns the controller to a clean IDLE.
  applyOutcome(g_ctrl.disarm());
  applyOutcome(g_ctrl.postDrained());
  return true;
}

// Trigger feed: called by the Sampler for each drained sample while ARMED.
struct TapCtx {
  NodeOutcome outcome{};
  bool valid = false;
};
void sampleTap(void* v, double t_s, float g, bool have_g, float kN,
               bool have_kN) {
  TapCtx* c = static_cast<TapCtx*>(v);
  if (c->valid) return;  // already fired this batch
  const NodeOutcome o = g_ctrl.onSample(t_s, g, have_g, kN, have_kN);
  if (o.flush_pretrigger || o.write_trigger) {
    c->outcome = o;
    c->valid = true;
  }
}

// Drain timebase state changes to the log + serial (Rule 6).
void logTimeStateChanges() {
  Timebase::StateChange ev[8];
  const std::size_t n = g_time.drainStateChanges(ev, 8);
  for (std::size_t i = 0; i < n; ++i) {
    const std::int64_t e_us =
        static_cast<std::int64_t>(std::llround(ev[i].est_err_s * 1.0e6));
    if (g_writer.open()) {
      g_writer.writeTimeState(
          static_cast<std::int64_t>(std::llround(ev[i].utc_s * 1.0e6)),
          static_cast<std::uint8_t>(ev[i].to),
          static_cast<std::uint8_t>(g_time.source()), e_us);
    }
    Serial.print(F("timebase state="));
    Serial.print(static_cast<int>(ev[i].to));
    Serial.print(F(" est_err_us="));
    Serial.println(static_cast<long>(e_us));
  }
}

// --- radio control link (inert until the RFM95W driver is written) ---

// Deferred PING reply: the node answers in a time slot derived from its
// roll-call index (core/radio_link.h) so up to kExpectedNodeCount nodes never
// collide on one PING. The reply is stashed here and transmitted once millis()
// reaches the slot, so the (hardware-timed) sample path is never blocked waiting
// for the slot (Rule 3).
bool g_reply_pending = false;
std::uint32_t g_reply_at_ms = 0;
std::size_t g_reply_len = 0;
std::uint8_t g_reply_buf[control::kReplyWireSize];


// Bounded, always-NUL-terminating copy into a fixed wire field. Same result as
// snprintf(dst, cap, "%s", src) but without the -Wformat-truncation diagnostic
// snprintf raises for a variable-length id (a calibration node id) copied into
// the shorter on-wire field — the truncation is intended and safe.
void setIdField(char* dst, std::size_t cap, const char* src) {
  std::size_t i = 0;
  for (; src && src[i] != '\0' && i + 1 < cap; ++i) dst[i] = src[i];
  if (cap > 0) dst[i] = '\0';
}

void handleRadio(const control::Packet& p) {
  // Hearing a VALID master command (this frame already passed onFrame's magic +
  // CRC + new-sequence checks) is the node's evidence that the master's radio is
  // on — i.e. the operator is clear of the aircraft — so lift the transmit
  // inhibit and persist it, once. Until then the node has been receiving but
  // staying radio-silent (the power-up safe default).
  if (g_link.transmitInhibited() && !g_dock.docked()) {
    g_link.setTransmitInhibit(false);
    g_ps.tx_inhibit = 0;
    persist();
  }
  switch (p.command) {
    case control::Command::Arm:
      if (g_dock.docked()) break;  // refuse arm while docked (Rev B safety)
      applyOutcome(g_ctrl.arm());
      break;
    case control::Command::Trigger:
      applyOutcome(g_ctrl.onRadioTrigger(g_time.toUtc(g_clock.ticks())));
      break;
    case control::Command::Disarm:
      applyOutcome(g_ctrl.disarm());
      break;
    case control::Command::Sync:
      // Discipline the timebase to the Sync Master beacon (Rule 6): p.epoch is
      // the master's UTC seconds at transmit; onBeacon() adds the fixed airtime
      // latency (config::kBeaconRadioLatencyS) internally.
      g_time.onBeacon(g_clock.ticks(), p.epoch);
      break;
    case control::Command::Ping: {
      // Answer the roll-call ONLY with a recognised roster node_id. An
      // un-provisioned node (no SD node_id) or one whose id is not in the
      // 12-entry roster stays SILENT (owner decision 2026-12-12) rather than
      // reply under another node's identity or collide in slot 0 — either would
      // inject a false "present" into the master's roll-call. Receive is never
      // gated, so the node still logs; the master shows it as non-answering.
      const char* rcid = g_cal.hasNodeId() ? g_cal.nodeId() : nullptr;
      std::uint32_t slot_ms = 0;
      if (!rollCallReplyPlan(rcid, &slot_ms)) break;  // silent until provisioned
      // Build this node's 0xAE reply (identity + housekeeping — telemetry, not
      // sensor data, Rule 1) and queue it for our ID-derived slot.
      control::NodeReply r;
      setIdField(r.node_id, sizeof r.node_id, rcid);
      r.state = static_cast<std::uint8_t>(g_ctrl.state());
      long dv = std::lround(g_power.volts() * 10.0f);
      if (dv < 0) dv = 0;
      if (dv > 255) dv = 255;
      r.battery_dV = static_cast<std::uint8_t>(dv);
      r.time_source = static_cast<std::uint8_t>(g_time.source());
      long eus = std::lround(g_time.estErrorS() * 1.0e6);
      if (eus < 0) eus = 0;
      r.time_err_us = static_cast<std::uint32_t>(eus);
      r.overrun_count = static_cast<std::uint32_t>(g_sampler.overruns());
      g_reply_len = g_link.buildReply(r, g_reply_buf, sizeof g_reply_buf);
      g_reply_at_ms = millis() + slot_ms;
      g_reply_pending = (g_reply_len > 0);
      break;
    }
    default:
      break;  // a node never acts on a node reply (0xAE)
  }
}

void serviceRadio() {
  if (!g_radio.poll()) return;
  std::uint8_t buf[control::kWireSize];
  std::size_t len = 0;
  while (g_radio.receive(buf, sizeof buf, len)) {
    control::Packet pkt;
    if (g_link.onFrame(buf, len, pkt)) handleRadio(pkt);
  }
}

// Transmit a queued PING reply once its slot has arrived (non-blocking; the
// subtraction is wrap-safe for the 32-bit millis() counter). The send goes
// through NodeLink::transmit — the SINGLE node transmit choke — so a frame is
// handed to the radio HAL only when the transmitter is not inhibited. The queue
// is cleared either way (a dropped reply is not retried; the master re-PINGs).
void serviceReplyQueue() {
  if (!g_reply_pending) return;
  if (static_cast<std::int32_t>(millis() - g_reply_at_ms) < 0) return;
  g_link.transmit(g_radio, g_reply_buf, g_reply_len);  // no-op while inhibited
  g_reply_pending = false;
}

// --- status LED patterns (documented in docs/led-patterns.md) ---
bool renderLed(LedPattern p, std::uint32_t ms) {
  switch (p) {
    case LedPattern::Armed:      return true;                       // steady on
    case LedPattern::Logging:    return (ms / 100u) & 1u;           // fast 5 Hz
    case LedPattern::Fault:      return (ms / 50u) & 1u;            // stutter 10 Hz
    case LedPattern::LowBattery: return (ms % 2000u) < 60u;         // brief blip
    case LedPattern::TimeLocked: {
      const std::uint32_t t = ms % 1000u;                          // double blink
      return (t < 90u) || (t >= 180u && t < 270u);
    }
    case LedPattern::Idle:
    default:                     return (ms / 500u) & 1u;           // slow 1 Hz
  }
}

// Raw ADC count for a load channel (for `cal zero`). The ADS1220 driver is not
// written yet, so no live raw count is available; 0 until it is (Rule 11/12).
std::int32_t latestRawCount(std::uint8_t ch) {
#if !defined(ADIS_FAKE_SENSORS) && (ADIS_ROLE == ADIS_ROLE_TENSION)
  return g_load.lastRaw(ch);
#else
  (void)ch;
  return 0;  // no live load ADC in this build (fake sensors / motion roles)
#endif
}

// --- console ---
void printHelp(Stream& out) {
  out.println(F("commands:"));
  out.println(F("  help | status | role | version | selftest"));
  out.println(F("  id <NAME> | arm | disarm | mark"));
  out.println(F("  cal show | cal zero <ch> | cal set <ch> <kN_per_count>"));
  out.println(F("  ls | dump <file>"));
}

void printSensors(Stream& out) {
#if defined(ADIS_FAKE_SENSORS)
  const char* tag = "FAKE";
#else
  const char* tag = "no-driver";
#endif
  if (config::kHasHighG) { out.print(F(" highg:")); out.print(tag); }
  if (config::kHasImu)   { out.print(F(" imu:")); out.print(tag); }
  if (config::kHasBaro)  { out.print(F(" baro:")); out.print(tag); }
  if (config::kHasLoadAdc){ out.print(F(" load:")); out.print(tag); }
}

void printStatus(Stream& out) {
  out.print(F("state=")); out.print(g_ctrl.stateName());
  out.print(F(" role=")); out.print(config::kRoleName);
  out.print(F(" time_src=")); out.print(static_cast<int>(g_time.source()));
  out.print(F(" est_err_us="));
  out.print(static_cast<long>(std::llround(g_time.estErrorS() * 1.0e6)));
  out.print(F(" batt_v=")); out.print(g_power.volts(), 2);
  out.print(F(" card_free_KiB="));
  out.print(static_cast<unsigned long>(g_sink.freeBytes() / 1024u));
  out.print(F(" overruns="));
  out.print(static_cast<unsigned long>(g_sampler.overruns()));
  out.print(F(" sensors:")); printSensors(out);
  out.println();
}

void printCal(Stream& out) {
  out.print(F("cal node_id="));
  out.println(g_cal.hasNodeId() ? g_cal.nodeId() : "UNSET");
  for (std::uint8_t c = 0; c < CalibrationStore::kChannels; ++c) {
    out.print(F("  ch")); out.print(c);
    out.print(F(" zero=")); out.print(static_cast<long>(g_cal.channel(c).zero_count));
    out.print(F(" kN_per_count="));
    out.println(g_cal.channel(c).kN_per_count, 8);
  }
}

class ConsoleHandler : public IConsoleHandler {
 public:
  void onCommand(const ParsedCommand& pc, Stream& out) override {
    switch (pc.cmd) {
      case ConsoleCmd::Empty:
        break;
      case ConsoleCmd::Help:
        printHelp(out);
        break;
      case ConsoleCmd::Version:
        out.print(F("ADIS ADR firmware ")); out.print(kVersionString);
        out.print(F(" role=")); out.println(config::kRoleName);
        break;
      case ConsoleCmd::Role:
        out.print(F("role=")); out.println(config::kRoleName);
        break;
      case ConsoleCmd::Status:
        printStatus(out);
        break;
      case ConsoleCmd::Id:
        if (pc.text[0]) {
          g_cal.setNodeId(pc.text);
          out.print(F("id=")); out.println(g_cal.nodeId());
        } else {
          out.print(F("id="));
          out.println(g_cal.hasNodeId() ? g_cal.nodeId() : "UNSET");
        }
        break;
      case ConsoleCmd::Selftest:
        out.print(F("selftest role=")); out.print(config::kRoleName);
        out.print(F(" sensors:")); printSensors(out);
        out.print(F(" card=")); out.print(g_sink.mounted() ? F("ok") : F("absent"));
        out.print(F(" time_src=")); out.println(static_cast<int>(g_time.source()));
        break;
      case ConsoleCmd::Arm: {
        if (g_dock.docked()) {
          out.println(F("arm refused: docked (charge/dock power present)"));
          break;
        }
        const NodeOutcome o = g_ctrl.arm();
        applyOutcome(o);
        if (o.refusal != ArmRefusal::None) {
          out.print(F("arm refused: "));
          out.println(NodeController::refusalName(o.refusal));
        } else {
          out.print(F("armed, file "));
          out.println(g_open_name[0] ? g_open_name : "(none)");
        }
        break;
      }
      case ConsoleCmd::Disarm:
        applyOutcome(g_ctrl.disarm());
        out.println(F("disarm"));
        break;
      case ConsoleCmd::Mark:
        applyOutcome(g_ctrl.onManualMark(g_time.toUtc(g_clock.ticks())));
        out.println(F("mark"));
        break;
      case ConsoleCmd::CalShow:
        printCal(out);
        break;
      case ConsoleCmd::CalZero:
        if (pc.channel >= 0 && pc.channel < CalibrationStore::kChannels) {
          g_cal.setZeroCount(static_cast<std::uint8_t>(pc.channel),
                             latestRawCount(static_cast<std::uint8_t>(pc.channel)));
          out.print(F("cal zero ch")); out.println(pc.channel);
        } else {
          out.println(F("cal zero: bad channel"));
        }
        break;
      case ConsoleCmd::CalSet:
        if (pc.channel >= 0 && pc.channel < CalibrationStore::kChannels &&
            pc.has_value) {
          g_cal.setScale(static_cast<std::uint8_t>(pc.channel), pc.value);
          out.print(F("cal set ch")); out.print(pc.channel);
          out.print(F(" = ")); out.println(pc.value, 8);
        } else {
          out.println(F("cal set: bad channel/value"));
        }
        break;
      case ConsoleCmd::Ls:
        g_sink.listFiles(out);
        break;
      case ConsoleCmd::Dump: {
        if (g_ctrl.offloadStart().refusal != ArmRefusal::None) {
          out.println(F("dump refused: capture in progress"));
          break;
        }
        g_scheduler.stop();  // pause sampling while offloading
        if (!g_sink.dumpFile(pc.text, out)) out.println(F("dump: file not found"));
        g_scheduler.start(config::kSampleRateHz, &g_sampler);
        g_ctrl.offloadDone();
        break;
      }
      case ConsoleCmd::Unknown:
      default:
        out.println(F("unknown command (try 'help')"));
        break;
    }
  }
};

ConsoleHandler g_handler;
SerialConsole g_console(Serial, g_handler);

void loadCalibrationFromSd() {
  char buf[1024];
  const std::size_t n = g_sink.readFile("CALIB.TXT", buf, sizeof buf);
  if (n == 0) return;
  for (char* line = std::strtok(buf, "\r\n"); line;
       line = std::strtok(nullptr, "\r\n")) {
    g_cal.applyLine(line);
  }
}

// Drive every chip-select on the ADR carrier HIGH (deselected) before any SPI
// bus is started, so no two devices can answer at once during start-up — this
// includes the CS pins of devices a given role does not sample (one talker at
// reset). The ADS1220 (SPI) and radio (SPI1) drivers also idle their own CS in
// begin(); doing it here first guarantees the ordering across both buses.
void idleAllChipSelects() {
  const std::uint8_t cs[] = {
      pins::kHighGCs,      pins::kImuCs,        pins::kLoadAdcCs[0],
      pins::kLoadAdcCs[1], pins::kLoadAdcCs[2], pins::kLoadAdcCs[3],
      pins::kLoadAdcCs[4], pins::kRadioCs,
  };
  for (std::uint8_t pin : cs) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);
  }
}

}  // namespace

void setup() {
  pinMode(pins::kStatusLed, OUTPUT);
  digitalWrite(pins::kStatusLed, HIGH);

  // Single talker at reset: deselect every SPI device before any bus begin().
  idleAllChipSelects();

  // Wired trigger INPUT from the Sync Master: defined idle level when unplugged.
  pinMode(pins::kTrigIn, INPUT_PULLUP);

  // Dock / charge sense (Rev B): active-low, open-drain with pull-ups. Read once
  // up front so a node powered on while docked starts inhibited and refuses to arm.
  pinMode(pins::kChargeStatus, INPUT_PULLUP);
  pinMode(pins::kDockDetect, INPUT_PULLUP);
  g_dock.updateDockDetect(digitalRead(pins::kDockDetect) == HIGH);
  g_dock.updateChargeStatus(digitalRead(pins::kChargeStatus) == HIGH, millis());

  Serial.begin(115200);
  g_console.begin();

  // Restore the re-arm flag + next file index + radio inhibit from EEPROM
  // (survives a reset). A blank/old record re-inits to the safe default, which
  // leaves the node transmitter INHIBITED.
  EEPROM.get(kPersistAddr, g_ps);
  if (g_ps.magic != kPersistMagic) {
    g_ps = PersistState{kPersistMagic, 0, 0, 1};  // tx_inhibit = 1 (INHIBITED)
    persist();
  }
  g_ctrl.seedFileIndex(g_ps.next_index);
  // The node powers up (and watchdog-reboots) with its transmitter in the STORED
  // inhibit state. Default is INHIBITED: it will not answer a PING until it has
  // heard a valid master command (handleRadio lifts the inhibit) — so a node
  // powered in/near the aircraft, where the master is RADIO OFF, stays silent.
  g_link.setTransmitInhibit(g_ps.tx_inhibit != 0);
  // A node powered up while docked stays inhibited regardless of the stored flag.
  if (g_dock.docked()) g_link.setTransmitInhibit(true);

  // Timebase anchor (RTC fallback) until the GNSS PPS / Sync Master beacon
  // drivers feed g_time.onPpsEdge() / onBeacon() to discipline it. anchorFromRtc
  // feeds onRtc ONLY when the RTC returns a real reading; the DS3231 driver is
  // not written yet (Rule 11), so NullRtc.readUtc() fails and the timebase keeps
  // its honest "unknown" error bound rather than claiming RTC-grade time for a
  // fabricated epoch. Swap NullRtc for the real driver (drivers/) when it lands.
  NullRtc g_rtc;
  anchorFromRtc(g_rtc, g_time, g_clock.ticks());

  // Bring up the card + sensors, load calibration, and tell the controller what
  // it has to work with.
  const bool card_ok = g_sink.begin();
  g_ctrl.setCardReady(card_ok);
  if (card_ok) loadCalibrationFromSd();

  g_radio.begin();  // stub: returns not-ready until the SX127x driver is written

  const bool begin_ok = g_sampler.begin();
#if defined(ADIS_FAKE_SENSORS)
  (void)begin_ok;
  g_ctrl.setSensorsHealthy(true);      // on-target fakes are always "present"
#elif ADIS_ROLE == ADIS_ROLE_TENSION
  g_ctrl.setSensorsHealthy(begin_ok);  // ADS1220 load links verified in begin()
#else
  (void)begin_ok;
  g_ctrl.setSensorsHealthy(false);     // motion sensor drivers not written (Rule 11)
#endif

  g_ctrl.setTimeLocked(g_time.locked());
  if (g_power.poll()) g_ctrl.setBatteryLow(g_power.low());

  // Leave CONFIG. If we were armed/logging when a watchdog reset hit, re-arm
  // onto a fresh file (a second, non-overlapping capture).
  applyOutcome(g_ctrl.configComplete(/*rearm_requested=*/g_ps.armed != 0));

  // Hardware watchdog: reset the board if loop() stalls past the timeout.
  watchdogBegin(config::kWatchdogTimeoutMs);

  g_scheduler.start(config::kSampleRateHz, &g_sampler);  // hardware-timed (Rule 2)
  // Sensor configuration above happened from the main loop with the sampling
  // interrupt not yet running; from here the sampling ISR owns SPI (open question
  // #7). Main-loop SPI sites must guard with ADIS_ASSERT_MAIN_LOOP_SPI().
  adis::samplingOwnsSpi() = true;
  g_last_flush_ms = millis();
}

void loop() {
  g_console.poll();
  watchdogFeed();

  // Battery: a low pack stops an in-progress capture cleanly (Rule: close file).
  if (g_power.poll()) {
    g_ctrl.setBatteryLow(g_power.low());
    if (g_power.low() && g_ctrl.capturing()) applyOutcome(g_ctrl.disarm());
  }

  // Advance the disciplined timebase and persist any state change (Rule 6).
  g_time.service(g_clock.ticks());
  logTimeStateChanges();
  g_ctrl.setTimeLocked(g_time.locked());

  serviceRadio();       // control link (inert until the RFM95W driver lands)
  serviceReplyQueue();  // send a queued PING reply when its slot arrives

  // Dock / charge interlock (Rev B, active-low): read CHG_STAT (pin 4) and
  // DOCK_DET (pin 8). A docked node (DOCK_DET LOW = charge power present) must not
  // arm and must inhibit its transmitter — it is on/near charge in the aircraft or
  // handling area; a docked node mid-capture is stopped cleanly. A CHG_STAT ~2 Hz
  // flash is a charger safety-timer fault (annunciated once per edge). The arm
  // call sites gate on g_dock.docked(); the policy lives in core/dock_state.h.
  g_dock.updateDockDetect(digitalRead(pins::kDockDetect) == HIGH);
  g_dock.updateChargeStatus(digitalRead(pins::kChargeStatus) == HIGH, millis());
  if (g_dock.docked()) {
    g_link.setTransmitInhibit(true);                 // silent while docked
    if (g_ctrl.capturing()) applyOutcome(g_ctrl.disarm());
  }
  if (g_dock.chargerTimerFault() != g_charger_fault_prev) {
    g_charger_fault_prev = g_dock.chargerTimerFault();
    if (g_charger_fault_prev)
      Serial.println(F("WARN: charger safety-timer fault (CHG_STAT ~2 Hz flash)"));
  }

  switch (g_ctrl.state()) {
    case NodeState::Idle:
    case NodeState::Config:
    case NodeState::Armed: {
      // Roll samples through the pre-trigger history; feed triggers while ARMED.
      TapCtx ctx;
      g_sampler.drainToPretrigger(sampleTap, &ctx);
      if (ctx.valid) applyOutcome(ctx.outcome);  // trigger fired -> LOGGING
      break;
    }
    case NodeState::Logging: {
      const std::uint64_t before = g_writer.sampleCount();
      const std::uint32_t t0 = micros();
      g_sampler.drainToWriter(g_writer);  // stream live samples (Rule 3)
      if (g_writer.sampleCount() != before) recordWriteBurst(micros() - t0);
      if (stopOnWriteFailure()) break;  // card full -> clean stop (Rule 4)
      applyOutcome(g_ctrl.onTime(g_time.toUtc(g_clock.ticks())));  // post window?
      break;
    }
    case NodeState::Post: {
      const std::uint64_t before = g_writer.sampleCount();
      const std::uint32_t t0 = micros();
      g_sampler.drainToWriter(g_writer);   // drain the tail
      if (g_writer.sampleCount() != before) recordWriteBurst(micros() - t0);
      if (stopOnWriteFailure()) break;  // card full -> clean stop (Rule 4)
      applyOutcome(g_ctrl.postDrained());  // footer + close -> IDLE
      break;
    }
    case NodeState::Offload:
      break;  // sampling paused during offload
  }

  // Flush ≈1 Hz so a power loss costs at most ~1 s of data (Rule 7).
  const std::uint32_t now_ms = millis();
  if (g_writer.open() && (now_ms - g_last_flush_ms) >= 1000u) {
    g_last_flush_ms = now_ms;
    const std::uint32_t t0 = micros();
    g_writer.flush();
    recordWriteBurst(micros() - t0);  // the flush is the heaviest SD write
    // Log the interval's worst write burst so the bench report can histogram it.
    g_writer.writeWriteLatency(nowUtcUs(), g_wlat_max_us, g_wlat_bursts);
    g_wlat_max_us = 0;
    g_wlat_bursts = 0;
  }

  digitalWrite(pins::kStatusLed, renderLed(g_ctrl.led(), now_ms) ? HIGH : LOW);
}

#endif  // ADIS_ROLE != ADIS_ROLE_SYNCMASTER
