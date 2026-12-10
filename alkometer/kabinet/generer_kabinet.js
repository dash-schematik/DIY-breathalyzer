// Alkometer-kabinet til Raspberry Pi Pico W + MQ-3 + 0,96" OLED + 12 mm trykknap
// Kræver:  npm install manifold-3d
// Kør:     node generer_kabinet.js
//          → alkometer_bund.stl, alkometer_laag.stl og kabinet_maal.json (bruges af viewer.html)
// Alle mål i mm. Ret parametrene herunder, hvis dine moduler afviger.

const fs = require('fs');
const path = require('path');
let Manifold; // sættes i main()

// ---------------- Parametre ----------------
const P = {
  W: 37,        // indvendig bredde (X)
  L: 85,        // indvendig længde (Y). Y=0 = mundstykke-enden, Y=L = USB-enden
  H: 32,        // indvendig højde (Z)
  wall: 2.2,    // vægtykkelse
  floor: 2.0,   // bundtykkelse
  lidT: 2.0,    // lågtykkelse
  lipDepth: 3,  // lågets kant ned i kassen
  lipT: 1.6,    // tykkelse af lågets kant
  fit: 0.25,    // spillerum mellem låg-kant og væg

  // Raspberry Pi Pico W (51 x 21 x 1 mm). USB-kanten sidder ved Y = picoEdgeY
  picoL: 51, picoW: 21, picoT: 1.0,
  picoEdgeY: 83.5,
  picoStandoffH: 5,   // øg til ca. 10, hvis du bruger en Pico WH med stiftrækker nedad
  standoffR: 2.5,
  picoPilotR: 0.8,    // Ø1,6 forboring til M2 selvskærende skrue
  picoHoleFromEnd: 2.0, picoHoleSpacingX: 11.4,
  usbW: 12, usbZ0: 2.8, usbZ1: 11.8, // hul til micro-USB-stikkets plastikhus

  // Skillevæg mellem sensorkammer og elektronik
  wallY0: 28, wallY1: 30,
  notchW: 12, notchH: 7,      // hul til ledninger forneden

  // MQ-3-modul (print 32 x 22)
  mqW: 32, mqL: 22, mqTol: 0.5,
  mqCenterY: 14,
  mqPadH: 9,    // printet hviler i denne højde, så der er plads til ben/ledninger under
  mqLipH: 3,
  mqSensorH: 17, mqSensorD: 20,

  // Mundstykke
  mouthZ: 19, mouthID: 9, mouthOD: 14, mouthLen: 12,

  // OLED 0,96" (print 27,3 x 27,8)
  oledPcb: [28.0, 28.5], oledRimT: 1.5, oledRimH: 4,
  oledCenterY: 47,
  oledWin: [24, 16], oledWinOffsetY: 1, // vindue lidt væk fra stiftrækken

  // Knap
  buttonY: 73, buttonD: 12,

  // Skruer til låg (4 hjørner, M3)
  cornerS: 6.5, cornerHoleR: 1.25, lidHoleR: 1.7, cornerDepth: 12, cornerTaper: 9,

  // Ventilationsslidser i låget over sensorkammeret
  ventYs: [6, 10.5, 15, 19.5, 24], ventW: 2.5, ventLen: 24,
};

// ---------------- Hjælpere ----------------
const SEG = 64;
const box = (x0, y0, z0, x1, y1, z1) => Manifold.cube([x1 - x0, y1 - y0, z1 - z0]).translate([x0, y0, z0]);
const cylZ = (x, y, z0, z1, r) => Manifold.cylinder(z1 - z0, r, r, SEG).translate([x, y, z0]);
// Cylinder langs Y fra y0 til y1
const cylY = (x, z, y0, y1, r) => Manifold.cylinder(y1 - y0, r, r, SEG).rotate([-90, 0, 0]).translate([x, y0, z]);
const union = (arr) => Manifold.union(arr);
const subtract = (a, ...cuts) => a.subtract(Manifold.union(cuts));
const hull = (...parts) => Manifold.hull(parts);

const { W, L, H, wall: t, floor: f } = P;
const cx = W / 2;

// Pico-huller i kassens koordinater
const picoHoles = () => {
  const yA = P.picoEdgeY - P.picoHoleFromEnd, yB = P.picoEdgeY - P.picoL + P.picoHoleFromEnd;
  const dx = P.picoHoleSpacingX / 2;
  return [[cx - dx, yA], [cx + dx, yA], [cx - dx, yB], [cx + dx, yB]];
};

const corners = [
  [0, 0, 1, 1], [W, 0, -1, 1], [0, L, 1, -1], [W, L, -1, -1],
]; // [x, y, retning ind i kassen x, y]
const cornerHoleXY = ([x, y, sx, sy]) => [x + sx * P.cornerS / 2, y + sy * P.cornerS / 2];

// ---------------- BUND ----------------
function makeBase() {
  const parts = [];

  // Skal
  parts.push(subtract(box(-t, -t, -f, W + t, L + t, H), box(0, 0, 0, W, L, H + 5)));

  // Afstandsstykker til Picoen
  for (const [x, y] of picoHoles()) parts.push(cylZ(x, y, -0.01, P.picoStandoffH, P.standoffR));

  // Skillevæg (stopper under lågets kant)
  parts.push(subtract(
    box(0, P.wallY0, 0, W, P.wallY1, H - P.lipDepth - 0.5),
    box(cx - P.notchW / 2, P.wallY0 - 1, -1, cx + P.notchW / 2, P.wallY1 + 1, P.notchH),
  ));

  // MQ-3-holder: fire hjørneklodser med lille kant
  {
    const hw = (P.mqW + P.mqTol) / 2, hl = (P.mqL + P.mqTol) / 2;
    const px0 = cx - hw, px1 = cx + hw, py0 = P.mqCenterY - hl, py1 = P.mqCenterY + hl;
    const top = P.mqPadH + P.mqLipH, pad = 5, lip = 1.5;
    const blocks = [
      box(px0 - lip, py0 - lip, 0, px0 + pad, py0 + pad, top),
      box(px1 - pad, py0 - lip, 0, px1 + lip, py0 + pad, top),
      box(px0 - lip, py1 - pad, 0, px0 + pad, py1 + lip, top),
      box(px1 - pad, py1 - pad, 0, px1 + lip, py1 + lip, top),
    ];
    parts.push(subtract(union(blocks), box(px0, py0, P.mqPadH, px1, py1, top + 1)));
  }

  // Skruehjørner til låget (hænger på væggene, med skrå underside – print uden support)
  for (const [x, y, sx, sy] of corners) {
    const s = P.cornerS;
    const xa = Math.min(x, x + sx * s), xb = Math.max(x, x + sx * s);
    const ya = Math.min(y, y + sy * s), yb = Math.max(y, y + sy * s);
    const zBlock = H - P.cornerDepth, zTip = zBlock - P.cornerTaper;
    const tipX0 = Math.min(x, x + sx * 0.6), tipX1 = Math.max(x, x + sx * 0.6);
    const tipY0 = Math.min(y, y + sy * 0.6), tipY1 = Math.max(y, y + sy * 0.6);
    parts.push(hull(box(xa, ya, zBlock, xb, yb, H), box(tipX0, tipY0, zTip, tipX1, tipY1, zTip + 0.1)));
  }

  // Mundstykke (rør ud af endevæggen) + skrå støtteribbe
  const tubeY0 = -t - P.mouthLen;
  parts.push(cylY(cx, P.mouthZ, tubeY0, -t + 0.01, P.mouthOD / 2));
  {
    const zBot = P.mouthZ - P.mouthOD / 2 + 0.5;
    parts.push(hull(
      box(cx - 1.5, -t - 0.01, zBot - P.mouthLen, cx + 1.5, -t, zBot),
      box(cx - 1.5, tubeY0, zBot - 0.1, cx + 1.5, tubeY0 + 0.5, zBot),
    ));
  }

  let base = union(parts);

  // Udskæringer
  const cuts = [];
  for (const [x, y] of picoHoles()) cuts.push(cylZ(x, y, -f + 0.8, P.picoStandoffH + 1, P.picoPilotR));
  for (const c of corners) {
    const [hx, hy] = cornerHoleXY(c);
    cuts.push(cylZ(hx, hy, H - P.cornerDepth + 2, H + 1, P.cornerHoleR));
  }
  cuts.push(cylY(cx, P.mouthZ, tubeY0 - 1, 1, P.mouthID / 2));
  cuts.push(box(cx - P.usbW / 2, L - 1, P.usbZ0, cx + P.usbW / 2, L + t + 1, P.usbZ1)); // micro-USB

  base = subtract(base, ...cuts);
  return base.translate([0, 0, f]); // bunden på z=0 (print-orientering)
}

// ---------------- LÅG ----------------
function makeLid() {
  const parts = [];
  const c = P.fit, lt = P.lidT, ld = P.lipDepth, lw = P.lipT;

  // Plade
  parts.push(box(-t, -t, H, W + t, L + t, H + lt));

  // Kant der griber ned i kassen (med udsparing ved skruehjørnerne)
  let lip = subtract(
    box(c, c, H - ld, W - c, L - c, H + 0.01),
    box(c + lw, c + lw, H - ld - 1, W - c - lw, L - c - lw, H + 1),
  );
  for (const [x, y, sx, sy] of corners) {
    const s = P.cornerS + 0.6;
    lip = subtract(lip, box(Math.min(x, x + sx * s), Math.min(y, y + sy * s), H - ld - 1,
      Math.max(x, x + sx * s), Math.max(y, y + sy * s), H + 0.5));
  }
  parts.push(lip);

  // Skillevæg-stykke der lukker sensorkammeret mod låget
  parts.push(box(c + lw - 0.01, P.wallY0, H - ld + 0.2, W - c - lw + 0.01, P.wallY1, H + 0.01));

  // Ramme til OLED-printet på undersiden
  {
    const [ow, ol] = P.oledPcb, rt = P.oledRimT, y = P.oledCenterY;
    parts.push(subtract(
      box(cx - ow / 2 - rt, y - ol / 2 - rt, H - P.oledRimH, cx + ow / 2 + rt, y + ol / 2 + rt, H + 0.01),
      box(cx - ow / 2, y - ol / 2, H - P.oledRimH - 1, cx + ow / 2, y + ol / 2, H + 0.5),
    ));
  }

  let lid = union(parts);

  const cuts = [];
  for (const cr of corners) {
    const [hx, hy] = cornerHoleXY(cr);
    cuts.push(cylZ(hx, hy, H - 5, H + lt + 1, P.lidHoleR));
  }
  {
    const [ww, wl] = P.oledWin, wy = P.oledCenterY + P.oledWinOffsetY;
    cuts.push(box(cx - ww / 2, wy - wl / 2, H - 1, cx + ww / 2, wy + wl / 2, H + lt + 1));
  }
  cuts.push(cylZ(cx, P.buttonY, H - 1, H + lt + 1, P.buttonD / 2));
  for (const vy of P.ventYs) {
    cuts.push(box(cx - P.ventLen / 2, vy - P.ventW / 2, H - 1, cx + P.ventLen / 2, vy + P.ventW / 2, H + lt + 1));
  }
  lid = subtract(lid, ...cuts);

  // Vend låget til print (oversiden ned mod pladen): drej 180° om Y-aksen
  return lid.rotate([0, 180, 0]).translate([W, 0, H + lt]);
}

// ---------------- Skriv STL (binær) ----------------
function writeStl(m, file) {
  const { triVerts: tv, vertProperties: vp, numProp: np } = m.getMesh();
  const n = tv.length / 3;
  const buf = Buffer.alloc(84 + n * 50);
  buf.write('Alkometer-kabinet', 0);
  buf.writeUInt32LE(n, 80);
  let o = 84;
  for (let i = 0; i < n; i++) {
    const p = [0, 1, 2].map((j) => { const k = tv[3 * i + j] * np; return [vp[k], vp[k + 1], vp[k + 2]]; });
    const u = p[1].map((c, k) => c - p[0][k]), v = p[2].map((c, k) => c - p[0][k]);
    const nx = u[1] * v[2] - u[2] * v[1], ny = u[2] * v[0] - u[0] * v[2], nz = u[0] * v[1] - u[1] * v[0];
    const len = Math.hypot(nx, ny, nz) || 1;
    for (const c of [nx / len, ny / len, nz / len, ...p.flat()]) { buf.writeFloatLE(c, o); o += 4; }
    o += 2;
  }
  fs.writeFileSync(file, buf);
  console.log('Skrev', path.basename(file), `${n} trekanter, genus ${m.genus()}, ${(m.volume() / 1000).toFixed(1)} cm³`);
}

(async () => {
  const wasm = await (await import('manifold-3d')).default();
  wasm.setup();
  Manifold = wasm.Manifold;
  writeStl(makeBase(), path.join(__dirname, 'alkometer_bund.stl'));
  writeStl(makeLid(), path.join(__dirname, 'alkometer_laag.stl'));
  fs.writeFileSync(path.join(__dirname, 'kabinet_maal.json'), JSON.stringify(P, null, 2));
  console.log(`Ydre mål: ${(W + 2 * t).toFixed(1)} x ${(L + 2 * t).toFixed(1)} x ${(H + f + P.lidT).toFixed(1)} mm (+ mundstykke ${P.mouthLen} mm)`);
})();
