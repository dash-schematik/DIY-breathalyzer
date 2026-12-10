// Alkometer – Raspberry Pi Pico W + MQ-3 + SSD1306 OLED + Wi-Fi-side
//
// Board:      "Raspberry Pi Pico W" (Arduino-kernen "Raspberry Pi Pico/RP2040" af Earle Philhower)
// Biblioteker: Adafruit SSD1306 + Adafruit GFX
// Forbindelser:
//   MQ-3 AO -> R1 10k -> GP26 (ADC0), og R2 15k fra GP26 til GND   (AO 0-5 V -> 0-3,0 V)
//   MQ-3 VCC -> VBUS (5 V), OLED VCC -> 3V3(OUT)
//   OLED SDA -> GP4, SCL -> GP5, knap GP15 -> GND
//
// Wi-Fi: Picoen laver sit eget netværk "Alkometer". Forbind telefonen og åbn den IP,
// der står på skærmen under opvarmningen (normalt http://192.168.42.1).
//
// OBS: Kun et skøn – brug det aldrig til at afgøre, om du må køre.

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <WebServer.h>

// ---------- Wi-Fi ----------
const char* AP_SSID = "Alkometer";
const char* AP_PASS = "skift-mig-123";   // skift til dit eget (mindst 8 tegn)

// ---------- Hardware ----------
const int   SENSOR_PIN = 26;          // GP26 / ADC0
const int   BUTTON_PIN = 15;          // GP15
const float ADC_REF    = 3.3;
const float DIVIDER    = 15.0 / (10.0 + 15.0);  // R2 / (R1 + R2) = 0,6
const float VCC_SENSOR = 5.0;         // MQ-3 forsynes fra VBUS

// ---------- Sensorkurve ----------
const float RL = 1.0;                 // går ud i Rs/R0
const float CLEAN_AIR_RATIO = 60.0;   // Rs/R0 i ren luft (MQ-3 datablad)
const float CURVE_A = 0.3934;         // mg/L = A * (Rs/R0)^B
const float CURVE_B = -1.504;
const float BREATH_TO_BLOOD = 2.0;    // 0,25 mg/L ≈ 0,5 promille (DK)
const float CAL_FACTOR = 1.0;         // justér efter sammenligning med et rigtigt alkometer

// ---------- Tider ----------
const unsigned long WARMUP_MS    = 120000;
const unsigned long COUNTDOWN_MS = 3000;
const unsigned long BLOW_MS      = 5000;
const unsigned long RESULT_MS    = 6000;
const unsigned long RECOVER_MAX  = 60000;

Adafruit_SSD1306 display(128, 64, &Wire, -1);
WebServer server(80);

enum State { WARMUP, READY, COUNTDOWN, BLOW, RESULT, RECOVER };
State state = WARMUP;
unsigned long stateStart = 0;
float R0 = 1.0, baselineRs = 1.0, peakV = 0;
float lastMgL = -1, lastPromille = -1;
bool webStart = false;

// ---------- Måling ----------
float readVoltage(int samples = 40) {
  long sum = 0;
  for (int i = 0; i < samples; i++) { sum += analogRead(SENSOR_PIN); delayMicroseconds(500); }
  float vAdc = (sum / (float)samples) * ADC_REF / 4095.0;
  return vAdc / DIVIDER;              // spændingen på MQ-3's AO
}

float voltageToRs(float v) {
  if (v < 0.01) v = 0.01;
  if (v > VCC_SENSOR - 0.01) v = VCC_SENSOR - 0.01;
  return RL * (VCC_SENSOR - v) / v;
}

void calibrate() {
  float sum = 0;
  for (int i = 0; i < 50; i++) { sum += voltageToRs(readVoltage()); server.handleClient(); delay(40); }
  baselineRs = sum / 50.0;
  R0 = baselineRs / CLEAN_AIR_RATIO;
}

void computeResult() {
  float ratio = voltageToRs(peakV) / R0;
  float mgL = CURVE_A * pow(ratio, CURVE_B) * CAL_FACTOR;
  if (mgL < 0.02) mgL = 0;
  lastMgL = mgL;
  lastPromille = mgL * BREATH_TO_BLOOD;
}

// ---------- Tilstande ----------
void setState(State s) { state = s; stateStart = millis(); }
unsigned long inState() { return millis() - stateStart; }
int secondsLeft(unsigned long total) { return (int)((total - min(inState(), total)) / 1000) + 1; }

String fmt(float v) { String s = String(v, 2); s.replace('.', ','); return s; }

String statusText() {
  switch (state) {
    case WARMUP:    return "Varmer op – " + String(secondsLeft(WARMUP_MS)) + " sek";
    case READY:     return "Klar – tryk på knappen";
    case COUNTDOWN: return "Gør dig klar … " + String(secondsLeft(COUNTDOWN_MS));
    case BLOW:      return "PUST NU! " + String(secondsLeft(BLOW_MS)) + " sek";
    case RESULT:    return "Resultat";
    case RECOVER:   return "Sensoren renses …";
  }
  return "";
}

// ---------- OLED ----------
void show(const String& small, const String& big, int size = 2) {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(small);
  display.setTextSize(size);
  display.setCursor(0, 24);
  display.println(big);
  display.display();
}

void updateDisplay() {
  static unsigned long last = 0;
  if (millis() - last < 200) return;
  last = millis();
  switch (state) {
    case WARMUP:
      display.clearDisplay();
      display.setTextSize(1); display.setTextColor(SSD1306_WHITE);
      display.setCursor(0, 0);  display.println("Varmer sensor op");
      display.setTextSize(2);   display.setCursor(0, 14); display.println(String(secondsLeft(WARMUP_MS)) + " sek");
      display.setTextSize(1);
      display.setCursor(0, 40); display.println("WiFi: " + String(AP_SSID));
      display.setCursor(0, 52); display.println(WiFi.softAPIP().toString());
      display.display();
      break;
    case READY:
      show(lastPromille >= 0 ? "Sidst: " + fmt(lastPromille) + " promille" : "Klar", "Tryk knap");
      break;
    case COUNTDOWN: show("Gor dig klar", String(secondsLeft(COUNTDOWN_MS)), 3); break;
    case BLOW:      show("PUST NU!", String(secondsLeft(BLOW_MS)) + " sek", 3); break;
    case RESULT:    show(fmt(lastMgL) + " mg/L   promille:", fmt(lastPromille), 4); break;
    case RECOVER:   show(fmt(lastPromille) + " promille", "Vent...", 2); break;
  }
}

// ---------- Web ----------
const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="da"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Alkometer</title>
<style>
body{font-family:system-ui,sans-serif;background:#111827;color:#f9fafb;text-align:center;margin:0;padding:24px}
#p{font-size:72px;font-weight:700;margin:16px 0 0}#u{color:#9ca3af;margin-bottom:24px}
#s{font-size:20px;min-height:28px}button{font-size:20px;padding:14px 36px;border:0;border-radius:10px;background:#f59e0b;color:#111827;font-weight:700}
button:disabled{background:#4b5563;color:#9ca3af}small{display:block;margin-top:32px;color:#6b7280}
</style></head><body>
<h2>Alkometer</h2>
<div id="s">…</div>
<div id="p">–</div><div id="u">promille</div>
<button id="b" onclick="fetch('/start',{method:'POST'})">Start test</button>
<small>Kun et skøn – brug det aldrig til at afgøre, om du må køre.</small>
<script>
async function tick(){try{const r=await fetch('/status');const j=await r.json();
document.getElementById('s').textContent=j.msg;
document.getElementById('p').textContent=j.promille<0?'–':j.promille.toFixed(2).replace('.',',');
document.getElementById('b').disabled=j.state!=='READY';}catch(e){}}
setInterval(tick,500);tick();
</script></body></html>)HTML";

const char* stateName() {
  const char* names[] = { "WARMUP", "READY", "COUNTDOWN", "BLOW", "RESULT", "RECOVER" };
  return names[state];
}

void handleStatus() {
  String j = "{\"state\":\"" + String(stateName()) + "\",\"msg\":\"" + statusText() +
             "\",\"mgl\":" + String(lastMgL, 3) + ",\"promille\":" + String(lastPromille, 3) + "}";
  server.send(200, "application/json", j);
}

void handleStart() {
  if (state == READY) { webStart = true; server.send(200, "text/plain", "ok"); }
  else server.send(409, "text/plain", "ikke klar");
}

// ---------- Setup / loop ----------
void setup() {
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  analogReadResolution(12);

  Wire.setSDA(4);
  Wire.setSCL(5);
  Wire.begin();
  display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  // display.setRotation(2);   // slå til, hvis teksten vender på hovedet i kassen

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  server.on("/", []() { server.send_P(200, "text/html; charset=utf-8", PAGE); });
  server.on("/status", handleStatus);
  server.on("/start", HTTP_POST, handleStart);
  server.begin();

  setState(WARMUP);
}

void loop() {
  server.handleClient();
  bool pressed = digitalRead(BUTTON_PIN) == LOW;

  switch (state) {
    case WARMUP:
      if (inState() >= WARMUP_MS) {
        show("Kalibrerer...", "Ren luft");
        calibrate();
        setState(READY);
      }
      break;
    case READY:
      if (pressed || webStart) { webStart = false; setState(COUNTDOWN); }
      break;
    case COUNTDOWN:
      if (inState() >= COUNTDOWN_MS) { peakV = 0; setState(BLOW); }
      break;
    case BLOW: {
      float v = readVoltage(10);
      if (v > peakV) peakV = v;           // højeste spænding = mest alkohol
      if (inState() >= BLOW_MS) { computeResult(); setState(RESULT); }
      break;
    }
    case RESULT:
      if (inState() >= RESULT_MS) setState(RECOVER);
      break;
    case RECOVER:
      if (voltageToRs(readVoltage()) >= baselineRs * 0.9 || inState() >= RECOVER_MAX) setState(READY);
      break;
  }
  updateDisplay();
}
