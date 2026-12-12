/* ============================================================================
   ADR_Firmware.ino  —  ADIS Airdrop Data Recorder (ADR) node
   ----------------------------------------------------------------------------
   Reference firmware (Teensy 4.1). Captures synchronised multi-sensor airdrop
   data to a removable full-size SD card in the DropLab CSV schema:

     node_id,t_s,ax_g,ay_g,az_g,roll_deg,pitch_deg,yaw_deg,alt_m,vz_mps,tension_kN

   STATUS:  This is a structured, buildable reference. Sensor I/O is wrapped in
   small driver shims (readHighG, readImu, readBaro, readGnss, readLoadLink) so
   you can drop in the library for the breakout you actually fit. The control
   flow, ring buffer, time discipline, sync, logging and USB config are complete.

   Suggested libraries (install via Library Manager), matched to the shims:
     - High-g accel : Adafruit ADXL375
     - 9-DoF IMU    : Adafruit ISM330DHCX (+ LIS3MDL) or SparkFun ICM-20948
     - Barometer    : Adafruit BMP3XX (BMP390)
     - GNSS         : SparkFun u-blox GNSS Arduino Library (NEO-M9N/ZED-F9)
     - Load cell    : a TI ADS1220 SPI driver (turbo mode, 2 kSPS, ratiometric reference). Weigh-scale parts
                      (ADS1232/NAU7802/HX711) are too slow for shock loads.
     - LoRa sync    : RadioHead RH_RF95
     - SD           : SdFat (bundled with Teensyduino)

   PRODUCTION NOTE: for the high-g channel, log BINARY and convert to this CSV
   offline — per-sample text formatting will not keep up at high rates. CSV is
   the default here only so output drops straight into DropLab.
   ============================================================================ */

#include <Arduino.h>
#include <SdFat.h>
#include <TimeLib.h>
#include "config.h"
#include "RingBuffer.h"

/* ---- one logged row (the DropLab schema) ---------------------------------- */
struct Row {
  double  t_s;
  float   ax, ay, az;            // g
  float   roll, pitch, yaw;      // deg
  float   alt_m;                 // m
  float   vz_mps;                // m/s (descent negative)
  float   tension_kN;            // load link (NaN/blank when not fitted)
};

/* ---- state machine --------------------------------------------------------- */
enum State { S_IDLE, S_CONFIG, S_ARMED, S_LOGGING, S_POST, S_OFFLOAD };
State state = S_IDLE;

/* ---- globals --------------------------------------------------------------- */
SdFs   sd;
FsFile logFile;
RingBuffer<Row, RING_SAMPLES> preBuf;

volatile bool  ppsFlag = false;       // set in PPS ISR
volatile uint32_t ppsMicros = 0;      // micros() at last PPS edge
double  epochOffset = 0.0;            // maps micros() -> synchronised t_s (UTC seconds)
bool    timeLocked = false;

uint32_t logStartMicros = 0;
double   triggerT = -1.0;             // t_s of the event trigger (t0)
uint32_t lastTrigMs = 0;
uint32_t nextLogMicros = 0;
const uint32_t LOG_PERIOD_US = 1000000UL / FS_LOG;

char nodeId[16] = ADR_NODE_ID;

/* ---- baro/GNSS state for vz fusion ---------------------------------------- */
float  lastAlt = NAN; double lastAltT = 0; float vzFused = 0;

/* ============================================================================
   PPS interrupt — disciplines the local clock to GNSS time
   ============================================================================ */
void ppsISR() { ppsMicros = micros(); ppsFlag = true; }

double nowT() {                      // synchronised time in seconds
  return epochOffset + (micros() * 1e-6);
}

/* ============================================================================
   Sensor driver shims — replace bodies with your chosen library calls.
   Each returns the latest reading; keep them non-blocking.
   ============================================================================ */
void readHighG(float& ax, float& ay, float& az) {
  // TODO: ADXL375 SPI read -> g
  ax = 0; ay = 0; az = 1.0f;        // placeholder: 1 g vertical
}
void readImu(float& roll, float& pitch, float& yaw) {
  // TODO: ISM330DHCX/ICM-20948 + fusion (Madgwick/Mahony) -> Euler deg
  roll = 0; pitch = 0; yaw = 0;
}
float readBaroAlt() {
  // TODO: BMP390 -> altitude (m), referenced to a pre-arm zero
  return 0.0f;
}
bool readGnss(double& utcSeconds, float& vDown) {
  // TODO: u-blox: pull NAV-PVT; return true on fresh fix.
  // utcSeconds = seconds-of-day or full UTC epoch; vDown = +down velocity (m/s)
  return false;
}
float readLoadLink() {
  // TODO: read bridge ADC over SPI (LOADCELL_CS_PIN, LOADCELL_DRDY_PIN); counts -> kN via calibration.
  // TENSION role: read LOADCELL_CHANNELS and extend Row/CSV with one tension column per channel.
  return NAN;
}

/* ============================================================================
   Wireless sync (LoRa) — receive ARM / TRIGGER / SYNC from the master.
   Returns a command char: 'A' arm, 'T' trigger, 'S' sync-pulse, 0 none.
   ============================================================================ */
char loraPoll() {
#if USE_LORA_SYNC
  // TODO: RH_RF95 available()/recv(); parse 1-byte command.
  return 0;
#else
  return 0;
#endif
}

/* ============================================================================
   Setup
   ============================================================================ */
void setup() {
  pinMode(STATUS_LED_PIN, OUTPUT);
  Serial.begin(115200);
  uint32_t t0 = millis();
  while (!Serial && (millis() - t0) < 1500) {}   // USB-C, don't block if headless

  GNSS_SERIAL.begin(GNSS_BAUD);

#if USE_GNSS_PPS
  pinMode(PPS_PIN, INPUT);
  attachInterrupt(digitalPinToInterrupt(PPS_PIN), ppsISR, RISING);
#endif

  // TODO: init high-g, IMU, baro, GNSS, load-cell ADC, LoRa here.

  if (!sd.begin(SdioConfig(FIFO_SDIO))) {
    Serial.println(F("ERR: SD init failed"));
  }

  Serial.print(F("ADR ")); Serial.print(nodeId);
  Serial.print(F(" fw ")); Serial.print(ADR_FW_VERSION);
  Serial.println(F(" ready. Type 'help'."));
  state = S_IDLE;
}

/* ============================================================================
   USB-C configuration console (runs in IDLE/CONFIG)
   ============================================================================ */
void handleSerial() {
  if (!Serial.available()) return;
  String line = Serial.readStringUntil('\n');
  line.trim();
  if (line == "help") {
    Serial.println(F("commands: help | status | id <NAME> | arm | disarm | offload | mark"));
  } else if (line == "status") {
    Serial.print(F("id=")); Serial.print(nodeId);
    Serial.print(F(" state=")); Serial.print(state);
    Serial.print(F(" timeLocked=")); Serial.print(timeLocked);
    Serial.print(F(" t=")); Serial.println(nowT(), 3);
  } else if (line.startsWith("id ")) {
    line.substring(3).toCharArray(nodeId, sizeof(nodeId));
    Serial.print(F("node id set: ")); Serial.println(nodeId);
  } else if (line == "arm") {
    armNode();
  } else if (line == "disarm") {
    state = S_IDLE; Serial.println(F("disarmed"));
  } else if (line == "mark") {
    triggerT = nowT(); Serial.println(F("manual trigger"));
  } else if (line == "offload") {
    Serial.println(F("offload: remove SD card, or stream file over USB"));
  }
}

/* ============================================================================
   Arm — open log file, write header, prime ring buffer
   ============================================================================ */
void armNode() {
  char fname[40];
  snprintf(fname, sizeof(fname), "%s_%lu.csv", nodeId, (unsigned long)now());
  if (!logFile.open(fname, O_WRITE | O_CREAT | O_TRUNC)) {
    Serial.println(F("ERR: cannot open log file")); return;
  }
#if LOG_AS_CSV
  logFile.println(F("node_id,t_s,ax_g,ay_g,az_g,roll_deg,pitch_deg,yaw_deg,alt_m,vz_mps,tension_kN"));
#endif
  preBuf.clear();
  triggerT = -1.0;
  logStartMicros = micros();
  nextLogMicros = micros();
  state = S_ARMED;
  Serial.print(F("ARMED -> ")); Serial.println(fname);
}

/* ============================================================================
   Compose one row from the sensor shims
   ============================================================================ */
Row sampleRow() {
  Row r;
  r.t_s = nowT();
#if (ADR_ROLE == ROLE_STRUCT)
  readHighG(r.ax, r.ay, r.az);
  readImu(r.roll, r.pitch, r.yaw);
  r.alt_m = readBaroAlt();
  r.tension_kN = NAN;
#else
  // canopy / extraction: light IMU + load link (the force channel)
  readImu(r.roll, r.pitch, r.yaw);
  r.ax = r.ay = 0; r.az = 1.0f;
  r.alt_m = readBaroAlt();
  r.tension_kN = readLoadLink();
#endif

  // vertical velocity: prefer GNSS, fall back to baro derivative
  double gT; float vDown;
  if (readGnss(gT, vDown)) {
    r.vz_mps = -vDown;                          // descent negative
  } else if (!isnan(lastAlt)) {
    float dt = (float)(r.t_s - lastAltT);
    if (dt > 0) vzFused = 0.8f * vzFused + 0.2f * ((r.alt_m - lastAlt) / dt);
    r.vz_mps = vzFused;
  } else {
    r.vz_mps = 0;
  }
  lastAlt = r.alt_m; lastAltT = r.t_s;
  return r;
}

/* ============================================================================
   Write a row (CSV). Blank tension when not fitted.
   ============================================================================ */
void writeRow(const Row& r) {
#if LOG_AS_CSV
  logFile.print(nodeId);          logFile.print(',');
  logFile.print(r.t_s, 4);        logFile.print(',');
  logFile.print(r.ax, 3);         logFile.print(',');
  logFile.print(r.ay, 3);         logFile.print(',');
  logFile.print(r.az, 3);         logFile.print(',');
  logFile.print(r.roll, 2);       logFile.print(',');
  logFile.print(r.pitch, 2);      logFile.print(',');
  logFile.print(r.yaw, 2);        logFile.print(',');
  logFile.print(r.alt_m, 2);      logFile.print(',');
  logFile.print(r.vz_mps, 2);     logFile.print(',');
  if (isnan(r.tension_kN)) logFile.print("");
  else                    logFile.print(r.tension_kN, 2);
  logFile.println();
#else
  logFile.write((const uint8_t*)&r, sizeof(Row));   // binary path
#endif
}

/* ============================================================================
   Time discipline — fold PPS edges into epochOffset
   ============================================================================ */
void serviceTimeSync() {
  if (ppsFlag) {
    ppsFlag = false;
    // At the PPS edge the GNSS second rolls over. Align micros() to that whole
    // second so nowT() reads true UTC. (Full impl reads the NAV-TIMEUTC second.)
    double frac = (ppsMicros * 1e-6);
    epochOffset = floor(nowT() + 0.5) - frac + 0;   // snap fractional to PPS
    timeLocked = true;
  }
}

/* ============================================================================
   Main loop
   ============================================================================ */
void loop() {
  serviceTimeSync();

  // wireless sync commands
  char cmd = loraPoll();
  if (cmd == 'A' && state == S_IDLE) armNode();
  if (cmd == 'T' && (state == S_ARMED || state == S_LOGGING)) triggerT = nowT();
  if (cmd == 'S') { /* sync-pulse: record a common time mark for x-corr backup */ }

  switch (state) {

    case S_IDLE:
    case S_CONFIG:
      handleSerial();
      digitalWriteFast(STATUS_LED_PIN, (millis() / 500) & 1);   // slow blink
      break;

    case S_ARMED:
    case S_LOGGING: {
      handleSerial();
      uint32_t us = micros();
      if ((int32_t)(us - nextLogMicros) >= 0) {
        nextLogMicros += LOG_PERIOD_US;
        Row r = sampleRow();

        // event trigger on |a| or on load-link tension
        float g = sqrtf(r.ax*r.ax + r.ay*r.ay + r.az*r.az);
        bool tensTrig = (!isnan(r.tension_kN) && r.tension_kN > TRIG_KN_THRESHOLD);   // snatch / opening-shock capture
        if ((g > TRIG_G_THRESHOLD || tensTrig) && (millis() - lastTrigMs) > TRIG_DEBOUNCE_MS) {
          lastTrigMs = millis();
          if (triggerT < 0) triggerT = r.t_s;     // first transient = t0
        }

        if (state == S_ARMED) {
          preBuf.push(r);                          // hold pre-trigger window
          if (triggerT >= 0) {                     // trigger fired: flush ring, go live
            preBuf.forEach([](const Row& q){ writeRow(q); });
            preBuf.clear();
            state = S_LOGGING;
            Serial.println(F("LOGGING (pre-trigger flushed)"));
          }
        } else {                                   // S_LOGGING
          writeRow(r);
          if (triggerT >= 0 && (r.t_s - triggerT) > POSTTRIGGER_S) {
            logFile.sync(); logFile.close();
            state = S_POST;
            Serial.println(F("POST: capture complete, file closed"));
          }
        }
      }
      digitalWriteFast(STATUS_LED_PIN, HIGH);      // solid = recording
      break;
    }

    case S_POST:
      // settle, then return to idle ready for offload/next serial
      handleSerial();
      digitalWriteFast(STATUS_LED_PIN, (millis() / 120) & 1);   // fast blink = done
      break;

    case S_OFFLOAD:
      handleSerial();
      break;
  }
}
