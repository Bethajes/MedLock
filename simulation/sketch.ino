// MedLock simulation firmware (Wokwi, ESP32). DEMO ONLY: never wire this to mains.
// Real SMS -> Android phone -> ntfy.sh -> this board. Format: ML <COMMAND> <number> <code>
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
// Small SHA-256 / HMAC, so the sketch builds on every ESP32 core version.
void sha256(const uint8_t *in, size_t len, uint8_t *out) {
  uint32_t k[64], h[8]; int c = 0;
  for (int p = 2; c < 64; p++) {
    bool prime = true;
    for (int q = 2; q * q <= p; q++) if (p % q == 0) prime = false;
    if (!prime) continue;
    double r = cbrt((double)p), s = sqrt((double)p);
    k[c] = (uint32_t)((r - floor(r)) * 4294967296.0);
    if (c < 8) h[c] = (uint32_t)((s - floor(s)) * 4294967296.0);
    c++;
  }
  size_t total = (len + 72) / 64 * 64;
  for (size_t o = 0; o < total; o += 64) {
    uint32_t w[64] = {0}, v[8];
    for (int i = 0; i < 64; i++) {
      size_t j = o + i;
      uint8_t b = j < len ? in[j] : j == len ? 0x80 : j >= total - 4 ? (uint8_t)((len * 8) >> (8 * (total - 1 - j))) : 0;
      w[i / 4] = w[i / 4] << 8 | b;
    }
    auto R = [](uint32_t x, int n) { return x >> n | x << (32 - n); };
    for (int i = 16; i < 64; i++)
      w[i] = w[i - 16] + (R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(v, h, 32);
    for (int i = 0; i < 64; i++) {
      uint32_t t1 = v[7] + (R(v[4], 6) ^ R(v[4], 11) ^ R(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
      uint32_t t2 = (R(v[0], 2) ^ R(v[0], 13) ^ R(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
      for (int j = 7; j > 0; j--) v[j] = v[j - 1];
      v[4] += t1; v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) h[i] += v[i];
  }
  for (int i = 0; i < 32; i++) out[i] = h[i / 4] >> (24 - 8 * (i % 4));
}
void hmac256(const char *key, const char *msg, uint8_t *out) {   // key and msg up to 64 bytes
  uint8_t b[128]; size_t kl = strlen(key), ml = strlen(msg);
  if (kl > 64) kl = 64;
  if (ml > 64) ml = 64;
  memset(b, 0x36, 64); for (size_t i = 0; i < kl; i++) b[i] ^= key[i];
  memcpy(b + 64, msg, ml); sha256(b, 64 + ml, out);
  memset(b, 0x5c, 64); for (size_t i = 0; i < kl; i++) b[i] ^= key[i];
  memcpy(b + 64, out, 32); sha256(b, 96, out);
}

// ---------- settings ----------
#define DEVICE_ID "MEDLOCK-01"
#define SECRET    "@SECRET@"   // the dashboard fills these two in when you copy
#define TOPIC     "@CHANNEL@"
#define CONTACT   "Call 555-0100"              // shown when locked

// ===CORE-BEGIN=== (safety logic, no hardware calls, tested separately)
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

// Demo times. The product would use minutes for QUIET and 24 h for OVERRIDE.
const uint32_t SETTLE_MS = 3000, QUIET_MS = 10000, NOTICE_MS = 5000;
const uint32_t MIN_OFF_MS = 10000, OVERRIDE_MS = 60000, HOLD_MS = 2000, BLOCK_MS = 30000;

enum State { ACTIVE, WARNING, PENDING, NOTICE, LOCKED, RESTORING, OVERRIDE };
enum Load { SCANNING, IDLE_ON, STANDBY, POWER_OFF, SENSOR_FAULT };
const char *const STATE_NAME[] = {"ACTIVE", "WARNING", "LOCK PENDING", "FINAL NOTICE", "LOCKED", "RESTORING", "OVERRIDE"};
const char *const LOAD_NAME[] = {"scanning", "on, idle", "standby", "off", "SENSOR FAULT"};

typedef bool (*CodeCheck)(const char *cmd, uint32_t n, const char *code);
typedef void (*Report)(const char *text);

struct Core {
  State st = ACTIVE, after = ACTIVE;
  Load load = SCANNING, cand = SCANNING;       // assume in use until proven otherwise
  uint32_t candAt = 0, since = 0, cutAt = 0, btnAt = 0, blockAt = 0, lastN = 0;
  int days = 0, fails = 0;
  bool cut = false, btn = false, btnDone = false, lid = false, net = false, blocked = false, first = true;
  CodeCheck check = nullptr;
  Report report = nullptr;

  void say(const char *t) { if (report) report(t); }
  void go(State s, uint32_t now) {
    st = s; since = now;
    char b[80];
    snprintf(b, sizeof b, "%s | load %s | relay %s", STATE_NAME[s], LOAD_NAME[load], cut ? "OPEN" : "closed");
    say(b);
  }
  // Safe to cut only when the machine has really been shut down.
  bool safe() const { return load == STANDBY || load == POWER_OFF; }

  static Load classify(float pct, Load cur) {
    if (pct < 2 || pct > 98) return SENSOR_FAULT;   // broken or shorted sensor wire
    const float h = 1.5f;                            // hysteresis
    float a = 10 + (cur == POWER_OFF ? h : -h);
    float b = 30 + (cur == POWER_OFF || cur == STANDBY ? h : -h);
    float c = 60 + (cur == SCANNING ? -h : h);
    if (pct < a) return POWER_OFF;
    if (pct < b) return STANDBY;
    if (pct < c) return IDLE_ON;
    return SCANNING;
  }
  void updateLoad(float pct, uint32_t now) {
    Load l = classify(pct, load);
    if (l == load) { cand = l; return; }
    bool lSafe = l == STANDBY || l == POWER_OFF;
    if (!lSafe) { load = cand = l; return; }         // activity counts at once
    if (l != cand) { cand = l; candAt = now; }       // "shut down" must hold
    else if (now - candAt >= SETTLE_MS) load = l;
  }
  void restore(State next, uint32_t now) { after = next; go(RESTORING, now); }

  void tick(uint32_t now, float pct, bool netOk, bool button, bool lidOpen) {
    if (first) { first = false; since = candAt = now; net = netOk; lid = lidOpen; if (cut) cutAt = now; }
    if (!cut) {                                      // no machine current while cut
      Load was = load;
      updateLoad(pct, now);
      if (load != was) { char b[48]; snprintf(b, sizeof b, "Load is now: %s", LOAD_NAME[load]); say(b); }
    }
    if (netOk != net) { net = netOk; say(net ? "Box online" : "Signal lost: will not lock while offline"); }
    if (lidOpen != lid) { lid = lidOpen; say(lid ? "TAMPER: lid opened (power not changed)" : "Lid closed"); }

    if (!button) { btn = btnDone = false; }
    else if (!btn) { btn = true; btnAt = now; }
    else if (!btnDone && now - btnAt >= HOLD_MS) {
      btnDone = true;
      if (st == LOCKED) { say("EMERGENCY OVERRIDE used"); restore(OVERRIDE, now); }
      else if (st == PENDING || st == NOTICE) { say("EMERGENCY OVERRIDE used"); go(OVERRIDE, now); }
      else say("Override pressed: nothing to override");
    }

    bool ok = safe() && net;
    switch (st) {
      case PENDING: if (!ok) since = now; else if (now - since >= QUIET_MS) go(NOTICE, now); break;
      case NOTICE:
        if (!ok) go(PENDING, now);
        else if (now - since >= NOTICE_MS) { cut = true; cutAt = now; go(LOCKED, now); }
        break;
      case RESTORING:                                // no fast off-on: protects the power supply
        if (!cut || now - cutAt >= MIN_OFF_MS) {
          cut = false; load = cand = SCANNING;       // treat as in use until measured again
          go(after, now);
        }
        break;
      case OVERRIDE: if (now - since >= OVERRIDE_MS) { say("Override ended"); go(PENDING, now); } break;
      default: break;
    }
  }

  void status() {
    char b[120];
    snprintf(b, sizeof b, "STATUS: %s | load %s | relay %s | lid %s", STATE_NAME[st], LOAD_NAME[load],
             cut ? "OPEN" : "closed", lid ? "OPEN" : "closed");
    say(b);
  }
  // Returns true when the command was accepted.
  bool command(const char *line, uint32_t now) {
    char tag[4], cmd[12], num[12], code[12], extra[2];
    int c = sscanf(line, "%3s %11s %11s %11s %1s", tag, cmd, num, code, extra);
    for (char *p = tag; c > 0 && *p; p++) *p = toupper((unsigned char)*p);
    if (c < 1 || strcmp(tag, "ML")) return false;
    if (blocked && now - blockAt < BLOCK_MS) { say("REJECTED: too many wrong codes, wait"); return false; }
    if (blocked) { blocked = false; fails = 0; }
    bool form = c == 4 && strlen(code) == 8 && strlen(num) <= 9 &&
                strspn(num, "0123456789") == strlen(num) && strspn(code, "0123456789") == 8;
    if (form) for (char *p = cmd; *p; p++) *p = toupper((unsigned char)*p);
    uint32_t n = form ? strtoul(num, nullptr, 10) : 0;
    if (!form || !check || !check(cmd, n, code)) {
      say("REJECTED: wrong format or code");
      if (++fails >= 5) { blocked = true; blockAt = now; }
      return false;
    }
    if (n <= lastN) { say("REJECTED: this message was already used"); return false; }
    int d = 0, used = 0;
    bool warn = sscanf(cmd, "WARN%2d%n", &d, &used) == 1 && !cmd[used] && d > 0;
    if (!warn && strcmp(cmd, "LOCK") && strcmp(cmd, "UNLOCK") && strcmp(cmd, "STATUS")) {
      say("REJECTED: unknown command"); return false;
    }
    lastN = n; fails = 0;
    if (!strcmp(cmd, "STATUS")) status();
    else if (warn) {
      if (st == ACTIVE || st == WARNING) { days = d; go(WARNING, now); }
      else say("Warning ignored: a lock is already in progress");
    } else if (!strcmp(cmd, "LOCK")) {
      if (st == ACTIVE || st == WARNING) {
        go(PENDING, now);
        if (!safe()) say("Machine in use or not shut down: waiting");
      } else if (st == RESTORING) after = after == OVERRIDE ? OVERRIDE : PENDING;
      else status();
    } else {
      days = 0;
      if (st == LOCKED) restore(ACTIVE, now);
      else if (st == RESTORING) after = ACTIVE;
      else go(ACTIVE, now);
    }
    return true;
  }
};
// ===CORE-END===

// ---------- pins ----------
const int P_LOAD = 34, P_RELAY = 26, P_GREEN = 27, P_AMBER = 13, P_RED = 14, P_BUZZ = 25;
const int P_OVERRIDE = 33, P_LID = 4, P_SIGNAL = 32;
// The machine is on the relay's NC (normally closed) contact. Pin LOW, reset or a dead
// board all leave the machine POWERED. Pin HIGH opens the contact and cuts power.
// The 10k resistor from the pin to GND keeps it LOW while the chip starts. Do not leave it out.

struct Msg { char t[128]; };
struct Out { char t[128]; State st; Load load; bool cut, lid; int days; uint32_t n; };
Core core;
Preferences prefs;
Adafruit_SSD1306 oled(128, 64, &Wire, -1);
QueueHandle_t inQ, outQ;
volatile bool online = false, simOffline = false;

bool codeOk(const char *cmd, uint32_t n, const char *code) {
  char msg[64], want[9];
  snprintf(msg, sizeof msg, "%s|%s|%lu", DEVICE_ID, cmd, (unsigned long)n);
  uint8_t h[32];
  hmac256(SECRET, msg, h);
  uint32_t v = ((uint32_t)h[0] << 24 | (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3]) % 100000000UL;
  snprintf(want, sizeof want, "%08lu", (unsigned long)v);
  uint8_t diff = 0;
  for (int i = 0; i < 8; i++) diff |= want[i] ^ code[i];
  return diff == 0;
}

void reportEvent(const char *t) {
  Serial.printf("[%lus] %s\n", millis() / 1000, t);
  Out o; strlcpy(o.t, t, sizeof o.t);
  o.st = core.st; o.load = core.load; o.cut = core.cut; o.lid = core.lid; o.days = core.days; o.n = core.lastN;
  xQueueSend(outQ, &o, 0);
}

// All networking runs in its own task, so a slow network can never delay the safety logic.
bool publish(const String &body) {
  bool ok = false;
  WiFiClient c;   // demo uses plain HTTP: commands carry their own signed code
  HTTPClient h; h.setTimeout(8000);
  if (h.begin(c, "http://ntfy.sh/" TOPIC "-out")) {
    h.addHeader("Title", DEVICE_ID);
    int r = h.POST(body);
    ok = r == 200;
    if (!ok) Serial.printf("[net] report not sent (%d), will retry\n", r);
    h.end();
  }
  return ok;
}
void netTask(void *) {
  WiFi.begin("Wokwi-GUEST", "", 6);
  WiFiClient c;
  String line, body; Out last; uint32_t lastByte = 0, sendAt = 0; bool again = false;
  for (;;) {
    if (simOffline) { c.stop(); online = false; vTaskDelay(pdMS_TO_TICKS(200)); continue; }
    if (WiFi.status() != WL_CONNECTED) { online = false; vTaskDelay(pdMS_TO_TICKS(300)); continue; }
    if (!c.connected() || millis() - lastByte > 120000) {
      online = false; c.stop(); line = "";
      if (!c.connect("ntfy.sh", 80)) { Serial.println("[net] retrying"); vTaskDelay(pdMS_TO_TICKS(5000)); continue; }
      c.printf("GET /%s/raw%s HTTP/1.1\r\nHost: ntfy.sh\r\nUser-Agent: medlock-sim\r\n\r\n", TOPIC, again ? "?since=60s" : "");
      lastByte = millis(); again = true;
    }
    while (c.available()) {
      char ch = c.read(); lastByte = millis();
      if (ch == '\n') {
        line.trim();
        if (line.startsWith("HTTP/1.1")) {
          online = line.indexOf(" 200") > 0;
          Serial.println(online ? "[net] READY: waiting for SMS" : "[net] server said " + line);
          if (!online) { c.stop(); vTaskDelay(pdMS_TO_TICKS(15000)); }
        } else if (line.length() > 3 && line.substring(0, 3).equalsIgnoreCase("ML ")) {
          Msg m; strlcpy(m.t, line.c_str(), sizeof m.t);
          xQueueSend(inQ, &m, 0);
        }
        line = "";
      } else if (line.length() < 200) line += ch;
    }
    Out o;                                 // reports wait here until they are really sent
    while (body.length() < 1500 && xQueueReceive(outQ, &o, 0)) { body += o.t; body += "\n"; last = o; }
    if (online && body.length() && (int32_t)(millis() - sendAt) >= 0) {
      char j[160];                         // last line: the box's state, read by the dashboard
      snprintf(j, sizeof j, "{\"st\":%d,\"load\":%d,\"open\":%d,\"lid\":%d,\"days\":%d,\"n\":%lu,\"up\":%lu}",
               last.st, last.load, last.cut, last.lid, last.days, (unsigned long)last.n, (unsigned long)(millis() / 1000));
      bool sent = publish(body + j);
      if (sent) body = "";
      sendAt = millis() + (sent ? 1000 : 8000);
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void saveIfChanged() {
  static int st = -1, days = -1; static uint32_t n = 0;
  int s = core.st == RESTORING ? core.after : core.st == NOTICE ? PENDING : core.st;
  if (s != st) prefs.putInt("st", st = s);
  if (core.days != days) prefs.putInt("days", days = core.days);
  if (core.lastN != n) prefs.putULong("n", n = core.lastN);
}

void row(int y, const char *t, int size = 1) { oled.setTextSize(size); oled.setCursor(0, y); oled.print(t); }
void draw(uint32_t now) {
  char b[32];
  uint32_t el = (now - core.since) / 1000;
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  const char *big[] = {"ACTIVE", "WARNING", "LOCK DUE", "NOTICE", "LOCKED", "WAIT", "OVERRIDE"};
  row(0, big[core.st], 2);
  switch (core.st) {
    case ACTIVE: row(20, "Machine power OK"); break;
    case WARNING: snprintf(b, sizeof b, "Payment due: %d days", core.days); row(20, b); row(30, CONTACT); break;
    case PENDING:
      row(20, "Payment overdue");
      if (!core.net) row(30, "No signal: on hold");
      else if (core.load == SENSOR_FAULT) row(30, "Sensor fault: on hold");
      else if (!core.safe()) row(30, core.load == SCANNING ? "Scan in progress" : "Please shut down");
      else { snprintf(b, sizeof b, "Locks in %lu s", (unsigned long)((QUIET_MS + NOTICE_MS) / 1000 - el)); row(30, b); }
      break;
    case NOTICE: snprintf(b, sizeof b, "Power off in %lu s", (unsigned long)(NOTICE_MS / 1000 - el)); row(20, b); row(30, "Hold key to override"); break;
    case LOCKED: row(20, "Payment overdue"); row(30, CONTACT); break;
    case RESTORING: row(20, "Power returning..."); break;
    case OVERRIDE: snprintf(b, sizeof b, "Emergency use: %lu s", (unsigned long)(OVERRIDE_MS / 1000 - el)); row(20, b); break;
  }
  snprintf(b, sizeof b, "Load: %s", core.cut ? "no power" : LOAD_NAME[core.load]); row(44, b);
  row(56, core.net ? "Signal OK" : "No signal");
  if (core.lid) row(56, "              LID!");
  oled.display();
}

void setup() {
  pinMode(P_RELAY, OUTPUT); digitalWrite(P_RELAY, LOW);
  prefs.begin("medlock");
  core.st = (State)prefs.getInt("st", ACTIVE);
  core.days = prefs.getInt("days", 0);
  core.lastN = prefs.getULong("n", 0);
  core.cut = core.st == LOCKED;
  digitalWrite(P_RELAY, core.cut);
  Serial.begin(115200);
  for (int p : {P_GREEN, P_AMBER, P_RED, P_BUZZ}) pinMode(p, OUTPUT);
  for (int p : {P_OVERRIDE, P_LID, P_SIGNAL}) pinMode(p, INPUT_PULLUP);
  inQ = xQueueCreate(8, sizeof(Msg)); outQ = xQueueCreate(24, sizeof(Out));
  core.check = codeOk; core.report = reportEvent;
  Wire.begin(21, 22);
  oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  Serial.println("MedLock simulation. You can also type a full ML message here.");
  xTaskCreatePinnedToCore(netTask, "net", 16384, nullptr, 1, nullptr, 0);
  enableLoopWDT();                     // frozen logic -> reset -> machine stays powered
}

void loop() {
  static uint32_t drawn = 0; static String typed;
  uint32_t now = millis();
  simOffline = digitalRead(P_SIGNAL) == LOW;
  Msg m;
  while (xQueueReceive(inQ, &m, 0)) { Serial.printf("[sms] %s\n", m.t); core.command(m.t, now); }
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\n' || ch == '\r') { if (typed.length()) core.command(typed.c_str(), now); typed = ""; }
    else if (typed.length() < 120) typed += ch;
  }
  uint32_t sum = 0; for (int i = 0; i < 16; i++) sum += analogRead(P_LOAD);
  core.tick(now, sum / 16 * 100.0f / 4095, online && !simOffline,
            digitalRead(P_OVERRIDE) == LOW, digitalRead(P_LID) == LOW);
  digitalWrite(P_RELAY, core.cut);
  bool blink = now / 400 % 2;
  digitalWrite(P_GREEN, core.st == ACTIVE || core.st == OVERRIDE);
  digitalWrite(P_AMBER, core.st == WARNING || (blink && (core.st == PENDING || core.st == RESTORING || core.st == OVERRIDE)));
  digitalWrite(P_RED, core.st == LOCKED || (blink && core.st == NOTICE));
  static bool buzzing = false; bool want = core.st == NOTICE && blink;
  if (want != buzzing) { buzzing = want; if (want) tone(P_BUZZ, 1800); else noTone(P_BUZZ); }
  saveIfChanged();
  if (now - drawn > 250) { drawn = now; draw(now); }
  delay(20);
}
