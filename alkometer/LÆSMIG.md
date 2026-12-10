# Alkometer – Raspberry Pi Pico W + MQ-3

| Fil | Indhold |
|---|---|
| `schematic.svg` | Diagram over forbindelserne |
| `alkometer.ino` | Koden til Arduino IDE, med Wi-Fi-side |
| `kabinet/alkometer_bund.stl` | Bunden af kabinettet, klar til print |
| `kabinet/alkometer_laag.stl` | Låget, allerede vendt med oversiden nedad til print |
| `kabinet/generer_kabinet.js` | Parametrisk model, se "Hvis noget ikke passer" |
| `kabinet/kabinet_maal.json` | Målene fra seneste kørsel af modellen |

## Forbindelser
| Modul | Ben | Pico W |
|---|---|---|
| MQ-3 | VCC | **VBUS** (ben 40, 5 V fra USB) |
| MQ-3 | GND | GND (fx ben 38) |
| MQ-3 | AO | **R1 10 kΩ** → GP26 (ben 31), og **R2 15 kΩ** fra GP26 til GND |
| MQ-3 | DO | bruges ikke |
| OLED | VCC / GND | 3V3 OUT (ben 36) / GND |
| OLED | SDA / SCL | GP4 (ben 6) / GP5 (ben 7) |
| Trykknap | ben 1 / ben 2 | GP15 (ben 20) / GND |
| C1 100 µF (valgfri) | + / − | VBUS / GND, tæt ved MQ-3 |

> ⚠️ **R1/R2 må aldrig udelades.** MQ-3's AO kan nå op på næsten 5 V, og GP26 tåler højst 3,3 V. Deleren bringer det ned på højst 3,0 V.

## Software
1. Arduino IDE → *Indstillinger* → tilføj denne URL under "Additional boards manager URLs":
   `https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json`
2. *Boards Manager* → installér **Raspberry Pi Pico/RP2040/RP2350**. Vælg derefter boardet **Raspberry Pi Pico W**.
3. *Library Manager* → installér **Adafruit SSD1306** og **Adafruit GFX**.
4. Skift `AP_PASS` i koden til din egen adgangskode, og upload.

**Wi-Fi:** Picoen laver sit eget netværk, der hedder **Alkometer**, og fungerer som captive portal. Når telefonen forbinder, åbner siden af sig selv ligesom på et hotel-Wi-Fi ("Log ind på netværk"). Ellers kan den nås på den IP-adresse, der står på skærmen under opvarmningen (normalt `http://192.168.4.1`). Siden viser status og resultat, og du kan starte en måling derfra.

**Opvarmning:** Picoen måler sensoren én gang i sekundet og går videre, når modstanden har varieret under 2 % de seneste 15 sekunder (tidligst efter 20 sek., senest efter 120 sek.). Skærmen viser den aktuelle ændring. Ret `WARMUP_MIN_MS`, `WARMUP_MAX_MS`, `STABLE_N` og `STABLE_TOL` i koden, hvis den bliver færdig for tidligt eller for sent.

**Knappen:** En måling starter kun ved et nyt tryk. Både "lukker ved tryk" (NO) og "åbner ved tryk" (NC) virker: koden læser GP15's hvileniveau ved opstart og tæller en ændring væk fra det som et tryk. Hold derfor ikke knappen nede, når Picoen starter (sker det alligevel, retter den sig selv efter 10 sekunder). Websiden viser nederst knappens tilstand, så du kan se, om et tryk bliver registreret.

## Kabinettet
- Ydre mål: **41 × 89 × 36 mm**, plus et 12 mm mundstykke.
- Mundstykket fører pusten ind i et lukket sensorkammer. Luften går ud gennem slidserne i låget. Skillevæggen holder fugten fra pusten væk fra Picoen.
- Micro-USB kan nås gennem endevæggen. Kassen er af plastik, så Wi-Fi-antennen virker fint.

**Print:** PLA eller PETG, 0,2 mm lag, 3 vægge og 20 % infill. Der skal ikke bruges support.

**Skruer og andet:**
- 4 × M2 × 6 selvskærende skruer til Picoen.
- 4 × M3 × 10 til låget.
- 1 × 12 mm trykknap til panelmontering (lukker ved tryk).
- Brug en **Pico W uden stiftrækker**, og lod ledningerne direkte på. Med en Pico WH (med stiftrækker) skal du sætte `picoStandoffH` op til ca. 10.
- Lim til OLED'en og MQ-3-printet. OLED'en ligger i rammen på lågets underside med glasset mod vinduet og stiftrækken mod mundstykket.

## Hvis noget ikke passer
Ret målene øverst i `generer_kabinet.js`. Kør derefter `npm install` én gang og `npm run generer` i mappen `kabinet` (kræver Node.js). Så skrives nye STL-filer. Du kan fx ændre `mqW`/`mqL` (MQ-3-printet), `oledPcb`/`oledWin` (OLED og vindue), `buttonD` (knaphullet), `usbZ0`/`usbZ1` (USB-hullet) og `fit` (hvor stramt låget sidder).

## Husk
Et MQ-3-alkometer giver kun et skøn. Det må aldrig bruges til at afgøre, om du kan køre bil.
