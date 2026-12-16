/* ============================================================================
   config.h  —  ADIS Airdrop Data Recorder (ADR) node configuration
   ----------------------------------------------------------------------------
   Reference firmware for a Teensy 4.1 (NXP i.MX RT1062, 600 MHz) based ADR.
   All site/node-specific tuning lives here so the .ino stays generic.
   Values are starting points — confirm against the chosen sensor breakouts.
   ============================================================================ */
#ifndef ADR_CONFIG_H
#define ADR_CONFIG_H

/* ---- Node identity (also settable at runtime over USB-C, see ID command) -- */
#define ADR_NODE_ID        "LOAD-CT"   // PLT-FL/FR/RL/RR, LOAD-FL/.., LOAD-CT, CANOPY, EXTRACT
#define ADR_FW_VERSION     "0.9.2"   // 11 Dec 26: pin map aligned to the KiCad ADR carrier (configuration only; not compiled)

/* ---- Node role -- selects which channels are active -------------------------
   STRUCT  : high-g + IMU + baro + GNSS               (corners, centre-top)
   CANOPY  : load-link (riser) + small IMU            (mains canopy)
   EXTRACT : load-link (extraction line) + small IMU  (extraction parachute)
   TENSION : sling-leg / apex load links + small IMU  (sling shock-load, EL and airdrop) */
#define ROLE_STRUCT   0
#define ROLE_CANOPY   1
#define ROLE_EXTRACT  2
#define ROLE_TENSION  3
#define ROLE_CAMSYNC  4   // camera sync node: GNSS PPS in, LTC timecode audio + LED strobe out (imaging line). Not implemented.
#define ADR_ROLE      ROLE_STRUCT

/* ---- Sample rates (Hz) ----------------------------------------------------- */
#define FS_HIGHG      2000    // high-g accelerometer (>= 6x J211 cutoff; CFC60 needs >=2700 for full perf — raise if filtering high)
#define FS_IMU         500    // 9-DoF IMU
#define FS_BARO        100    // barometric altimeter
#define FS_GNSS         10    // GNSS fixes (PPS gives the precise epoch)
#define FS_LOADLINK   2000    // load-link bridge ADC. TI ADS1220 in turbo mode (2 kSPS); ADS1232/NAU7802/HX711 top out at 80-320 SPS and will under-read shock peaks
#define FS_LOG_STRUCT  500    // unified row rate, STRUCT nodes
#define FS_LOG_FORCE  2000    // unified row rate, CANOPY/EXTRACT/TENSION nodes: store the load channel at full rate (use binary logging)
#define FS_LOG  ((ADR_ROLE == ROLE_STRUCT) ? FS_LOG_STRUCT : FS_LOG_FORCE)

/* ---- Pre-trigger ring buffer ----------------------------------------------- */
#define PRETRIGGER_S     3.0f // seconds of high-rate data retained before trigger
#define POSTTRIGGER_S   12.0f // seconds retained after trigger (covers descent->impact tail for short drops)
#define RING_SAMPLES   ((uint32_t)(PRETRIGGER_S * FS_LOG))

/* ---- Trigger ---------------------------------------------------------------
   Logging is continuous once ARMED, but the EVENT trigger marks t0 and is used
   to bound the kept window. Trigger fires on |a| exceeding threshold OR on a
   wireless trigger broadcast from the sync master. */
#define TRIG_G_THRESHOLD   2.5f   // g, resultant, marks exit/opening/impact transient
#define TRIG_KN_THRESHOLD  5.0f   // kN, load-link tension; second trigger source on force nodes (set to ~1.3x static leg load for snatch capture)
#define TRIG_DEBOUNCE_MS    50

/* ---- Time sync ------------------------------------------------------------- */
#define USE_GNSS_PPS    1     // discipline RTC to GNSS pulse-per-second
#define PPS_PIN         5     // GNSS PPS -> Teensy interrupt-capable pin
#define USE_LORA_SYNC   1     // sub-GHz beacon for arm/trigger + sync pulse (GPS-denied)
#define LORA_FREQ_MHZ   915.0 // set to the locally authorised ISM band (e.g. 915 AU)

/* ---- Storage --------------------------------------------------------------- */
#define SD_CHIP_SELECT   BUILTIN_SDCARD   // Teensy 4.1 native socket; or a full-size SDXC socket on the carrier
#define LOG_BUFFER_BYTES 8192             // SdFat write buffer (bigger = fewer, larger writes)
#define LOG_AS_CSV       1                // 1 = CSV (DropLab schema). 0 = binary (recommended for production; convert offline)

/* ---- Power / housekeeping -------------------------------------------------- */
#define VBAT_PIN          A8    // battery voltage divider (pin 22; moved off A0 = pin 14, which clashed with the load ADC)
#define VBAT_DIVIDER      2.0f  // adjust to the fitted divider
#define LOWBAT_VOLTS      3.30f // per-cell warning threshold (Li-ion)
#define STATUS_LED_PIN     2    // moved off 13, which is SPI SCK

/* ---- Pin map: matches KiCad/ADR_carrier/ADR_carrier_connections.csv (11 Dec 26) ---- */
/* Sensor SPI bus (SPI):  MOSI 11, MISO 12, SCK 13 — ADXL375, IMU and ADS1220 only.          */
/* Radio bus (SPI1):      MOSI1 26, SCK1 27, MISO1 39 — call SPI1.setMISO(39) before begin. */
#define HIGHG_CS_PIN      10    // ADXL375 (SPI)
#define IMU_CS_PIN         9    // ISM330DHCX / ICM-20948 (SPI)  — or I2C
#define HIGHG_INT1_PIN     6    // ADXL375 INT1
#define IMU_INT1_PIN       7    // IMU INT1
#define TRIG_IN_PIN        3    // wired trigger input (J12)
#define LORA_SPI          SPI1  // radio on its own bus so packets cannot delay a sample
#define LORA_MOSI_PIN     26
#define LORA_SCK_PIN      27
#define LORA_MISO_PIN     39
#define LORA_CS_PIN       38
#define LORA_INT_PIN      37
#define LORA_RST_PIN      36
#define GNSS_SERIAL       Serial1   // u-blox NEO-M9N / ZED-F9 UART
#define GNSS_BAUD         38400
#define LOADCELL_CS_PIN   14   // 24-bit bridge ADC on the shared SPI bus (TI ADS1220, SPI mode 1): chip select. TENSION role uses one ADS1220 per channel; see LOADCELL_CS_PINS
#define LOADCELL_DRDY_PIN 15   // data-ready interrupt, channel 1
#define LOADCELL_DRDY_PINS {15, 23, 24, 25, 28}  // one data-ready input per ADS1220 (TENSION role, via J13)
#define LOADCELL_CLK_PIN  33   // shared external clock to every ADS1220 (nominal 4.096 MHz; real rate scales with the real clock)
#define LOADCELL_RESET_DELAY_US 500
#define LOADCELL_CHANNELS  1   // 1 for CANOPY/EXTRACT; up to 5 for TENSION (four sling legs + apex)
#define LOADCELL_CS_PINS  {14, 16, 17, 20, 21}   // one chip select per ADS1220 (TENSION role); channels 2 to 5 via header J13
#define LOADCELL_GAIN     128  // ADS1220 PGA gain for a 2 mV/V bridge on 3.3 V excitation
#define LOADCELL_RATIOMETRIC 1 // REFP0/REFN0 tied to bridge excitation

/* ---- Load-link calibration (per node, from a calibration campaign) --------- */
#define LOADCELL_ZERO     0.0f      // raw offset
#define LOADCELL_KN_PER_COUNT  1.0e-5f  // counts -> kN scale

#endif // ADR_CONFIG_H
