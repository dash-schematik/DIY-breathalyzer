// Alkometer – Raspberry Pi Pico W + MQ-3 + SSD1306 OLED + Wi-Fi-side
//
// Board:      "Raspberry Pi Pico W" (Arduino-kernen "Raspberry Pi Pico/RP2040" af Earle Philhower)
// Biblioteker: Adafruit SSD1306 + Adafruit GFX
// Forbindelser:
//   MQ-3 AO -> R1 10k -> GP26 (ADC0), og R2 15k fra GP26 til GND   (AO 0-5 V -> 0-3,0 V)
//   MQ-3 VCC -> VBUS (5 V), OLED VCC -> 3V3(OUT)
//   OLED SDA -> GP4, SCL -> GP5, knap GP15 -> GND
//
// Wi-Fi: Picoen laver sit eget netværk "Alkometer" og fungerer som captive portal:
// når telefonen forbinder, åbner siden af sig selv ("Log ind på netværk").
// Ellers kan den nås på den IP, der står på skærmen (normalt http://192.168.4.1).
//
// En test starter kun ved et nyt tryk på knappen (eller "Start test" på siden).
// Knappen må være både "lukker ved tryk" (NO) og "åbner ved tryk" (NC): koden finder
// selv hvileniveauet på GP15 og tæller en ændring væk fra det som et tryk.
//

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>

// ---------- Fejlsøgning ----------
// Sæt til 0 for at slå captive portal (DNS-serveren) fra, hvis opstarten hænger på "Starter DNS".
#define CAPTIVE_PORTAL 1

// ---------- Wi-Fi ----------
const char* AP_SSID = "Alkometer";
const char* AP_PASS = "1703941261";   // skift til dit eget (mindst 8 tegn)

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
// Opvarmning: færdig når sensoren er stabil (men tidligst efter MIN og senest efter MAX)
const unsigned long WARMUP_MIN_MS = 20000;
const unsigned long WARMUP_MAX_MS = 120000;
const int           STABLE_N      = 15;     // vindue: de seneste 15 målinger (1 pr. sekund)
const float         STABLE_TOL    = 0.02;   // Rs må højst variere 2 % inden for vinduet
const unsigned long COUNTDOWN_MS = 3000;
const unsigned long BLOW_MS      = 5000;
const unsigned long RESULT_MS    = 6000;
const unsigned long RECOVER_MAX  = 60000;
const unsigned long DEBOUNCE_MS  = 30;     // knappen skal være stabil så længe
const unsigned long RELEARN_MS   = 10000;  // stabilt så længe på et nyt niveau = nyt hvileniveau
const byte          DNS_PORT     = 53;

Adafruit_SSD1306 display(128, 64, &Wire, -1);
WebServer server(80);
DNSServer dnsServer;
bool oledOk = false;

enum State { WARMUP, READY, COUNTDOWN, BLOW, RESULT, RECOVER };
State state = WARMUP;
unsigned long stateStart = 0;
float R0 = 1.0, baselineRs = 1.0, peakV = 0;
float lastMgL = -1, lastPromille = -1;
bool webStart = false;

// Knap: kun et nyt tryk (hvileniveau -> andet niveau) tæller, så en knap der holdes
// nede ikke starter test efter test. Hvileniveauet læses ved opstart, og hvis pinnen
// står stabilt på det andet niveau i RELEARN_MS, bliver det det nye hvileniveau.
// Så virker både NO- og NC-knapper, og en knap holdt nede ved opstart retter sig selv.
int  btnStable = HIGH, btnLastRaw = HIGH, btnIdle = HIGH;
unsigned long btnChangedAt = 0;
bool btnEvent = false;

void pollButton() {
  int raw = digitalRead(BUTTON_PIN);
  if (raw != btnLastRaw) { btnLastRaw = raw; btnChangedAt = millis(); }
  if (millis() - btnChangedAt >= DEBOUNCE_MS && raw != btnStable) {
    btnStable = raw;
    if (btnStable != btnIdle) btnEvent = true;
  }
  if (btnStable != btnIdle && millis() - btnChangedAt >= RELEARN_MS) btnIdle = btnStable;
}

bool buttonPressed() { return btnStable != btnIdle; }

void serviceNetwork() {
#if CAPTIVE_PORTAL
  dnsServer.processNextRequest();
#endif
  server.handleClient();
}

// Viser hvert opstartstrin på OLED og USB-seriel, så man kan se, hvor den evt. hænger.
void bootMsg(const String& s) {
  Serial.println("[opstart] " + s);
  if (!oledOk) return;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println("Opstart:");
  display.setCursor(0, 20);
  display.println(s);
  display.display();
}

// Blinker den indbyggede LED: langsomt = koden kører, hurtigt = OLED svarer ikke.
void heartbeat() {
  static unsigned long last = 0;
  static bool on = false;
  if (millis() - last < (oledOk ? 500UL : 100UL)) return;
  last = millis();
  on = !on;
  digitalWrite(LED_BUILTIN, on ? HIGH : LOW);
}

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

// ---------- Opvarmning ----------
// Rs måles én gang i sekundet. Spredningen (maks - min) / gennemsnit over de seneste
// STABLE_N målinger viser, om varmeelementet er nået til ligevægt.
float warmBuf[STABLE_N];
int   warmCount = 0, warmIdx = 0;
float warmSpread = -1;                // -1 = vinduet er ikke fyldt endnu

void warmupSample() {
  static unsigned long last = 0;
  if (millis() - last < 1000) return;
  last = millis();
  warmBuf[warmIdx] = voltageToRs(readVoltage());
  warmIdx = (warmIdx + 1) % STABLE_N;
  if (warmCount < STABLE_N) warmCount++;
  if (warmCount < STABLE_N) return;
  float lo = warmBuf[0], hi = warmBuf[0], sum = 0;
  for (int i = 0; i < STABLE_N; i++) {
    lo = fminf(lo, warmBuf[i]); hi = fmaxf(hi, warmBuf[i]); sum += warmBuf[i];
  }
  warmSpread = (hi - lo) / (sum / STABLE_N);
}

bool sensorStable() { return warmSpread >= 0 && warmSpread < STABLE_TOL; }

void calibrate() {
  float sum = 0;
  for (int i = 0; i < 50; i++) { sum += voltageToRs(readVoltage()); serviceNetwork(); delay(40); }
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
void setState(State s) { state = s; stateStart = millis(); btnEvent = false; webStart = false; }
unsigned long inState() { return millis() - stateStart; }
int secondsLeft(unsigned long total) { return (int)((total - min(inState(), total)) / 1000) + 1; }

String fmt(float v) { String s = String(v, 2); s.replace('.', ','); return s; }
String pct(float f) { String s = String(f * 100.0, 1); s.replace('.', ','); return s + " %"; }

String statusText() {
  switch (state) {
    case WARMUP:    return warmSpread < 0 ? String("Varmer op – måler sensoren")
                         : "Varmer op – ændring " + pct(warmSpread) + " (skal under " + pct(STABLE_TOL) + ")";
    case READY:     return "Klar til Blæs - Tryk på knap";
    case COUNTDOWN: return "Gør dig klar … " + String(secondsLeft(COUNTDOWN_MS));
    case BLOW:      return "PUST NU! " + String(secondsLeft(BLOW_MS)) + " sek";
    case RESULT:    return "Resultat";
    case RECOVER:   return "Sensoren renses …";
  }
  return "";
}

// ---------- OLED ----------
// Standardfonten er tegnsættet CP437, så æ/ø/å skal oversættes fra UTF-8.
String oled(String s) {
  s.replace("æ", String((char)0x91)); s.replace("Æ", String((char)0x92));
  s.replace("å", String((char)0x86)); s.replace("Å", String((char)0x8F));
  s.replace("ø", String((char)0xED)); s.replace("Ø", String((char)0xED));   // CP437 har intet ø; φ ligner mest
  return s;
}

void show(const String& small, const String& big, int size = 2) {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(oled(small));
  display.setTextSize(size);
  display.setCursor(0, 24);
  display.println(oled(big));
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
      display.setCursor(0, 0);  display.println("Varmer op, maks " + String(secondsLeft(WARMUP_MAX_MS)) + "s");
      display.setTextSize(2);   display.setCursor(0, 12);
      display.println(warmSpread < 0 ? String("...") : pct(warmSpread));
      display.setTextSize(1);
      display.setCursor(0, 30); display.println(oled(warmSpread < 0 ? "måler stabilitet" : "skal under " + pct(STABLE_TOL)));
      display.setCursor(0, 44); display.println("WiFi: " + String(AP_SSID));
      display.setCursor(0, 54); display.println(WiFi.softAPIP().toString());
      display.display();
      break;
    case READY:
      display.clearDisplay();
      display.setTextColor(SSD1306_WHITE);
      display.setTextSize(1); display.setCursor(0, 0);
      if (lastPromille >= 0) display.println("Sidst: " + fmt(lastPromille) + " promille");
      display.setTextSize(2); display.setCursor(0, 14); display.println("Klar til");
      display.setCursor(0, 32); display.println(oled("Blæs"));
      display.setTextSize(1); display.setCursor(0, 54); display.println(oled("Tryk på knap"));
      display.display();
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
<small id="k">Knap: …</small>
<small>Højeste score for aftenen vinder et slyngelsæt!</small>
<script>
async function tick(){try{const r=await fetch('/status');const j=await r.json();
document.getElementById('s').textContent=j.msg;
document.getElementById('p').textContent=j.promille<0?'–':j.promille.toFixed(2).replace('.',',');
document.getElementById('b').disabled=j.state!=='READY';
document.getElementById('k').textContent='Knap: '+j.knap+' (GP15 '+j.gp15+', hvile '+j.hvile+')';}catch(e){}}
setInterval(tick,500);tick();
</script></body></html>)HTML";

const char* stateName() {
  const char* names[] = { "WARMUP", "READY", "COUNTDOWN", "BLOW", "RESULT", "RECOVER" };
  return names[state];
}

void handleStatus() {
  String j = "{\"state\":\"" + String(stateName()) + "\",\"msg\":\"" + statusText() +
             "\",\"mgl\":" + String(lastMgL, 3) + ",\"promille\":" + String(lastPromille, 3) +
             ",\"knap\":\"" + String(buttonPressed() ? "trykket" : "sluppet") +
             "\",\"gp15\":\"" + String(btnStable == LOW ? "LAV" : "HØJ") +
             "\",\"hvile\":\"" + String(btnIdle == LOW ? "LAV" : "HØJ") + "\"}";
  server.send(200, "application/json", j);
}

// Captive portal: alle ukendte adresser (telefonens netværkstjek som
// /generate_204, /hotspot-detect.html, /connecttest.txt ...) sendes videre til forsiden.
void redirectToPortal() {
  Serial.println("[portal] " + server.uri());
  server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
  server.send(302, "text/plain", "");
}

void handleStart() {
  if (state == READY) { webStart = true; server.send(200, "text/plain", "ok"); }
  else server.send(409, "text/plain", "ikke klar");
}

// ---------- Setup / loop ----------
void setup() {
  Serial.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, HIGH);   // LED tændt = setup() er startet
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  delay(5);
  btnStable = btnLastRaw = btnIdle = digitalRead(BUTTON_PIN);   // niveauet ved opstart = hvileniveau
  analogReadResolution(12);

  Wire.setSDA(4);
  Wire.setSCL(5);
  Wire.begin();
  oledOk = display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  display.cp437(true);   // korrekt tegntabel til æ/ø/å
  bootMsg(oledOk ? "Skaerm OK" : "Skaerm FEJL (0x3C)");
  // display.setRotation(2);   // slå til, hvis teksten vender på hovedet i kassen

  bootMsg("Starter WiFi");
  WiFi.mode(WIFI_AP);
  bool apOk = WiFi.softAP(AP_SSID, AP_PASS);
  bootMsg(apOk ? "WiFi OK " + WiFi.softAPIP().toString() : "WiFi FEJL");
  delay(500);

#if CAPTIVE_PORTAL
  bootMsg("Starter DNS");
  dnsServer.start(DNS_PORT, "*", WiFi.softAPIP());    // alle domænenavne peger på Picoen
  bootMsg("DNS OK");
#endif

  bootMsg("Starter webserver");
  server.on("/", []() { server.send_P(200, "text/html; charset=utf-8", PAGE); });
  server.on("/status", handleStatus);
  server.on("/start", HTTP_POST, handleStart);
  server.onNotFound(redirectToPortal);
  server.begin();
  bootMsg("Webserver OK");
  delay(500);

  setState(WARMUP);
}

void loop() {
  heartbeat();
  serviceNetwork();
  pollButton();

  switch (state) {
    case WARMUP:
      warmupSample();
      if ((inState() >= WARMUP_MIN_MS && sensorStable()) || inState() >= WARMUP_MAX_MS) {
        show("Kalibrerer...", "Ren luft");
        calibrate();
        setState(READY);
      }
      break;
    case READY:
      if (btnEvent || webStart) setState(COUNTDOWN);   // setState nulstiller begge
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
