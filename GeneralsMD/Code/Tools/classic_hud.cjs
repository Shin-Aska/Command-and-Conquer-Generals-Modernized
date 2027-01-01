// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms under GNU GPL section 7 apply. See LICENSE.md.
// Generate the runtime sheets from paths at four texels per 800 x 600 design unit.
// Run node Tools/classic_hud.cjs [Data directory] with @napi-rs/canvas 0.1.100.
// No installed game files or build-time drawing tools are needed to use the sheets.
'use strict';
const { createCanvas, Path2D } = require('@napi-rs/canvas');
const fs = require('node:fs');
const path = require('node:path');
const output = process.argv[2] || path.join(__dirname, '..', 'Data');
const textures = path.join(output, 'Art', 'Textures');
const mappings = path.join(output, 'INI');
fs.mkdirSync(textures, { recursive: true });
fs.mkdirSync(mappings, { recursive: true });

const scale = 4;
let page, c;

function begin(name, w, h) {
  page = {
    name,
    images: [],
    canvas: createCanvas(w * scale, h * scale)
  };
}

// Each sprite is drawn in isolation, so even strokes outside a clipped panel
// cannot bleed into the adjacent sprite. Leave a gutter for texture filtering.
function sprite(key, left, top, w, h, fn, originY = 0) {
  const { canvas, images } = page;
  const name = 'Classic4x_' + key,
    x = scale * left,
    y = scale * top,
    W = scale * w,
    H = scale * h;
  if (x < 0 || y < 0 || x + W > canvas.width || y + H > canvas.height ||
    images.some(s => s.name === name || (x < s.x + s.w + 4 && y < s.y + s.h + 4 && x + W + 4 > s.x && y + H + 4 > s.y)))
    throw Error('Invalid atlas placement for ' + name);
  const layer = createCanvas(W, H);
  c = layer.getContext('2d');
  c.scale(scale, scale);
  c.translate(0, -originY);
  c.lineJoin = 'round';
  fn(w, h);
  canvas.getContext('2d').drawImage(layer, x, y);
  images.push({ name, x, y, w: W, h: H });
}

function finish() {
  const { canvas, images, name } = page;
  const { width, height } = canvas;
  const file = name + '.tga';
  const header = Buffer.alloc(18);
  header[2] = 10;
  header.writeUInt16LE(width, 12);
  header.writeUInt16LE(height, 14);
  header[16] = 32;
  header[17] = 0x28; // Eight bits of alpha, origin at the top left.
  const pixels = Buffer.from(canvas.getContext('2d').getImageData(0, 0, width, height).data);
  for (let i = 0; i < pixels.length; i += 4) {
    const r = pixels[i];
    pixels[i] = pixels[i + 2];
    pixels[i + 2] = r;
  }
  fs.writeFileSync(path.join(textures, file), Buffer.concat([header, encodeRows(pixels, width)]));
  return images.map(({ name, x, y, w, h }) => [
    'MappedImage ' + name,
    '  Texture = ' + file,
    '  TextureWidth = ' + width,
    '  TextureHeight = ' + height,
    '  Coords = Left:' + x + ' Top:' + y + ' Right:' + (x + w) + ' Bottom:' + (y + h),
    '  Status = NONE', 'End', ''
  ].join('\r\n')).join('\r\n');
}

// TGA type 10. Keep each packet within one scanline.
function encodeRows(buf, width) {
  const packets = [];
  const rgba = i => buf.readUInt32LE(i * 4);
  for (let y = 0; y < buf.length / 4; y += width) {
    for (let i = y; i < y + width;) {
      const end = Math.min(i + 128, y + width);
      let j = i + 1;
      const repeat = j < end && rgba(i) === rgba(j);
      if (repeat) {
        while (j < end && rgba(j) === rgba(i)) j++;
      } else {
        while (j < end && (j === end - 1 || rgba(j) !== rgba(j + 1))) j++;
      }
      const flags = (repeat ? 128 : 0) + (j - i - 1);
      packets.push(Buffer.from([flags]), buf.subarray(i * 4, (repeat ? i + 1 : j) * 4));
      i = j;
    }
  }
  return Buffer.concat(packets);
}

// Fixed seed keeps the brushed metal and weathering reproducible.
let seed = 0x286a19;

function random() {
  seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0;
  return seed / 4294967296
}

function shape(a) {
  const p = new Path2D();
  p.moveTo(a[0], a[1]);
  for (let i = 2; i < a.length; i += 2) p.lineTo(a[i], a[i + 1]);
  p.closePath();
  return p;
}

function box(x, y, w, h, r = 0) {
  return shape([x + r, y, x + w - r, y, x + w, y + r, x + w, y + h - r, x + w - r, y + h, x + r, y + h, x, y + h - r, x, y + r]);
}

function circ(x, y, r) {
  const p = new Path2D();
  p.arc(x, y, r, 0, Math.PI * 2);
  return p
}

function stops(g, a) {
  for (let i = 0; i < a.length; i += 2) g.addColorStop(a[i], a[i + 1]);
  return g
}
const grad = (y, h, ...a) => stops(c.createLinearGradient(0, y, 0, y + h), a);
const across = (x, w, ...a) => stops(c.createLinearGradient(x, 0, x + w, 0), a);
const glow = (x, y, r, ...a) => stops(c.createRadialGradient(x, y, 0, x, y, r), a);

function fill(p, color) {
  c.fillStyle = color;
  c.fill(p)
}

function stroke(p, color, width = 1) {
  c.strokeStyle = color;
  c.lineWidth = width;
  c.stroke(p)
}

function line(x, y, u, v, color, width = 1) {
  const p = new Path2D();
  p.moveTo(x, y);
  p.lineTo(u, v);
  stroke(p, color, width);
}

function clip(p, fn) {
  c.save();
  c.clip(p);
  fn();
  c.restore()
}

function flip(w, fn) {
  fn(false);
  c.save();
  c.translate(w, 0);
  c.scale(-1, 1);
  fn(true);
  c.restore();
}

function rect(x, y, w, h, color) {
  c.fillStyle = color;
  c.fillRect(x, y, w, h)
}
const grain = createCanvas(512, 512); {
  const g = grain.getContext('2d'),
    tex = g.createImageData(512, 512);
  for (let i = 0; i < tex.data.length; i += 4) {
    const v = random() > .46 ? 255 : 0;
    tex.data.set([v, v, v, Math.floor(random() * 17)], i);
  }
  g.putImageData(tex, 0, 0);
  for (let i = 0; i < 5000; i++) {
    g.fillStyle = i % 2 ? '#b8ced40e' : '#0000000e';
    g.fillRect(random() * 512, random() * 512, 4 + random() * 70, .55 + random() * .65);
  }
}

function grainOn(p, opacity = 1) {
  c.save();
  c.clip(p);
  c.scale(1 / scale, 1 / scale);
  c.globalAlpha = opacity;
  rect(-32, -32, 1050 * scale, 650 * scale, c.createPattern(grain, 'repeat'));
  c.restore();
}

function star(r) {
  const pts = [];
  for (let i = 0; i < 10; i++) {
    const a = i * Math.PI / 5,
      rr = i % 2 ? r * .48 : r;
    pts.push(Math.sin(a) * rr, -Math.cos(a) * rr);
  }
  return shape(pts);
}

// Stock faction bars. Coordinates inside a frame are in the scheme's original
// 800 x 600 space. The playfield is visible behind the raised cash and radar pods.
const steel = ['#19222d', '#516984', '#b2ccdf', '#f1fcff', '#344b63', '#0b141f'];
const bronze = ['#1e1411', '#6a5742', '#c7bba1', '#fff7da', '#493723', '#110c0c'];
const brass = ['#24160a', '#85603a', '#dbb67a', '#fff1be', '#4c341e', '#100d08'];
const alloy = ['#282728', '#756f69', '#d0c6b7', '#fff9ee', '#494339', '#110f0e'];
const red = ['#510702', '#ce1106', '#ff6c42', '#fffada', '#940703', '#2b0705'];

function rounded(x, y, w, h, r) {
  const p = new Path2D();
  p.roundRect(x, y, w, h, r);
  return p;
}

function move(x, y, fn) {
  c.save();
  c.translate(x, y);
  fn();
  c.restore();
}

function shine(x, w, m) {
  return across(x, w, 0, m[4], .045, m[3], .18, m[2], .3, m[1], .46, m[2], .7, m[4], .92, m[2], 1, m[0]);
}

function enamel(y, h, m) {
  return grad(y, h, 0, m[3], .075, m[2], .24, m[1], .7, m[4], 1, m[0]);
}

function plate(p, y, h, m, wear = .65) {
  stroke(p, '#080605e6', 2.5);
  stroke(p, grad(y, h, 0, m[3], .24, m[2], .69, m[1], 1, m[5]), 1.5);
  fill(p, enamel(y, h, m));
  grainOn(p, wear);
}

// A coarser oxide layer than the fine brush marks on blued steel.
const oxide = createCanvas(512, 512); {
  const g = oxide.getContext('2d');
  for (let i = 0; i < 15000; i++) {
    const r = .25 + random() ** 4 * 8;
    g.fillStyle = i % 3 ? '#0e050b27' : '#ffe5b437';
    g.beginPath();
    g.ellipse(random() * 512, random() * 512, r, r * .68, random(), 0, Math.PI * 2);
    g.fill();
  }
  for (let i = 0; i < 2700; i++) {
    g.fillStyle = i % 2 ? '#ffc9966e' : '#190e0aaa';
    g.fillRect(random() * 512, random() * 512, random() * 4, .7 + random() * 1.6);
  }
}

function weather(p, intensity = .6) {
  c.save();
  c.clip(p);
  c.globalAlpha = intensity;
  c.scale(.31, .31);
  rect(-100, -100, 3000, 2200, c.createPattern(oxide, 'repeat'));
  c.restore();
}

function bolt(x, y, r, m) {
  fill(circ(x, y + .45, r + .8), m[5]);
  fill(circ(x, y, r), glow(x - .36 * r, y - .5 * r, r * 1.65, 0, m[3], .28, m[2], .54, m[1], .85, m[4], 1, m[0]));
  line(x - .38 * r, y + .35 * r, x + .38 * r, y - .35 * r, m[5], .63);
}

function glass(x, y, w, h, r, side) {
  const p = rounded(x, y, w, h, r);
  const [shade, tint, scan] = [
    ['#00060a', '#04191f', '#3789a865'],
    ['#090407', '#281712', '#934d4958'], x < 170 && h > 100 ? ['#000300', '#0a1503', '#15501e49'] : ['#040503', '#101200',
      '#4b541c47'
    ]
  ][side];
  fill(p, grad(y, h, 0, shade, .56, shade, 1, tint));
  clip(p, () => {
    // Recessed CRT with fine horizontal scan lines and shading along the lip.
    for (let j = y + .8; j < y + h; j += 2) line(x, j, x + w, j, scan, .74);
    stroke(p, '#00000050', 10);
    stroke(p, '#00000080', 4);
    stroke(p, '#000000cb', 1.9);
  });
}

function displayWell(x, y, w, h, r, side, m) {
  const p = rounded(x, y, w, h, r);
  stroke(p, m[5], 12);
  stroke(p, grad(y, h, 0, m[3], .05, m[1], .14, m[4], .94, m[0], 1, m[2]), 10.7);
  stroke(p, grad(y, h, 0, m[1], .09, m[4], .95, m[0], 1, m[4]), 9.3);
  stroke(p, shine(x, w, m), 2.2);
  stroke(p, m[5], 1.25);
  glass(x, y, w, h, r, side);
}

function cash(x, y, side, m) {
  const bezel = rounded(x, y, 113, 25, 5);
  stroke(bezel, '#060708', 4);
  stroke(bezel, enamel(y, 25, m), 2.6);
  fill(bezel, shine(x, 113, m));
  grainOn(bezel);
  line(x + 4, y + .25, x + 109, y + .25, m[3], .9);
  const win = rounded(x + 3, y + 3, 107, 18.6, 3);
  stroke(win, m[5], 2.2);
  stroke(win, enamel(y + 3, 19, m), 1.25);
  glass(x + 3, y + 3, 107, 18.6, 3, side);
}

function pipe(x, y, w, h, m) {
  const p = rounded(x, y, w, h, .72);
  stroke(p, m[5], 1.6);
  fill(p, grad(y, h, 0, m[0], .12, m[1], .26, m[2], .36, m[3], .45, m[2], .55, m[1], .78, m[0], .9, m[4], 1, m[1]));
  grainOn(p, .45);
}

function utilitySlot() {
  const p = rounded(182.5, 488, 38.6, 107, 6);
  fill(p, '#040408cb');
  for (const y of [515, 542, 567]) line(184, y, 219, y, '#514b4129', .8);
}

// Shared power window. Its live fill and pointer still come from the game.
function power(x, y, m) {
  const well = rounded(x - 3, y - 3, 284, 11, 1);
  stroke(well, m[0], 2);
  fill(well, m[5]);
  line(x, y - 1.6, x + 278, y - 1.6, m[2], .88);
  line(x, y - .6, x + 278, y - .6, m[1], .65);
  line(x, y + 6.8, x + 278, y + 6.8, m[4], 1.2);
  rect(x, y, 278, 6, grad(y, 6, 0, m[1], .16, m[2], .28, m[3], .42, m[1], .57, m[0], .72, '#050505', 1, '#141912'));
  flip(2 * x + 278, () => {
    pipe(x - 14, y - 2.5, 13.8, 11, m);
    line(x - 11.4, y - 2.3, x - 6, y + 7.3, m[4], .82);
    line(x - 10.6, y - 2.3, x - 5, y + 7.3, m[2], .77);
    pipe(x - 4, y - 2, 3.7, 10, m);
  });
}

function bank(x, y, w, h, m) {
  const p = rounded(x, y, w, h, 4);
  fill(p, '#080706');
  stroke(p, m[0], 1.6);
  stroke(p, grad(y, h, 0, m[3], .2, m[2], 1, m[0]), .9);
}

function america() {
  const m = steel;
  // Silver lamp housing with an inset black vent above the radar.
  const hood = new Path2D('M-2 419 H132 Q136 419 140 415 L144 412 H174 V431 H158 L165 439 H-2 Z');
  plate(hood, 417, 21, m);
  const vent = new Path2D('M4 438 V428 Q4 425 7 425 H133 L143 418 H172 V430 H54 L40 438 Z');
  fill(vent, grad(425, 12, 0, '#030406', 1, '#162730'));
  stroke(vent, '#8ba2b3', .62);
  stroke(new Path2D('M5 424 H131 Q136 424 141 419 L146 415 H172'), '#f5fffe', 1.45);
  line(0, 419.5, 133, 419.5, '#ebfaff', 1.3);
  line(53, 431.4, 170, 431.4, '#90c8f3', .7);
  // The shoulders curve down to the narrow power tube.
  const back = new Path2D('M-2 453 H175 C195 450 218 468 247 469 H552 C572 468 596 449 621 449 H803 V604 H-2 Z');
  fill(back, grad(450, 150, 0, '#445d6b', .16, '#152432', 1, '#0d1625'));
  grainOn(back);
  flip(799, () => {
    const slope = new Path2D('M177 449 C196 448 224 470 250 470 L250 482 H176 Z');
    fill(slope, grad(449, 33, 0, '#0e222c', .6, '#45616a', 1, '#192833'));
    weather(slope, .45);
    const ridge = new Path2D('M177 449 C196 448 224 470 250 470');
    stroke(ridge, '#b4e5f2', 2.9);
    stroke(ridge, '#f2feff', 1.2);
  });
  const cashMount = shape([308, 462, 328, 442, 472, 442, 492, 462]);
  plate(cashMount, 442, 22, m);
  flip(800, () => {
    const ear = shape([313, 462, 331, 444, 351, 444, 351, 464]);
    fill(ear, shine(314, 36, m));
    fill(shape([320, 462, 331, 448, 345, 448, 345, 462]), '#0b1118');
    pipe(331, 444, 16, 5, steel);
    pipe(331, 455, 17, 6, alloy);
    line(320, 460, 330, 449, '#62757f', 1.55);
  });
  cash(343, 435, 0, m);
  const rail = box(220, 463, 358, 20, 5);
  fill(rail, grad(463, 20, 0, '#0b0a0d', .21, '#272629', .4, '#181e25', 1, '#080d13'));
  line(242, 464, 557, 464, '#c5bbba', .55);
  pipe(176, 470, 447, 9, m);
  power(260, 470, m);
  const lip = new Path2D('M573 482 H599 V471 L611 460 H623 L640 449 H801 V487 H573 Z');
  fill(lip, grad(450, 33, 0, '#565546', 1, '#252623'));
  stroke(new Path2D('M583 474 H600 L612 461 H624'), '#9ca6ae', 1);
  const shelf = new Path2D(
    'M602 485 V472 L622 452 Q625 449 629 449 H645 V459 Q645 464 651 464 H695 Q700 464 700 458 V451 H718 V459 Q718 465 724 465 H767 Q773 465 773 458 V451 H805 V486 Z'
    );
  fill(shelf, grad(449, 36, 0, '#515149', .55, '#343530', 1, '#191e24'));
  grainOn(shelf);
  weather(shelf, .28);
  stroke(shelf, across(602, 197, 0, '#15191f', .1, '#e4f4fe', .29, '#7a7771', .53, '#efe4d3', .82, '#67605b', 1, '#a39485'), 1);
  line(626, 449.5, 642, 449.5, '#fff', 1.45);
  bank(646, 444, 54, 19, alloy);
  bank(719, 444, 54, 19, alloy);
  // Blued steel frame with separate polished lips around the three screens.
  const frame = (x, y, w, h, r) => {
    const outer = rounded(x - 6, y - 6, w + 12, h + 12, r + 5.7);
    fill(outer, grad(y - 6, h + 10, 0, '#7990a9', .095, '#2f4459', .51, '#26384e', 1, '#141e31'));
    grainOn(outer);
    clip(outer, () => {
      stroke(outer, grad(y - 6, h, 0, '#d6f4ff', .09, '#5a7c95', .9, '#182a40', 1, '#081827'), 2);
      stroke(outer, across(x, w, 0, '#21273468', .12, '#b8d6f82c', .68, '#121d2e13', 1, '#00000014'), 6);
    });
    const inset = rounded(x, y, w, h, r);
    stroke(inset, grad(y, h, 0, '#c4e8ff', .07, '#385670', .95, '#283c4c', 1, '#d5e4fa'), 2.1);
    stroke(inset, '#040a11', 1.1);
    glass(x, y, w, h, r, 0);
  };
  frame(6, 441.2, 169, 154, 9.5);
  frame(617, 475.2, 176.5, 120, 9);
  frame(183, 488.3, 425.5, 107, 9);
  utilitySlot();
}

function china() {
  const m = bronze;
  const deck = new Path2D(
    'M-3 435 H185 Q197 422 211 438 L223 449 Q237 463 268 463 H540 Q567 463 585 447 L603 434 Q608 428 622 439 L659 439 H801 V602 H-3 Z'
    );
  plate(deck, 432, 60, m);
  weather(deck, .65);
  // Raised red lacquer surrounds the funds counter and twin gold bosses.
  const mount = new Path2D('M296 470 L326 439 Q330 435 335 435 H465 Q470 435 474 439 L505 470 Z');
  plate(mount, 435, 33, red);
  fill(shape([305, 468, 332, 441, 468, 441, 495, 468]), '#2d0d0b');
  line(333, 441, 467, 441, '#ffcab0', 1.3);
  line(333, 444, 467, 444, '#ecfbf4', 1.1);
  flip(800, () => {
    const t = shape([306, 467, 326, 448, 333, 448, 355, 467]);
    plate(t, 448, 19, m);
    weather(t, .35);
    bolt(329.6, 456.4, 3.35, m);
  });
  cash(342.7, 433.7, 1, m);
  pipe(219, 462, 362, 19, m);
  power(260, 469, m);
  line(261, 475.3, 537, 475.3, '#838e39', .85);
  flip(799, right => {
    // Swept shoulder with a darker inset below the bright ridge.
    plate(new Path2D('M180 439 L195 431 Q201 427 209 434 L240 465 L227 469 L181 443 Z'), 430, 40, alloy);
    const joint = shape([216, 463, 256, 466, 256, 478, 229, 478]);
    fill(joint, grad(464, 14, 0, '#998760', .32, '#f4e4bf', .52, '#675443', 1, '#1d120b'));
    for (let i = 0; i < 5; i++) {
      const x = 220 + i * 7;
      line(x, 464 + i * .54, x + 7, 477 - i * .35, '#180c0b', 2.2);
      line(x + 1, 464 + i * .54, x + 8, 477 - i * .35, '#ffffd6', .66);
    }
    // In Split the radar rim starts at y=417. The selection panel's rim
    // starts at 423 and meets the diagonal bevel at (640, 427).
    const cap = new Path2D(right ?
      'M6 424 H132 Q150 423 178 435 Q190 440 198 430 Q191 445 165 438 H6 Z' :
      'M6 418 H132 Q161 416 180 425 C190 430 194 428 198 426 Q187 443 165 438 H6 Z');
    plate(cap, right ? 423 : 417, right ? 15 : 21, m);
    clip(cap, () => {
      for (let i = 18; i < 177; i += 8) {
        line(i, 428, i + 4, 436, '#211714', 1.85);
        line(i + 1, 428, i + 5, 436, '#e1cfab', .8);
      }
    });
    const horn = new Path2D(right ?
      'M-3 423 H133 Q152 423 178 434 Q190 439 198 429 Q194 444 181 439 Q159 430 134 430 H-3 Z' :
      'M-3 417 H133 Q158 416 181 426 Q191 430 198 426 Q193 434 183 432 Q165 425 134 425 H-3 Z');
    fill(horn, enamel(right ? 423 : 417, 15, alloy));
    stroke(horn, '#3c2d20', .82);
    stroke(new Path2D(right ?
      'M-3 424 H133 C163 425 182 446 196 432' :
      'M-3 418 H133 C177 417 181 434 196 428'), '#fff8e8', 1.4);
    grainOn(horn, .55);
  });
  const rib = new Path2D('M174 444 Q191 444 223 479');
  stroke(rib, '#290e04', 9);
  stroke(rib, '#ffecad', 7.8);
  stroke(rib, grad(443, 37, 0, '#f20e02', .5, '#cd1a11', 1, '#4a0101'), 5.6);
  stroke(rib, '#fe7151', .8);
  const badge = shape([0, 418.7, 126, 418.7, 138, 439, 96, 439, 88, 428, 0, 428]);
  plate(badge, 418, 25, alloy);
  weather(badge, .3);
  const bed = new Path2D(
    'M575 482 Q613 443 638 443 V456 Q638 463 645 463 H682 Q690 463 690 456 V448 Q690 443 694 443 H704 Q710 443 710 448 V456 Q710 463 716 463 H766 Q774 463 774 455 V447 Q774 440 780 440 H805'
    );
  stroke(bed, '#190a08', 9);
  stroke(bed, '#ffedbb', 7);
  stroke(bed, '#8d0501', 5.6);
  stroke(bed, '#ff1804', 2.7);
  stroke(bed, '#ff9172', .6);
  // Bronze rims tinted green by the thin CRT gasket.
  function frame(x, y, w, h) {
    displayWell(x, y, w, h, 8.5, 1, alloy);
    const rim = rounded(x - 2.2, y - 2.2, w + 4.4, h + 4.4, 10);
    stroke(rim, grad(y, h, 0, '#93bd53', .04, '#716c47', .6, '#4a3224', 1, '#92775a'), .62);
  }
  frame(6, 440, 169, 155);
  frame(617, 474, 177, 121);
  frame(184, 488, 423, 107);
  fill(rounded(185, 490, 43, 103, 4), '#08050759');
  // Fluted corner columns between the screens. Each ridge catches its own light.
  for (const x of [174, 606]) {
    const pillar = rounded(x, 484, 12, 120, 5);
    fill(pillar, shine(x, 12, m));
    clip(pillar, () => {
      for (let y = 492; y < 611; y += 6.5) {
        const coil = new Path2D('M' + (x - 1) + ' ' + y + ' Q' + (x + 4) + ' ' + (y - .9) + ' ' + (x + 13) + ' ' + (y + 6));
        stroke(coil, m[5], 5.6);
        stroke(coil, across(x, 12, 0, m[0], .25, m[1], .47, m[3], .65, m[2], 1, m[0]), 4.2);
        stroke(coil, across(x, 12, 0, m[1], .4, '#fffef4', .57, '#ffeab5', .97, m[4]), 1);
      }
      grainOn(pillar, .6);
    });
  }
  // Corner protectors.
  for (const [x, y, sx, sy] of [
      [0, 428, 1, 1],
      [0, 599, 1, -1],
      [799, 466, -1, 1],
      [799, 599, -1, -1]
    ]) {
    move(x, y, () => {
      c.scale(sx, sy);
      const p = shape([-3, 0, 20, 0, 20, 3, 3, 20, -3, 20]);
      plate(p, 0, 19, alloy);
      bolt(3, 6, 2.5, m);
    });
  }
}

function gla() {
  const m = brass;

  function cable(d, tint = '#9e8861') {
    const p = new Path2D(d);
    stroke(p, '#0c0a07', 3.4);
    stroke(p, grad(412, 68, 0, '#6b440f', .36, '#292320', 1, '#594c39'), 2.5);
    c.save();
    c.translate(-.35, -.6);
    stroke(p, tint, .68);
    c.restore();
  }
  cable('M7 425 C11 397 37 400 47 424', '#b08924');
  cable('M20 424 C32 393 51 414 54 425', '#d7bd62');
  cable('M85 422 Q92 406 113 419', '#e3c070');
  const plateBack = shape([-1, 418, 117, 418, 133, 427, 170, 427, 214, 458, 325, 461, 346, 444, 469, 444, 487, 460, 572, 460, 598,
    449, 634, 449, 669, 425, 803, 425, 803, 603, -1, 603
  ]);
  plate(plateBack, 426, 60, m);
  weather(plateBack);
  const cap = shape([-2, 418, 117, 418, 129, 427, 214, 427, 214, 449, 155, 449, 0, 442]);
  plate(cap, 418, 14, alloy);
  weather(cap);
  pipe(-2, 426, 213, 13, alloy);
  line(0, 431, 194, 431, '#f6e9c9', .97);
  line(0, 432.5, 177, 432.5, '#1a1310', 1);
  const topRail = shape([196, 462, 232, 456, 297, 459, 504, 459, 576, 457, 608, 462, 608, 488, 190, 488]);
  plate(topRail, 456, 22, m);
  weather(topRail, .86);
  pipe(220, 460, 365, 17, alloy);
  const housing = shape([298, 465, 329, 441, 470, 441, 494, 467, 495, 471, 298, 471]);
  plate(housing, 441, 24, brass);
  weather(housing, .55);
  rect(329, 445, 140, 21, shine(323, 141, m));
  rect(329, 445, 140, 21, '#1f130a97');
  bolt(463, 449, 2.8, m);
  for (let i = 0; i < 3; i++)
    cable('M' + (304 + i * 4) + ' 467 Q316 ' + (449 + i * 4) + ' 351 ' + (448 + i * 2), i === 1 ? '#e7d3a9' : '#998462');
  cash(342.8, 438.7, 2, m);
  flip(799, () => {
    const brace = shape([174, 444, 196, 444, 233, 465, 234, 480, 173, 483]);
    plate(brace, 444, 31, m);
    weather(brace, .9);
    pipe(164, 466, 96, 13, m);
    for (let i = 0; i < 4; i++) pipe(182 + i * 12, 465, 5.5, 15, m);
    const hose = shape([218, 465, 260, 466, 260, 478, 218, 479]);
    fill(hose, grad(465, 15, 0, '#211b12', .32, '#ae9864', .45, '#aa895e', .58, '#503716', .65, '#2a1c0c', 1, '#755a32'));
    grainOn(hose);
    weather(hose);
    for (let i = 0; i < 4; i++) pipe(218 + i * 11, 465, i % 2 ? 6 : 3, 14, alloy);
  });
  power(259, 470, m);
  line(259, 475.5, 537, 475.5, '#cda95c', .8);
  // Close-fitting machined bezels on the corroded upper plate.
  const shelf = shape([602, 450, 663, 450, 684, 425, 800, 425, 800, 480, 563, 480]);
  plate(shelf, 431, 37, m);
  weather(shelf, .85);
  cable('M618 449 C617 437 630 442 643 434');
  const socket = (x, y, w, h) => {
    const p = box(x, y, w, h, 5.5);
    stroke(p, '#080705', 3.8);
    fill(p, enamel(y, h, alloy));
    stroke(p, shine(x, w, alloy), 2.2);
    line(x + 5, y + .43, x + w - 5, y + .43, '#fffde5', .89);
    weather(p, .66);
    grainOn(p);
    bank(x + 5, y + 4, w - 10, h - 8, alloy);
  };
  socket(633, 429.8, 71.4, 32.3);
  socket(715, 427, 79.5, 35.7);
  for (const [x, y, w, h] of [
      [6, 441, 169, 154],
      [615, 475, 179, 120],
      [181, 488, 425, 107]
    ]) {
    const rim = rounded(x - 5.7, y - 6, w + 11.5, h + 12, 14);
    plate(rim, y - 6, h + 11, m);
    weather(rim, .86);
    grainOn(rim);
    fill(rim, '#371f1288');
    clip(rim, () => {
      stroke(rim, grad(y - 6, h, 0, '#e2c69b', .1, '#ffe4a530', 1, '#5a3c28'), 1.35);
      line(x + 5, y - 4, x + w - 5, y - 4, '#47311d', 1);
    });
    const p = rounded(x, y, w, h, 8);
    stroke(p, shine(x, w, m), 2.3);
    stroke(p, m[5], 1.35);
    glass(x, y, w, h, 8, 2);
  }
  utilitySlot();
  for (let i = 0; i < 3; i++) cable('M' + (190 + i * 6) + ' 435 Q' + (185 + i * 6) + ' 468 ' + (168 + i * 5) + ' 492', '#796858');
  fill(circ(195, 436, 16), '#110e0e');
  fill(circ(195, 436, 14), enamel(422, 27, alloy));
  fill(circ(195, 436, 11.5), '#28221e');
  for (const x of [168, 605]) {
    const strap = box(x, 485, 13, 119, .8);
    plate(strap, 485, 119, m);
    fill(strap, across(x, 13, 0, '#65452866', .18, '#8e683349', .76, '#1a0e0725', 1, '#190f0688'));
    weather(strap, 1);
    grainOn(strap);
    fill(strap, '#2b1a1096');
    line(x + .62, 486, x + .62, 600, '#c5ab79', .64);
    line(x + 12, 486, x + 12, 600, '#120a06', .9);
    for (let i = 0; i < 3; i++) bolt(x + 7.3, 509 + 34 * i, 3.45, m);
  }
}

// Keycaps keep the four retail states. The last USA tab extends behind
// the next socket, so its glyph sits over the switch rather than the tab.
function keycap(w, h, side, state, tab) {
  const off = state === 'I',
    pressed = state === 'P',
    lit = state === 'H';
  const m = off ? alloy : [steel, red, brass][side];
  const p = tab === 1 ?
    new Path2D('M1 14 L13 2 Q14 1 16 1 H68 Q71 1 71 5 V13 Q71 16 68 16 H56 Q54 16 54 19 V25 Q54 29 50 29 H5 Q1 29 1 25 Z') :
    tab === 2 ? new Path2D('M1 5 Q1 1 5 1 H75 Q79 1 79 5 V13 Q79 16 76 16 H58 Q55 16 55 19 V25 Q55 29 51 29 H5 Q1 29 1 25 Z') :
    side === 2 ? box(1, 1, w - 2, h - 2, 2.8) : rounded(1, 1, w - 2, h - 2, 3.25);
  stroke(p, '#050303', 2.15);
  const materials = [
    ['#f1f8ff', '#6c7d8b', '#415262', '#374450', '#7f9eb4'],
    ['#fff1e0', '#f92516', '#d50204', '#8a0302', '#4b0003'],
    ['#f6de9d', '#856b40', '#534327', '#3b321f', '#80694c']
  ];
  const colors = off ? ['#9e938a', '#64594f', '#463d37', '#312b26', '#453c38'] : materials[side];
  const [rim, top, a, b, base] = colors;
  const y = pressed ? 1.65 : 0;
  fill(p, pressed ? grad(1, h, 0, m[5], .25, b, .8, a, 1, top) :
    grad(1, h, 0, rim, .08, top, .32, a, .73, b, .94, base, 1, m[0]));
  grainOn(p, .92);
  if (side === 2) weather(p, .82);
  clip(p, () => {
    stroke(p, '#04050bd0', 2.2);
    stroke(p, grad(1, h, 0, pressed ? '#17131a' : m[3], .46, m[4], .65, m[0], 1, m[2]), 1.23);
    fill(p, across(0, w, 0, '#00000065', .14, '#f7ffff12', .53, '#00000000', .9, '#ffffff08', 1, '#00000050'));
    const l = tab === 1 ? 14 : 3.2,
      r = tab ? 52 : w - 3.2;
    if (!pressed) {
      line(l, 2.18, w - 3, 2.18, rim, 1.18);
      line(l + 1, 2.22, w - 5, 2.22, '#ffffffbb', .53);
    }
    line(4, h - 3.25, r, h - 3.25, m[5], 1.8);
    line(4, h - 3.82, r, h - 3.82, lit ? rim : m[2], .8);
    if (side === 2)
      for (const x of [w * .29, w * .76]) line(x, 1.3, x, 4 + y, '#493521', .8);
    if (lit) fill(p, glow(tab ? 29 : w / 2, h * .52, w * .57, 0, '#ffcd5a12', 1, '#ffcd5a00'));
  });
}

function emblem(p, ink, off) {
  stroke(p, off ? '#968273' : '#4f2605', 1.52);
  fill(p, off ? '#161210' : ink);
}

function utility(kind, state, w, h, side) {
  const off = state === 'I',
    hot = state === 'H',
    down = state === 'P';
  keycap(w, h, side, state, 0);
  move(w / 2, h / 2 + (down ? 1 : 0) - .25, () => {
    const gold = grad(-8, 16, 0, '#fff37c', .34, '#ffd811', .75, '#ffbc00', 1, '#ff8800');
    const ink = hot ? '#ffed4c' : gold;
    if (!off) fill(circ(0, 0, 11), glow(0, 0, 11, 0, hot ? '#ffdf2384' : '#ffb9064d', 1, '#ffa50000'));
    if (kind === 'Options') {
      for (const [x, y] of [
          [-5, -6.5],
          [-9, -2.9]
        ]) {
        const p = rounded(x, y, 12.8, 8.8, .48);
        stroke(p, off ? '#7d7268' : '#713605', 2.6);
        fill(p, off ? '#393431' : side === 1 ? '#9b0602' : '#26303b');
        stroke(p, off ? '#201d1b' : ink, 1.38);
        line(x, y + 1.2, x + 12.8, y + 1.2, off ? '#201d1b' : ink, 1.15);
      }
    } else if (kind === 'Worker') {
      emblem(new Path2D('M-7 5 L3 -4 Q3 -9 8 -8 L5 -6 L7 -4 L9 -6 Q9 -1 5 -1 L-5 8 Z'), ink, off);
      emblem(new Path2D('M-9 -3 L-4 -8 Q0 -9 2 -6 L-.5 -6 L-1 -4 L7 5 L4.8 7.3 L-4 -2 L-6 -3 L-7 -1 Z'), ink, off);
      if (!off) fill(circ(-1, 0, 2.55), '#ffe43c');
    } else if (kind === 'Chat') {
      emblem(new Path2D('M-5 4 C-12 1 -9 -7 0 -7 C12 -7 13 5 0 5 L-2 5 Q-5 8 -10 7 Q-6 6 -5 4 Z'), ink, off);
    } else {
      const p = circ(0, 0, 7.35);
      stroke(p, '#1a0d08', 2.5);
      fill(p, side === 1 ? '#770800' : '#29231d');
      stroke(p, off ? '#60594c' : ink, 1.3);
      fill(shape([-1.53, -5.1, 1.53, -5.1, .74, 1.9, -.74, 1.9]), off ? '#151513' : ink);
      fill(circ(0, 4.25, 1.34), off ? '#151513' : ink);
    }
    if (!off && hot) fill(circ(0, 0, 11), glow(0, 0, 11, 0, '#fff59323', 1, '#ffee8200'));
  });
}

function switchButton(kind, state, w, h, side) {
  const rank = kind === 'General',
    off = state === 'I',
    lit = state === 'H' || state === 'P';
  const tab = side === 0 ? (rank ? 2 : 1) : 0;
  keycap(w, h, side, state, tab);
  move(tab ? (rank ? 27 : 29) : w / 2, h / 2 + (state === 'P' ? .93 : 0) - .45, () => {
    if (rank) {
      for (const x of [-14.2, 0, 14.2]) move(x, 0, () => {
        const r = x ? 4.6 : 8.3;
        if (lit) {
          fill(circ(0, 0, r + 5), glow(0, 0, r + 5, 0, '#fff5a4', .25, '#ffd958ae', .57, '#ffb00042', 1, '#ffa20000'));
          stroke(star(r), '#ffce19', 1.03);
          fill(star(r), '#fffff3');
        } else {
          c.save();
          c.translate(0, .75);
          stroke(star(r), '#ffeab387', .86);
          c.restore();
          fill(star(r), grad(-r, r * 2, 0, '#030301', .6, off ? '#150f0b' : '#090703', 1, '#332d23'));
        }
      });
    } else {
      if (kind === 'Up') c.scale(1, -1);
      const arrow = shape([-9.8, -4.6, 9.8, -4.6, 0, 5.1]);
      if (lit) fill(circ(0, 0, 12), glow(0, 0, 12, 0, '#90ff15ce', 1, '#77e81700'));
      stroke(arrow, lit ? '#23ef24' : off ? '#675a50' : ['#6088af', '#e1330e', '#a88647'][side], 1.25);
      fill(arrow, lit ? '#eaffee' : off ? '#221e19' : side === 0 ? '#002208' : side === 1 ? '#2c160a' : '#0d0c06');
    }
  });
}

function signal(w, h, side, on) {
  const lens = side === 0 ? rounded(4.8, 2.6, 25.7, 12.8, 4) : side === 1 ? shape([4, 2.5, 26, 2.5, 31, 13, 10, 13]) : circ(11,
    12, 10.6);
  stroke(lens, '#110e09', 2.75);
  stroke(lens, grad(0, h, 0, '#fff2c9', .34, '#4c1f08', 1, '#090705'), 1.24);
  fill(lens, on ? grad(2, h - 4, 0, '#fffac1', .16, '#ff8a35', .57, '#ff1601', 1, '#950000') :
    side === 2 ? glow(9, 8, 16, 0, '#857767', .6, '#514137', 1, '#292325') :
    grad(2, 12, 0, '#f4d7c0', .24, '#9c6652', .6, '#734337', .92, '#301210', 1, '#1c0b0a'));
  clip(lens, () => {
    if (on) fill(lens, glow(w / 2, h / 2, 10, 0, '#ffed90bf', 1, '#fff78500'));
    line(6, 4.3, w - 8, 4.3, side === 2 ? '#e0cdb593' : '#fffada', 1.1);
    if (side === 0) {
      line(6, 11, w - 6, 11, '#240505', 1.85);
      line(7, 11.4, w - 8, 11.4, on ? '#ffdf9d' : '#da8c7f', .75);
      line(6, 13, w - 6, 13, '#270504', .73);
    }
    grainOn(lens);
  });
}

function experience(side) {
  const m = [
    ['#47e8f8', '#00ce85'],
    ['#ffae62', '#fa1805'],
    ['#edc65a', '#eb7214']
  ][side];
  stroke(rounded(.6, .65, 19.8, 105.6, .6), m[0], .64);
  stroke(rounded(10.5 - 5.95, 2.5, 11.9, 11.9, 5.8), m[0], .83);
  move(10.5, 8.4, () => {
    stroke(star(4.84), '#201608', 1.5);
    fill(star(4.84), m[0]);
  });
  line(1, 17, 20, 17, m[0], .83);
  stroke(box(2.8, 19, 14.9, 85.6, .5), m[1], .75);
  for (let i = 0; i < 28; i++) {
    const y = 20.1 + i * 3.04;
    line(3, y, 17.8, y, '#000a09', 1.02);
    line(3, y + 1.23, 6.8, y + 1.23, m[1], 1.1);
    line(14.2, y + 1.23, 17.8, y + 1.23, m[1], 1.1);
  }
}

// Insignia visible only while the selection pane is empty.
const gilt = ['#382006', '#b88129', '#f9d165', '#fffad7', '#785024', '#160b03'];

function badgePlate(p, paint, edge = '#100d0a', r = 1.45) {
  stroke(p, edge, r);
  fill(p, paint);
}

function usaInsignia() {
  // Sword, folded silver wings, two-tone shield and the eagle's yellow talons.
  move(69.5, 0, () => {
    badgePlate(shape([-2, 7, 2, 7, 3, 89, 0, 104, -3, 89]), shine(-2.5, 5, alloy));
    badgePlate(shape([-16, 28, -11, 23, 11, 23, 16, 28, 7, 26, 0, 32, -7, 26]), enamel(23, 8, gilt));
    badgePlate(circ(0, 7, 3.65), glow(-1, 5, 6, 0, '#fffdec', .31, '#dcc288', 1, '#362914'));
    for (const d of [-1, 1]) {
      c.save();
      c.scale(d, 1);
      const plume = shape([1, 39, 20, 25, 26, 32, 53, 24, 47, 38, 44, 39, 40, 47, 36, 48, 32, 56, 29, 57, 25, 65, 13, 78, 3,
        71
      ]);
      badgePlate(plume, d < 0 ? '#102858' : '#951512');
      for (let i = 0; i < 4; i++) {
        const top = 25 + 11 * i,
          outer = 52 - i * 7.2;
        const p = shape([3, 42 + i * 9, outer, top, outer - 5, top + 11, 10, 53 + i * 8]);
        badgePlate(p, across(3, outer - 3, 0, '#7e3e14', .24, '#e8ce91', .5, '#fffae0', .78, '#c6ac84', 1, '#85541f'),
          '#4b2e18', .85);
        line(9, 40 + i * 9, outer - 1, top + 1, '#fff9e6', .85);
      }
      const shield = new Path2D('M0 36 Q19 35 25 24 L29 31 Q26 52 10 73 L0 69 Z');
      badgePlate(shield, d < 0 ? across(0, 27, 0, '#071023', .6, '#243c89', .8, '#5362ab', 1, '#112858') :
        across(0, 27, 0, '#58060b', .56, '#c42517', .8, '#e73716', 1, '#7b0713'));
      stroke(new Path2D('M0 37 Q18 36 24 29'), d < 0 ? '#959dd6' : '#ff9487', 1.35);
      badgePlate(shape([4, 41, 21, 37, 14, 58, 6, 70, 2, 62]), enamel(37, 32, gilt));
      for (let i = 0; i < 2; i++) {
        const x = 3 + i * 5;
        badgePlate(shape([x, 66, x + 5, 65, x + 10, 82 - i * 4, x + 5, 87 - i * 4]), shine(x, 9, gilt));
      }
      c.restore();
    }
    badgePlate(new Path2D('M-8 46 Q-6 40 4 42 L10 43 L8 48 L4 46 L8 57 L1 64 L-6 57 L-2 47 Z'), '#fffbde');
    fill(shape([-2, 44, 2, 43, 3, 47]), '#191611');
    badgePlate(shape([-9, 46, -3, 45, -4, 49, -8, 52]), '#e7b933', '#27180b', .9);
    move(0, 64, () => badgePlate(star(10.4), enamel(-11, 20, gilt)));
  });
}

function chinaInsignia() {
  move(69.5, 58, () => {
    badgePlate(circ(0, 0, 46), '#150805');
    badgePlate(circ(0, 0, 35), grad(-35, 70, 0, '#4f0404', .38, '#d4210e', .8, '#ffbb35', 1, '#fff6ac'));
    move(0, 12, () => badgePlate(star(22), grad(-22, 44, 0, '#ffffff', 1, '#ffe8ac'), '#9d411b', 1.2));
    // Interlocking gold scales curl around the red disk.
    for (let k = -11; k <= 11; k++) {
      c.save();
      c.rotate(k * .202);
      const scale = shape([-5.1, 34, 1, 35.6, 6.5, 40.2, 1.4, 47, -7, 46, -.3, 40]);
      badgePlate(scale, enamel(34, 13, gilt));
      line(-4.8, 45.2, .3, 45.9, '#fffad4', 1.15);
      c.restore();
    }
    for (const d of [-1, 1]) {
      c.save();
      c.scale(d, 1);
      const horn = new Path2D('M1 -38 Q18 -39 30 -51 Q25 -38 16 -35 L31 -38 L21 -30 L12 -27 L0 -28 Z');
      badgePlate(horn, enamel(-49, 23, gilt));
      badgePlate(shape([0, -40, 9, -43, 23, -45, 13, -41, 3, -34, 0, -32]), '#eae5ce');
      const mane = new Path2D(
        'M8 -27 L24 -37 L34 -34 L26 -32 Q48 -27 41 -12 L38 -20 L29 -19 L33 -24 L24 -27 L20 -16 L13 -10 L8 -12 Z');
      badgePlate(mane, shine(7, 34, gilt));
      const cheek = shape([0, -32, 10, -32, 19, -35, 17, -28, 25, -20, 17, -21, 9, -15, 0, -17]);
      badgePlate(cheek, grad(-34, 18, 0, '#fff5c8', .5, '#dfc094', 1, '#f7c145'));
      badgePlate(shape([4, -24, 18, -29, 13, -23, 6, -22]), '#fff', '#391d05', 1.2);
      fill(circ(9, -24.5, 1.45), '#350b00');
      const whisker = new Path2D('M3 -17 Q13 -22 22 -16 Q33 -10 37 -21 Q38 -13 30 -11 Q23 -9 15 -15 L9 -16 L3 -14 Z');
      badgePlate(whisker, '#fffce4');
      c.restore();
    }
    badgePlate(shape([-14, -15, -7, -19, 7, -19, 14, -15, 10, -7, 8, -11, 4, -7, 0, -10, -5, -7, -8, -11, -11, -7]), enamel(-
      19, 12, gilt));
    for (const x of [-6, 6]) fill(circ(x, -15, 1.65), '#301600');
  });
}

function glaInsignia() {
  move(69.5, 66, () => {
    const dark = ['#110e0b', '#7d643c', '#cfaf70', '#fff4c7', '#493519', '#0b0804'];
    badgePlate(circ(0, 1, 42), shine(-42, 84, dark));
    badgePlate(circ(0, 2, 39), glow(0, 0, 40, 0, '#735529', .8, '#21180c', 1, '#12100c'));
    badgePlate(circ(0, 8, 30), shine(-29, 58, dark));
    badgePlate(circ(0, 9, 27), '#1d180e');
    for (const d of [-1, 1]) {
      c.save();
      c.scale(d, 1);
      const wing = new Path2D('M6 34 Q60 18 41 -23 L57 -14 Q73 22 17 32 L9 39 H4 Z');
      badgePlate(wing, across(3, 55, 0, '#ecd094', .49, '#a4885d', .73, '#513a20', 1, '#130f0b'));
      stroke(new Path2D('M9 34 Q46 26 53 -1'), '#c8a574', .8);
      c.restore();
    }
    for (const a of [-.88, 0, .88]) {
      c.save();
      c.rotate(a);
      const tip = a === 0 ? -60 : -64;
      const blade = shape([-4, -30, -4, tip + 20, 0, tip, 4, tip + 20, 4, -30, 0, -26]);
      badgePlate(blade, across(-4, 8, 0, '#211609', .4, '#423620', .5, '#dbca9a', .63, '#614f30', 1, '#120f0a'));
      badgePlate(rounded(-7, -35, 14, 3, 1.4), shine(-7, 14, gilt), '#301806', .9);
      bolt(0, -27, 2.9, gilt);
      c.restore();
    }
    badgePlate(circ(0, 9, 22), shine(-22, 44, gilt));
    fill(circ(0, 9, 19.4), glow(0, 14, 25, 0, '#fffcec', .72, '#fff5ba', 1, '#be9d6c'));
  });
}

// The short power tray and the join strips have their own drawing rectangles.
// The level ribbon, unlike the frame, also uses its mapped size for motion.
function ribbon(side) {
  const [a, b] = [
    ['#11639b', '#d9ecfc'],
    ['#ff2626', '#ffed00'],
    ['#347d10', '#cefdc2']
  ][side];
  c.save();
  c.globalAlpha = .72;
  fill(shape([0, 0, 97, 0, 97, 380, 48.5, 429, 0, 380]), grad(0, 430, 0, a, 1, b));
  flip(97, () => {
    fill(shape([3, 0, 8, 0, 8, 387, 3, 382]), grad(0, 390, 0, a, 1, '#eeeeee'));
    line(10, 0, 10, 391, '#10090f', 2.8);
    line(17, 0, 17, 398, '#f9f5ed', 1);
  });
  c.restore();
  for (let i = 0; i < 4; i++) {
    move(48.5, 69 + i * 86, () => {
      stroke(star(28), '#ffffff28', 7);
      stroke(star(28), '#ffffff5a', 2.4);
      c.globalCompositeOperation = 'destination-out';
      fill(star(28), '#ffffff');
    });
  }
}

function rail(side, right) {
  const m = [steel, alloy, brass][side];
  if (right) {
    c.translate(48, 0);
    c.scale(-1, 1);
  }
  const casing = rounded(1, 1, 72, 222, 16);
  plate(casing, 1, 222, m);
  fill(casing, shine(0, 45, m));
  grainOn(casing);
  const seal = rounded(6, .8, 78, 222, 14);
  fill(seal, side === 1 ? '#720806' : m[4]);
  stroke(seal, m[3], 1.05);
  const inner = rounded(10.3, .8, 70, 222, 12);
  stroke(inner, '#0a0a0b', 2.8);
  fill(inner, across(10, 39, 0, m[1], .24, m[4], .52, m[1], 1, m[4]));
  grainOn(inner, .85);
  weather(inner, side === 0 ? .29 : .58);
  line(15, 9, 15, 214, m[2], .74);
  if (side === 2)
    for (let i = 0; i < 4; i++) bolt(34, 15 + 64 * i, 3.75, m);
}

function tray(side) {
  const m = [steel, bronze, brass][side];
  const surround = box(.6, .8, 58.5, 54.5, 3);
  fill(surround, '#05060780');
  stroke(surround, m[0], 1.2);
  clip(surround, () => {
    for (const y of [0, 46.7]) pipe(0, y, 60, 9, m);
    pipe(50, 0, 10, 56, m);
    fill(box(51.4, 4, 6.9, 48, 1), shine(51, 7, m));
    line(1, 9.2, 1, 47, m[2], 1);
    line(49, 9.2, 49, 47, m[2], 1);
    grainOn(surround, .56);
    bolt(55, 6, 1.8, m);
    bolt(55, 50, 1.8, m);
  });
}

function details() {
  begin('ClassicHudDetails', 512, 512);
  for (const [side, name] of ['America', 'China', 'GLA'].entries()) {
    const code = ['SA', 'SN', 'SU'][side];
    const mark = [usaInsignia, chinaInsignia, glaInsignia][side];
    sprite(['USLevelUP', 'CHINALevelUP', 'GLALevelUP'][side], 1 + side * 99, 1, 97, 430, () => ribbon(side));
    sprite(code + 'TraySmall', 1 + 99 * side, 438, 60, 56, () => tray(side));
    sprite(code + 'EmptyFrame', 300 + side * 57, 457, 55, 47, () => {
      c.save();
      c.globalAlpha = .34;
      c.scale(.39, .42);
      mark();
      c.restore();
      stroke(box(.5, .5, 54, 46), ['#3b87c6', '#c83c23', '#8c632f'][side], 1);
    });
    for (const [i, end] of ['Left', 'Right'].entries()) {
      sprite('ClassicSplit' + name + end, 299 + side * 50, 1 + i * 226, 48, 224, () => rail(side, i));
    }
  }
  sprite('SATray', 450, 1, 60, 214, () => {
    rect(0, 0, 60, 214, '#060b1040');
    for (const x of [2, 54]) rect(x, 0, 4, 214, shine(x, 4, steel));
    for (const y of [3, 46, 88, 129, 171, 210]) line(6, y, 54, y, '#638ebc', 1);
  });
  sprite('PowerBarSlider', 475, 457, 11, 6, () => {
    const p = shape([0, .5, 10.9, .5, 5.5, 5.6]);
    stroke(p, '#1c2022', 1.5);
    fill(p, grad(0, 6, 0, '#687071', .43, '#ffffff', 1, '#d0d1ce'));
  });
  for (const [i, key] of ['G', 'Y', 'R'].entries()) {
    sprite('PowerPoint' + key, 475 + 9 * i, 470, 6, 6, () => {
      const [light, body, shade] = [
        ['#6aff2c', '#00df03', '#00a605'],
        ['#fff14c', '#f7d408', '#c5a700'],
        ['#ff603a', '#f60600', '#ce0402']
      ][i];
      rect(0, 0, 6, 6, grad(0, 6, 0, light, .26, '#fffef0', .4, light, .6, body, .88, shade, 1, light));
    });
  }
  return finish();
}

// The game reuses the same three pages for the base factions and their generals.
// Retain the differing cap heights and the original suffix conventions.
function faction(side) {
  const [name, code, y, h, draw, toggle, keyW, keyH, starW, starH, litW, litH] = [
    ['America', 'SA', 408, 191, america, 'MinMax', 72, 31, 80, 31, 35, 18],
    ['China', 'SN', 414, 184, china, 'MaxMin', 47, 31, 58, 31, 35, 17],
    ['GLA', 'SU', 399, 200, gla, 'MaxMin', 59, 26, 65, 29, 22, 24],
  ][side];
  begin('Classic' + name + 'Hud', 1024, 256);
  sprite('InGameUI' + name + 'Base', 1, 1, 799, h, draw, y);
  sprite(code + 'Logo', 803, 1, 139, 109, () => {
    [usaInsignia, chinaInsignia, glaInsignia][side]();
    // The emblems sit behind the same glass as the selection pane.
    c.globalCompositeOperation = 'source-atop';
    rect(0, 0, 139, 109, '#0b0b1321');
    for (let y = 1; y < 109; y += 2) line(0, y, 139, y, '#07081147', .68);
  });
  sprite(code + 'ExpBar', 995, 2, 21, 107, () => experience(side));
  ['I', 'H'].forEach((s, i) => sprite(code + 'UAttack' + s, 952, 2 + i * 27, litW, litH, (w, h) => signal(w, h, side, i)));
  ['', 'H', 'P', 'I'].forEach((s, i) => {
    for (const [j, kind] of ['Options', 'Worker', 'Beacon', 'Chat'].entries()) {
      const suffix = side === 2 && kind === 'Worker' && !s ? 'E' : s;
      const height = side === 1 && kind === 'Options' && s === 'P' ? 26 : side === 2 && kind === 'Worker' ? 25 : 24;
      sprite(code + kind + suffix, 1 + (i % 2 * 4 + j) * 36, 202 + (i >> 1) * 26, 34, height,
        (w, h) => utility(kind, s, w, h, side));
    }
    const up = side === 2 ? s + 'U' : 'U' + s;
    const row = 112 + i * 34;
    sprite(code + toggle + s, 803, row, keyW, keyH, (w, h) => switchButton('Down', s, w, h, side));
    sprite(code + toggle + up, 879, row, keyW, keyH, (w, h) => switchButton('Up', s, w, h, side));
    sprite(code + 'General' + s, 300 + 84 * i, 206, starW, starH, (w, h) => switchButton('General', s, w, h, side));
  });
  return finish();
}

fs.writeFileSync(path.join(mappings, 'ClassicFactionHud.ini'), [0, 1, 2].map(faction).concat(details()).join('\r\n'));
