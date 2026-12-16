/* ============================================================================
   SyncMaster.ino  —  ADIS Sync Master / Base Unit
   ----------------------------------------------------------------------------
   The base unit that commands and time-aligns the ADR node network. It:
     - broadcasts ARM / TRIGGER / SYNC / PING commands over a sub-GHz link,
     - emits a periodic SYNC beacon carrying GNSS-disciplined UTC time so nodes
       (including those without their own GNSS, e.g. in static tests) converge
       on a common epoch,
     - gives the operator a simple console (and optional buttons) to run a serial.

   Pairs with the ADR node firmware: the node's loraPoll() parses the same
   1-byte command. Reference platform: Teensy 4.x / 3.x + RFM95 (RadioHead) +
   u-blox GNSS. Radio I/O and GNSS are shimmed (// TODO) so you drop in the
   library for your modules; the protocol, scheduling and console are complete.

   SHARED SYNC PACKET (keep identical on node and master):
     byte 0  magic   = 0xAD
     byte 1  cmd     = 'A' arm | 'T' trigger | 'S' sync | 'P' ping
     2..3    seq     = uint16 rolling counter
     4..11   epoch   = double, master UTC seconds at transmit
     12..13  crc16   = over bytes 0..11
   ============================================================================ */

#include <Arduino.h>

/* ---- config ---------------------------------------------------------------- */
#define LORA_FREQ_MHZ     915.0   // set to locally authorised ISM band (e.g. 915 AU)
#define LORA_CS_PIN       38
#define LORA_INT_PIN      37
#define LORA_RST_PIN      36
#define LORA_TX_POWER     20      // dBm
#define GNSS_SERIAL       Serial1
#define GNSS_BAUD         38400
#define PPS_PIN           5
#define BTN_ARM_PIN       2
#define BTN_TRIG_PIN      3
#define LED_PIN           13
#define SYNC_BEACON_HZ    1       // SYNC beacons per second while armed
#define MAGIC             0xAD

/* ---- state ----------------------------------------------------------------- */
enum MasterState { M_IDLE, M_ARMED };
MasterState mstate = M_IDLE;

volatile bool ppsFlag = false; volatile uint32_t ppsMicros = 0;
double epochOffset = 0.0; bool timeLocked = false;
uint16_t seq = 0;
uint32_t lastBeaconMs = 0;
uint32_t lastBtnMs = 0;

void ppsISR() { ppsMicros = micros(); ppsFlag = true; }
double nowT() { return epochOffset + micros() * 1e-6; }

/* ---- CRC16 (CCITT) over the packet ----------------------------------------- */
uint16_t crc16(const uint8_t* d, uint8_t n) {
  uint16_t c = 0xFFFF;
  for (uint8_t i = 0; i < n; i++) {
    c ^= (uint16_t)d[i] << 8;
    for (uint8_t b = 0; b < 8; b++) c = (c & 0x8000) ? (c << 1) ^ 0x1021 : (c << 1);
  }
  return c;
}

/* ---- radio shims (replace with RadioHead RH_RF95) -------------------------- */
void loraInit() {
  // TODO: RH_RF95 init, setFrequency(LORA_FREQ_MHZ), setTxPower(LORA_TX_POWER)
}
void loraSend(const uint8_t* buf, uint8_t len) {
  // TODO: rf95.send(buf, len); rf95.waitPacketSent();
}

/* ---- GNSS time discipline (replace with u-blox NAV-TIMEUTC) ---------------- */
void serviceTimeSync() {
  if (ppsFlag) {
    ppsFlag = false;
    double frac = ppsMicros * 1e-6;
    epochOffset = floor(nowT() + 0.5) - frac;   // snap to PPS whole second
    timeLocked = true;
  }
  // TODO: read NAV-TIMEUTC to set the absolute whole-second on first lock
}

/* ---- command broadcast ----------------------------------------------------- */
void broadcast(char cmd) {
  uint8_t pkt[14];
  pkt[0] = MAGIC; pkt[1] = (uint8_t)cmd;
  pkt[2] = seq & 0xFF; pkt[3] = (seq >> 8) & 0xFF;
  double t = nowT();
  memcpy(&pkt[4], &t, sizeof(double));
  uint16_t c = crc16(pkt, 12);
  pkt[12] = c & 0xFF; pkt[13] = (c >> 8) & 0xFF;
  loraSend(pkt, sizeof(pkt));
  seq++;
}

/* ---- operator console ------------------------------------------------------ */
void handleSerial() {
  if (!Serial.available()) return;
  String s = Serial.readStringUntil('\n'); s.trim();
  if (s == "help") {
    Serial.println(F("commands: help | status | arm | trigger | sync | disarm"));
  } else if (s == "status") {
    Serial.print(F("state=")); Serial.print(mstate == M_ARMED ? F("ARMED") : F("IDLE"));
    Serial.print(F(" timeLocked=")); Serial.print(timeLocked);
    Serial.print(F(" t=")); Serial.print(nowT(), 3);
    Serial.print(F(" seq=")); Serial.println(seq);
  } else if (s == "arm") {
    mstate = M_ARMED; broadcast('A');
    Serial.println(F("ARM broadcast — nodes arming; SYNC beacon running"));
  } else if (s == "trigger") {
    broadcast('T'); Serial.println(F("TRIGGER broadcast — t0 marked on all nodes"));
  } else if (s == "sync") {
    broadcast('S'); Serial.println(F("manual SYNC pulse sent"));
  } else if (s == "disarm") {
    mstate = M_IDLE; Serial.println(F("disarmed (beacon stopped)"));
  }
}

/* ---- buttons (optional) ---------------------------------------------------- */
void handleButtons() {
  if ((millis() - lastBtnMs) < 250) return;            // debounce
  if (digitalRead(BTN_ARM_PIN) == LOW) {
    lastBtnMs = millis();
    mstate = (mstate == M_ARMED) ? M_IDLE : M_ARMED;
    broadcast(mstate == M_ARMED ? 'A' : 'P');
    Serial.println(mstate == M_ARMED ? F("ARM (button)") : F("disarm (button)"));
  }
  if (digitalRead(BTN_TRIG_PIN) == LOW) {
    lastBtnMs = millis(); broadcast('T'); Serial.println(F("TRIGGER (button)"));
  }
}

void setup() {
  pinMode(LED_PIN, OUTPUT);
  pinMode(BTN_ARM_PIN, INPUT_PULLUP);
  pinMode(BTN_TRIG_PIN, INPUT_PULLUP);
  Serial.begin(115200);
  uint32_t t0 = millis(); while (!Serial && (millis() - t0) < 1500) {}
  GNSS_SERIAL.begin(GNSS_BAUD);
  pinMode(PPS_PIN, INPUT);
  attachInterrupt(digitalPinToInterrupt(PPS_PIN), ppsISR, RISING);
  loraInit();
  Serial.println(F("ADIS Sync Master ready. Type 'help'."));
}

void loop() {
  serviceTimeSync();
  handleSerial();
  handleButtons();

  // periodic SYNC beacon while armed
  if (mstate == M_ARMED && (millis() - lastBeaconMs) >= (1000UL / SYNC_BEACON_HZ)) {
    lastBeaconMs = millis();
    broadcast('S');
    digitalWriteFast(LED_PIN, !digitalReadFast(LED_PIN));   // blink per beacon
  }
  if (mstate == M_IDLE) digitalWriteFast(LED_PIN, (millis() / 800) & 1);  // slow idle blink
}
