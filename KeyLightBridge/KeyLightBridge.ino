// Elgato Key Light Air -> Matter bridge for ESP32-C6
//
// The C6 presents itself as a Matter "Color Temperature Light" over Wi-Fi.
// Alexa (or Apple Home / Google Home) controls it; every change is forwarded
// to the Key Light's local HTTP API (port 9123). The lamp is also polled, so
// changes made with Control Center or the Python app show up in Alexa.
//
// Commissioning: the Alexa app sends the Wi-Fi credentials over BLE, so no
// SSID/password lives in this sketch. Pairing code + QR URL are printed on
// the serial monitor (115200 baud).
//
// BOOT button: click = toggle lamp, long hold = decommission (factory reset).

#include <Arduino.h>
#include <Matter.h>
#include <WiFi.h>
#include <HTTPClient.h>

// ---------- Configuration ----------
#define KEYLIGHT_IP   "192.168.178.151"   // reserve this address in the Fritz!Box
#define KEYLIGHT_PORT 9123
#define DEVICE_NAME   "Key Light"         // name suggested to Alexa
#define POLL_INTERVAL_MS 3000              // how often the lamp state is read back
#define SEND_DEBOUNCE_MS 150               // group on/level/colour changes from one command

// Elgato limits
#define ELGATO_MIN_PCT    3
#define ELGATO_MIN_MIREDS 143   // ~7000 K
#define ELGATO_MAX_MIREDS 344   // ~2900 K

MatterColorTemperatureLight keyLight;
MatterButton button;

struct LampState {
  bool on;
  uint8_t level;     // Matter/Arduino scale 0..255
  uint16_t mireds;
};

// Written from the Matter task, read in loop()
static volatile bool pendingSend = false;
static volatile uint32_t lastChangeMs = 0;
static volatile bool syncingFromLamp = false;  // suppress echo when we update Matter ourselves

static LampState lampKnown = {false, 0, 0};    // last state we know the lamp has
static bool lampKnownValid = false;
static uint32_t lastPollMs = 0;

static const String lampUrl = String("http://") + KEYLIGHT_IP + ":" + KEYLIGHT_PORT + "/elgato/lights";

// ---------- Conversions ----------
static uint8_t levelToPct(uint8_t level) {
  int pct = (level * 100 + 127) / 255;
  return constrain(pct, ELGATO_MIN_PCT, 100);
}

static uint8_t pctToLevel(uint8_t pct) {
  return (uint8_t)((pct * 255 + 50) / 100);
}

static uint16_t clampMireds(uint16_t m) {
  return constrain(m, ELGATO_MIN_MIREDS, ELGATO_MAX_MIREDS);
}

static bool networkReady() {
  return Matter.isDeviceConnected();
}

// ---------- Key Light HTTP API ----------
static bool sendToLamp(const LampState &s) {
  if (!networkReady()) return false;
  HTTPClient http;
  http.setTimeout(1500);
  if (!http.begin(lampUrl)) return false;
  http.addHeader("Content-Type", "application/json");
  char body[128];
  snprintf(body, sizeof(body),
           "{\"numberOfLights\":1,\"lights\":[{\"on\":%d,\"brightness\":%u,\"temperature\":%u}]}",
           s.on ? 1 : 0, levelToPct(s.level), clampMireds(s.mireds));
  int code = http.PUT(body);
  http.end();
  Serial.printf("[lamp] PUT %s -> %d\r\n", body, code);
  return code == 200;
}

// Very small parser for {"numberOfLights":1,"lights":[{"on":1,"brightness":40,"temperature":200}]}
static bool findInt(const String &json, const char *key, int &out) {
  String k = String("\"") + key + "\":";
  int i = json.indexOf(k);
  if (i < 0) return false;
  out = json.substring(i + k.length()).toInt();
  return true;
}

static bool readFromLamp(LampState &s) {
  if (!networkReady()) return false;
  HTTPClient http;
  http.setTimeout(1000);
  http.useHTTP10(true);
  if (!http.begin(lampUrl)) return false;
  int code = http.GET();
  if (code != 200) {
    http.end();
    return false;
  }
  String json = http.getString();
  http.end();
  int on, pct, temp;
  if (!findInt(json, "on", on) || !findInt(json, "brightness", pct) || !findInt(json, "temperature", temp)) {
    return false;
  }
  s.on = on != 0;
  s.level = pctToLevel(pct);
  s.mireds = temp;
  return true;
}

// ---------- Matter callback (runs in Matter task: keep it short) ----------
static bool onMatterChange(bool, uint8_t, uint16_t) {
  if (!syncingFromLamp) {
    lastChangeMs = millis();
    pendingSend = true;
  }
  return true;
}

// Push the lamp's real state into Matter without sending it back to the lamp
static void applyLampToMatter(const LampState &s) {
  syncingFromLamp = true;
  keyLight.setColorTemperature(s.mireds);
  keyLight.setBrightness(s.level);
  keyLight.setOnOff(s.on);
  syncingFromLamp = false;
}

void setup() {
  Serial.begin(115200);
  button.begin(BOOT_PIN);

  keyLight.begin(false, 64, 250);
  keyLight.onChange(onMatterChange);

  Matter.setVendorName("DIY");
  Matter.setProductName("Key Light Matter Bridge");
  Matter.setDeviceName(DEVICE_NAME);
  Matter.begin();
  // Not paired yet: wait without limit. Already paired: continue after 15 s, so the
  // BOOT button (decommission) also works when the controller is gone.
  matterWaitUntilReady(Matter.isDeviceCommissioned() ? 15000 : 0);

  Serial.printf("Bridge ready. Key Light at %s\r\n", lampUrl.c_str());
  lastPollMs = millis() - POLL_INTERVAL_MS;  // poll right away
}

void loop() {
  matterRestartIfNoFabric();

  // BOOT button
  matterButtonEvent_t ev;
  while ((ev = button.poll()) != MATTER_BUTTON_NONE) {
    if (ev == MATTER_BUTTON_CLICK) {
      Serial.println("Button: toggle");
      keyLight.toggle();  // triggers onMatterChange -> send
    } else if (ev == MATTER_BUTTON_LONG_HOLD) {
      Serial.println("Button: decommission. Pair again via the Alexa app.");
      Matter.decommission();
    }
  }

  uint32_t now = millis();

  // Forward Matter changes to the lamp (after a short debounce)
  if (pendingSend && (now - lastChangeMs) >= SEND_DEBOUNCE_MS) {
    pendingSend = false;
    LampState want = {keyLight.getOnOff(), keyLight.getBrightness(), keyLight.getColorTemperature()};
    if (sendToLamp(want)) {
      lampKnown = want;
      lampKnown.level = pctToLevel(levelToPct(want.level));
      lampKnown.mireds = clampMireds(want.mireds);
      lampKnownValid = true;
    }
    lastPollMs = now;  // give the lamp a moment before reading back
  }

  // Read the lamp back; reflect outside changes in Matter
  if (!pendingSend && (now - lastPollMs) >= POLL_INTERVAL_MS) {
    lastPollMs = now;
    LampState s;
    if (readFromLamp(s)) {
      bool changed = !lampKnownValid || s.on != lampKnown.on || s.level != lampKnown.level || s.mireds != lampKnown.mireds;
      if (changed) {
        Serial.printf("[lamp] state on=%d level=%u mireds=%u -> Matter\r\n", s.on, s.level, s.mireds);
        applyLampToMatter(s);
        lampKnown = s;
        lampKnownValid = true;
      }
    }
  }

  delay(20);
}
