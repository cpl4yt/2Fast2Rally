// Writes the tileable surface textures in res/textures/ that aren't photos.
//   node tools/gentextures.js            all of them
//   node tools/gentextures.js wood metal just these
// Ones that are photos now (see PHOTOS) are only written when you name them.
// It overwrites what is there.
// Most are near-white greys: the game multiplies them with the part's own colour.
const fs = require('fs'), path = require('path'), zlib = require('zlib');
const OUT = process.env.OUT || path.join(__dirname, '..', 'res', 'textures');

// --- PNG ---
function writePng(name, w, h, px) {
	const raw = Buffer.alloc(h * (w * 4 + 1));
	for (let y = 0; y < h; y++) px.copy(raw, y * (w * 4 + 1) + 1, y * w * 4, (y + 1) * w * 4);
	const chunk = (type, data) => {
		const b = Buffer.concat([Buffer.from(type), data]), len = Buffer.alloc(4), crc = Buffer.alloc(4);
		len.writeUInt32BE(data.length); crc.writeUInt32BE(zlib.crc32(b));
		return Buffer.concat([len, b, crc]);
	};
	const head = Buffer.alloc(13);
	head.writeUInt32BE(w, 0); head.writeUInt32BE(h, 4); head[8] = 8; head[9] = 6;
	fs.writeFileSync(path.join(OUT, name + '.png'), Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
		chunk('IHDR', head), chunk('IDAT', zlib.deflateSync(raw, { level: 9 })), chunk('IEND', Buffer.alloc(0))]));
}

// --- Noise that repeats at the edges. x and y run 0..1 across the picture. ---
const mod = (a, n) => ((a % n) + n) % n;
const clamp = (v, a = 0, b = 1) => Math.min(b, Math.max(a, v));
const mix = (a, b, t) => a + (b - a) * t;
const step = (a, b, v) => { const t = clamp((v - a) / (b - a)); return t * t * (3 - 2 * t); };
function hash(x, y, s) {
	let h = Math.imul(x, 374761393) ^ Math.imul(y, 668265263) ^ Math.imul(s, 1274126177);
	h = Math.imul(h ^ (h >>> 13), 1103515245);
	h = Math.imul(h ^ (h >>> 16), 2246822519);
	return ((h ^ (h >>> 15)) >>> 0) / 4294967296;
}
function noise(x, y, nx, ny, s) {
	x *= nx; y *= ny;
	const x0 = Math.floor(x), y0 = Math.floor(y), fx = x - x0, fy = y - y0;
	const u = fx * fx * (3 - 2 * fx), v = fy * fy * (3 - 2 * fy);
	const g = (a, b) => hash(mod(a, nx), mod(b, ny), s);
	return mix(mix(g(x0, y0), g(x0 + 1, y0), u), mix(g(x0, y0 + 1), g(x0 + 1, y0 + 1), u), v);
}
function fbm(x, y, nx, ny, octaves, s) {
	let sum = 0, amp = 1, total = 0;
	for (let i = 0; i < octaves; i++) { sum += amp * noise(x, y, nx << i, ny << i, s + i); total += amp; amp *= 0.55; }
	return sum / total;
}
// Distance to the nearest and second nearest of scattered points, and the nearest one's own number.
function cells(x, y, nx, ny, s) {
	x *= nx; y *= ny;
	const x0 = Math.floor(x), y0 = Math.floor(y);
	let a = 9, b = 9, id = 0;
	for (let j = -1; j <= 1; j++) for (let i = -1; i <= 1; i++) {
		const cx = x0 + i, cy = y0 + j, mx = mod(cx, nx), my = mod(cy, ny);
		const d = Math.hypot(cx + hash(mx, my, s) - x, cy + hash(mx, my, s + 1) - y);
		if (d < a) { b = a; a = d; id = hash(mx, my, s + 2); } else if (d < b) b = d;
	}
	return [a, b, id];
}
// Thin random scratches, as a wrapped map of strengths.
function scratches(n, count, seed, slope, longest) {
	const m = new Float32Array(n * n);
	for (let i = 0; i < count; i++) {
		const r = k => hash(i, k, seed), len = n * longest * (0.2 + 0.8 * r(2)), a = slope(r(3));
		let x = r(0) * n, y = r(1) * n;
		for (let t = 0; t < len; t++) {
			const k = mod(Math.round(y), n) * n + mod(Math.round(x), n);
			m[k] = Math.max(m[k], (0.3 + 0.7 * r(4)) * Math.sin(Math.PI * t / len));
			x += Math.cos(a); y += Math.sin(a);
		}
	}
	return m;
}

// Crushed stone: straight-sided pieces, higher in the middle. Gives how high (0..1) and which one.
function stones(x, y, n, s, keep) {
	const c = cells(x, y, n, n, s), id = (c[2] * 7919) % 1;
	return c[2] < keep ? [step(0.03, 0.42, c[1] - c[0]), id] : [0, id];
}
// Short strokes, later ones over earlier ones: brightness and a number for each pixel.
// len and wide are in pixels, turn(r) gives the direction.
function strokes(n, count, seed, len, wide, turn, from = 0.35) {
	const b = new Float32Array(n * n), id = new Float32Array(n * n);
	for (let i = 0; i < count; i++) {
		const r = k => hash(i, k, seed), a = turn(r(2)), l = len * (0.55 + 0.9 * r(3)), w = wide * (0.7 + 0.6 * r(6)), ca = Math.cos(a), sa = Math.sin(a);
		const cx = r(0) * n, cy = r(1) * n, reach = Math.ceil(l / 2 + w), v = from + (1 - from) * (0.75 * i / count + 0.25 * r(4));
		for (let y = -reach; y <= reach; y++) for (let x = -reach; x <= reach; x++) {
			const u = (x * ca + y * sa) / (l / 2), t = (y * ca - x * sa) / (w / 2 * (1 - 0.75 * u * u));
			if (Math.abs(u) > 1 || Math.abs(t) > 1) continue;
			const k = mod(Math.round(cy) + y, n) * n + mod(Math.round(cx) + x, n);
			b[k] = v * (1 - 0.22 * t * t) * (0.86 + 0.14 * u); id[k] = r(5);
		}
	}
	return [b, id];
}

const grey = v => [v, v, v, 1];
const tone = (r, g, b, k) => [r / 255 * k, g / 255 * k, b / 255 * k, 1];

// name: [size, function of (x, y, pixel index) giving r, g, b, a in 0..1]
const textures = {
	// Lacquer that has seen a few stages: dust, stone chips and fine scratches.
	paint: () => {
		const s = scratches(512, 70, 5, r => (r - 0.5) * 0.7, 0.25);
		return [512, (x, y, i) => {
			const dust = step(0.45, 0.8, fbm(x, y, 4, 4, 5, 10));
			const chip = cells(x, y, 26, 26, 30), size = chip[2] > 0.88 ? 0.03 + 0.08 * (chip[2] - 0.88) / 0.12 : 0;
			let v = 0.93 - 0.12 * dust - 0.05 * hash(i, 1, 3) - 0.16 * s[i];
			if (chip[0] < size) v *= 0.62;
			return grey(v);
		}];
	},
	glass: () => [256, (x, y) => {
		const streak = fbm(x + y, y, 5, 1, 3, 40), dust = fbm(x, y, 8, 8, 4, 44);
		return grey(0.62 + 0.36 * step(0.42, 0.72, streak) - 0.16 * step(0.5, 0.8, dust));
	}],
	// Grained like a dashboard.
	plastic: () => [512, (x, y, i) => {
		const c = cells(x, y, 60, 60, 50);
		return grey(0.55 + 0.4 * step(0.03, 0.3, c[1] - c[0]) * (0.85 + 0.15 * c[2]) - 0.14 * fbm(x, y, 4, 4, 4, 53) + 0.06 * hash(i, 2, 4));
	}],
	// Tread blocks. u runs round the tyre, v across it.
	tread: () => [256, (x, y, i) => {
		const across = y * 5, row = Math.floor(across), fy = across - row;
		const along = x * 4 + (row % 2) * 0.5 + Math.abs(y - 0.5) * 1.2, fx = mod(along, 1);
		const edge = Math.min(fx, 1 - fx) * 1.6, side = Math.min(fy, 1 - fy);
		const block = step(0.1, 0.17, Math.min(edge, side)), sipe = Math.abs(fx - 0.5) < 0.035 ? 0.6 : 1;
		return grey(mix(0.25, (0.88 - 0.15 * fbm(x, y, 8, 8, 3, 60)) * sipe, block) + 0.05 * hash(i, 3, 6));
	}],
	// Brushed along u.
	metal: () => {
		const s = scratches(512, 40, 7, r => (r - 0.5) * 3, 0.2);
		return [512, (x, y, i) => grey(0.7 + 0.24 * fbm(x, y, 3, 180, 2, 70) - 0.2 * step(0.55, 0.85, fbm(x, y, 5, 5, 5, 74)) + 0.14 * s[i] + 0.04 * hash(i, 4, 7))];
	},
	// Woven cloth.
	fabric: () => [512, (x, y, i) => {
		const n = 64, a = x * n, b = y * n, over = (Math.floor(a) + Math.floor(b)) % 2;
		const fa = a % 1, fb = b % 1;
		const thread = over ? Math.sin(Math.PI * fb) * (0.75 + 0.25 * Math.sin(Math.PI * fa)) : Math.sin(Math.PI * fa) * (0.6 + 0.25 * Math.sin(Math.PI * fb));
		return grey(0.5 + 0.44 * thread - 0.16 * fbm(x, y, 5, 5, 4, 80) + 0.06 * hash(i, 5, 8));
	}],
	concrete: () => [512, (x, y, i) => {
		const pit = cells(x, y, 34, 34, 90), hole = pit[2] > 0.7 && pit[0] < 0.16 ? 0.62 : 1;
		const warp = 0.05 * fbm(x, y, 6, 6, 3, 96), crack = cells(x + warp, y + warp, 2, 2, 98);
		let v = 0.7 + 0.32 * fbm(x, y, 4, 4, 6, 92) - 0.24 * step(0.55, 0.8, fbm(x, y, 7, 2, 4, 94)) + 0.07 * hash(i, 6, 9);
		if (crack[1] - crack[0] < 0.008) v *= 0.7;
		return grey(v * hole);
	}],
	// Four planks, grain along u.
	wood: () => [512, (x, y, i) => {
		const p = Math.floor(y * 4), f = y * 4 - p, shift = hash(p, 1, 100);
		const wave = 0.06 * fbm(x, y, 3, 8, 3, 101);
		const ring = 0.5 + 0.5 * Math.sin((f + wave * 6 + shift) * 38 + 6 * fbm(x, y, 2, 12, 2, 104));
		let v = 0.66 + 0.2 * ring * fbm(x, y, 4, 64, 2, 106) + 0.2 * noise(x, y, 6, 200, 108) + 0.14 * (shift - 0.5);
		const gap = Math.min(f, 1 - f);
		v *= mix(0.3, 1, step(0.01, 0.05, gap));
		const joint = Math.abs(mod(x - shift, 1)) < 0.006 ? 0.35 : 1;
		for (const n of [0.25, 0.75]) if (Math.hypot(mod(x - shift - 0.03, 1), (f - n) / 4) < 0.007) v *= 0.35;
		return grey(v * joint + 0.03 * hash(i, 7, 10));
	}],
	// White lines, worn through to the road.
	road_paint: () => [256, (x, y, i) => {
		const wear = fbm(x, y, 8, 8, 5, 110), v = 0.82 + 0.16 * fbm(x, y, 12, 12, 3, 114);
		return [v, v, v * 0.97, clamp(1.25 - 1.5 * step(0.5, 0.75, wear) - 0.2 * hash(i, 8, 11), 0.05)];
	}],
	water: () => [512, (x, y) => {
		const wx = x + 0.05 * fbm(x, y, 4, 4, 3, 120), wy = y + 0.05 * fbm(x, y, 4, 4, 3, 125);
		const a = cells(wx, wy, 7, 9, 130), b = cells(wx, wy, 15, 19, 135);
		const crest = step(0.22, 0, a[1] - a[0]) * 0.6 + step(0.25, 0, b[1] - b[0]) * 0.3;
		return grey(0.55 + 0.22 * fbm(x, y, 3, 5, 4, 140) + 0.4 * crest);
	}],
	// Seen from kilometres away: treetops, and bare rock. v = 0 is the top.
	// The forest has rows of crowns, each lit from above and dark at its foot.
	hills_forest: () => [512, (x, y) => {
		let v = 0.3, best = 0;
		for (let j = 0; j < 3; j++) {
			const rows = 20, r = Math.floor(y * rows) + j, n = 38;
			for (let i = -1; i <= 1; i++) {
				const k = Math.floor(x * n) + i, h = q => hash(mod(k, n), mod(r, rows), 150 + q), cx = (k + 0.5 + 0.7 * (h(0) - 0.5)) / n;
				const down = (y - (r - 1.6 + 0.7 * h(1)) / rows) * rows / (1.5 + 0.8 * h(2));   // 0 at the tip
				if (down < 0 || down > 1) continue;
				const half = down * (0.55 + 0.3 * h(3)) * (0.86 + 0.14 * Math.sin(down * 26)), side = (x - cx) * n / Math.max(half, 0.02);
				if (Math.abs(side) < 1 && r >= best) { best = r; v = (0.5 + 0.34 * h(4)) * (1.12 - 0.5 * down) * (1 + 0.18 * side); }
			}
		}
		return grey(v + 0.2 * (fbm(x, y, 3, 3, 4, 155) - 0.5));
	}],
	hills_rock: () => [512, (x, y) => {
		const w = x + 0.12 * fbm(x, y, 3, 3, 4, 160), ridge = 1 - Math.abs(2 * fbm(w, y, 7, 3, 5, 165) - 1);
		return grey(0.45 + 0.5 * Math.pow(ridge, 2.2) - 0.22 * step(0.5, 0.75, fbm(x, y, 16, 10, 4, 170)));
	}],
	cardboard: () => [256, (x, y, i) => grey(0.82 + 0.07 * Math.sin(y * 2 * Math.PI * 32) + 0.16 * (fbm(x, y, 40, 10, 2, 180) - 0.5) - 0.14 * step(0.55, 0.8, fbm(x, y, 3, 3, 4, 184)) + 0.05 * hash(i, 9, 12))],
	// Ribbed headlight glass.
	lens: () => [128, (x, y) => grey(0.62 + 0.36 * Math.pow(Math.abs(Math.sin(x * Math.PI * 8)), 0.6) * (0.8 + 0.2 * Math.abs(Math.sin(y * Math.PI * 4))))],
	// Wraps a head: u = 0.5 is the front, v = 0 the crown.
	face: () => [256, (x, y) => {
		const u = x - 0.5, au = Math.abs(u), n = 0.94 + 0.1 * fbm(x, y, 12, 12, 4, 190);
		const line = 0.3 + 0.025 * Math.sin(x * 2 * Math.PI * 9) + 0.42 * step(0.17, 0.24, au);
		if (y < line) return tone(74, 50, 34, 0.65 + 0.6 * noise(x, y, 90, 6, 194));
		if (Math.hypot((au - 0.065) / 0.026, (y - 0.47) / 0.03) < 1) return Math.hypot(au - 0.065, y - 0.47) < 0.015 ? tone(40, 30, 28, 1) : tone(240, 240, 238, 1);
		if (Math.abs(au - 0.065) < 0.034 && Math.abs(y - 0.41) < 0.01) return tone(74, 50, 34, 1);
		if (au < 0.014 && y > 0.48 && y < 0.57) return tone(205, 160, 132, n);
		if (au < 0.055 && Math.abs(y - 0.645 + u * u * 6) < 0.012) return tone(150, 70, 62, 1);
		return tone(228, 186, 158, n);
	}],
	snow: () => [512, (x, y, i) => {
		const drift = fbm(x, y, 3, 5, 5, 200), k = 0.6 + 0.3 * drift + (hash(i, 10, 13) > 0.985 ? 0.08 : 0) - 0.03 * hash(i, 11, 13);
		return [k * 0.96, k * 0.98, k * 1.02, 1];
	}],
	// Packed and polished by tyres, with the odd bit of grit.
	snow_road: () => [512, (x, y, i) => {
		const c = cells(x, y, 40, 40, 210), grit = c[2] > 0.86 && c[0] < 0.13 ? 0.62 : 1;
		const lump = cells(x, y, 14, 14, 215), k = (0.56 + 0.24 * fbm(x, y, 5, 5, 5, 220) + 0.04 * step(0, 0.4, lump[1] - lump[0]) - 0.04 * hash(i, 12, 14)) * grit;
		return [k * 0.95, k * 0.98, k * 1.04, 1];
	}],
	// What a tyre leaves behind: u along the track.
	tyre_mark: () => [128, (x, y) => {
		const f = mod(x * 4 + Math.abs(y - 0.5) * 1.6, 1), bar = step(0.08, 0.2, Math.min(f, 1 - f));
		const edge = step(0, 0.12, Math.min(y, 1 - y));
		return [1, 1, 1, edge * mix(0.55, 1, bar) * (0.75 + 0.25 * fbm(x, y, 8, 8, 3, 230))];
	}],
	// What lamps throw: the picture fills the cone, black is no light, up is up.
	// Round reflector: a hot middle and rings from the lens.
	light_round: () => [256, (x, y) => {
		const r = Math.hypot(x - 0.5, y - 0.52) * 2, a = Math.atan2(y - 0.52, x - 0.5);
		const k = (0.95 * Math.exp(-r * r * 7) + 0.42 * step(1, 0.35, r)) * (1 + 0.16 * Math.sin(r * 42)) * (0.92 + 0.08 * Math.sin(a * 24)) * (0.85 + 0.3 * fbm(x, y, 5, 5, 3, 250));
		return [k, k * 0.92, k * 0.74, 1];
	}],
	// Square lamp: a wide band under a sharp cut-off that steps up on the right, streaked by the fluted glass.
	light_square: () => [256, (x, y) => {
		const u = (x - 0.5) * 2, cut = 0.45 - 0.09 * step(0.02, 0.28, u), below = step(cut - 0.02, cut + 0.035, y);
		const flute = 0.84 + 0.2 * Math.abs(Math.sin(x * Math.PI * 15)) * (0.6 + 0.8 * noise(x, y, 15, 2, 256));
		const hot = 0.75 * Math.exp(-u * u * 5 - Math.pow((y - 0.53) * 9, 2)), wide = 0.5 * Math.exp(-u * u * 1.6) * step(1, 0.5, y);
		const k = ((hot + wide) * below + 0.05 * Math.exp(-u * u * 3)) * flute;
		return [k, k * 0.95, k * 0.82, 1];
	}],
	// The row of rally lamps: long and tight, dappled by the honeycomb in the lens.
	light_spot: () => [256, (x, y) => {
		const r = Math.hypot(x - 0.5, (y - 0.46) * 1.25) * 2, c = cells(x, y, 16, 16, 260);
		const k = (1.05 * Math.exp(-r * r * 9) + 0.25 * step(0.85, 0.4, r)) * (0.78 + 0.3 * step(0.02, 0.25, c[1] - c[0]));
		return [k, k * 0.97, k * 0.9, 1];
	}],
	// Both tail lamps, red through ribbed plastic.
	light_tail: () => [256, (x, y) => {
		const u = Math.abs(x - 0.5) * 2, k = (Math.exp(-Math.pow((u - 0.36) * 3.2, 2) - Math.pow((y - 0.6) * 4, 2)) + 0.2 * step(1, 0.3, u)) * (0.72 + 0.28 * Math.abs(Math.sin(x * Math.PI * 22)) * Math.abs(Math.sin(y * Math.PI * 22)));
		return [k, k * 0.09, k * 0.05, 1];
	}],
	// Short turf: blades over thatch in tufts, with clover, dry stalks, dead leaves and some bare earth.
	// One repeat is 9 m.
	grass: () => {
		const n = 1024, [b, t] = strokes(n, 120000, 300, 15, 2.6, r => r * 2 * Math.PI, 0.3);
		return [n, (x, y, i) => {
			const patch = fbm(x, y, 4, 4, 5, 310), tuft = fbm(x, y, 34, 34, 2, 315), bare = 0.8 * step(0.66, 0.8, fbm(x, y, 7, 7, 4, 318));
			const c = cells(x, y, 90, 90, 322), v = (0.32 + 0.72 * b[i]) * (0.74 + 0.52 * tuft);
			if (c[2] > 0.992 && c[0] < 0.2 + 0.2 * b[i]) return tone(150, 116, 72, 0.6 + 0.5 * b[i]);   // a leaf from last year
			if (bare > t[i]) return tone(124, 104, 74, 0.55 + 0.45 * b[i] * tuft + 0.1 * hash(i, 13, 15));
			if (t[i] > 0.93 - 0.12 * patch) return tone(176, 160, 100, v);
			const dry = step(0.4, 0.7, patch);
			return tone(mix(98, 134, dry) + 14 * (t[i] - 0.5), mix(120, 132, dry), mix(62, 76, dry), v);
		}];
	},
	// A driven road, u across it (2.5 m a repeat): crushed stone over rolled fines, swept off
	// the two wheel lines and loose between them. Brighter is higher, as the shader has it.
	gravel: () => [512, (x, y, i) => {
		const wander = 0.03 * (fbm(x, y, 2, 2, 2, 352) - 0.5), lane = Math.min(Math.abs(mod(x + wander, 1) - 0.2), Math.abs(mod(x + wander, 1) - 0.8));
		const loose = step(0.05, 0.19, lane), patch = fbm(x, y, 3, 3, 4, 350);
		let v = 0.4 + 0.14 * fbm(x, y, 48, 48, 3, 320) + 0.05 * hash(i, 13, 15) + 0.05 * (1 - loose), warm = 0.5;
		for (const [n, s, keep, high] of [[92, 324, 0.5, 0.11], [58, 330, 0.36, 0.17], [30, 340, 0.13, 0.25]]) {
			const [h, id] = stones(x + 0.004 * noise(x, y, 64, 64, 345), y, n, s, keep * (0.45 + 0.75 * loose) * (0.6 + 0.8 * patch));
			if (h > 0.04) { v = mix(v - 0.09, 0.42 + high * (0.35 + id), step(0.04, 0.3, h)) + 0.05 * h; warm = id; }
		}
		v *= 0.88 + 0.24 * patch;
		return tone(mix(226, 240, warm), mix(226, 222, warm), mix(224, 200, warm), v);
	}],
	// Packed earth: clods and crumbs, a few stones, needles and twigs trodden in.
	dirt: () => {
		const [b, t] = strokes(512, 700, 362, 17, 1.7, r => r * 2 * Math.PI, 0.6);
		return [512, (x, y, i) => {
			const wx = x + 0.02 * fbm(x, y, 8, 8, 2, 361), clod = cells(wx, y, 22, 22, 360), damp = fbm(x, y, 3, 3, 5, 365);
			let v = 0.5 + 0.3 * fbm(x, y, 24, 24, 4, 366) + 0.12 * step(0, 0.35, clod[1] - clod[0]) * clod[2] + 0.06 * hash(i, 14, 16);
			v *= 0.72 + 0.5 * damp;
			const [h, id] = stones(x, y, 40, 370, 0.1);
			if (h > 0.05) return tone(156 + 20 * id, 142 + 8 * id, 124, 0.5 + 0.3 * h + 0.2 * id);
			return b[i] > 0 ? tone(150, 118, 78, b[i] * (0.6 + 0.4 * t[i])) : tone(142, 108, 76, v);
		}];
	},
	// Over everything that grows, and rocks. Leaves on leaves, darker the deeper; the models lay it
	// on stretched for bark and needles, and small for stone (tools/polishmodels.js).
	foliage: () => {
		const n = 512, [b] = strokes(n, 4600, 370, 30, 14, r => Math.PI / 2 + (r - 0.5) * 3.4, 0.08);
		return [n, (x, y, i) => {
			if (Math.max(Math.min(x, 1 - x), Math.min(y, 1 - y)) < 0.004) return grey(1);   // for snow (scenery.cpp)
			const clump = 0.55 * cells(x + 0.05 * fbm(x, y, 7, 7, 2, 385), y, 5, 5, 380)[0] + 0.9 * (0.75 - fbm(x, y, 6, 6, 3, 388));   // sprays of leaves, dark between
			return grey((0.2 + 0.86 * b[i]) * mix(1.16, 0.6, step(0.2, 0.8, clump)) + 0.05 * hash(i, 15, 17));
		}];
	},
	// Bark: dark furrows. The models stretch it along a pine's trunk and round a birch's.
	bark: () => [512, (x, y, i) => {
		const furrow = step(0.54, 0.68, fbm(x + 0.05 * fbm(x, y, 8, 8, 2, 500), y, 11, 7, 3, 505));
		return grey(0.86 - 0.5 * furrow + 0.28 * (fbm(x, y, 48, 32, 2, 507) - 0.5) + 0.07 * hash(i, 19, 21));
	}],
	// Stone: broad patches, thin cracks, grain.
	stone: () => [512, (x, y, i) => {
		const crack = step(0.05, 0.0, Math.abs(fbm(x, y, 5, 5, 4, 601) - 0.5));
		return grey(0.78 + 0.55 * (fbm(x, y, 7, 7, 5, 600) - 0.5) - 0.35 * crack + 0.16 * (hash(i, 23, 27) - 0.5));
	}],
	// Rolled asphalt: stone chips in tar, polished where the wheels run.
	tarmac: () => [512, (x, y, i) => {
		const lane = Math.min(Math.abs(mod(x, 1) - 0.2), Math.abs(mod(x, 1) - 0.8)), worn = step(0.2, 0.04, lane);
		let v = 0.225 + 0.05 * fbm(x, y, 60, 60, 2, 400) + 0.03 * hash(i, 16, 18);
		const [h, id] = stones(x, y, 110, 404, 0.62), [g, jd] = stones(x, y, 64, 408, 0.22);
		v += 0.12 * h * (0.25 + id) + 0.13 * g * jd;
		v *= 0.9 + 0.12 * worn + 0.24 * (fbm(x, y, 3, 4, 5, 412) - 0.5);
		return tone(250, 251, 255, v);
	}],
	clouds: () => [512, (x, y) => {
		const d = fbm(x + 0.08 * fbm(x, y, 4, 4, 3, 240), y, 4, 4, 7, 245), a = step(0.43, 0.7, d);
		const v = 1 - 0.22 * step(0.6, 0.85, d);
		return [v, v, v, a];
	}],
};

const PHOTOS = ['fabric', 'wood', 'concrete', 'plastic', 'metal', 'snow', 'snow_road', 'hills_rock', 'cardboard'];
const wanted = process.argv.slice(2);
for (const [name, make] of Object.entries(textures)) {
	if (wanted.length ? !wanted.includes(name) : PHOTOS.includes(name)) continue;
	const [n, f] = make(), px = Buffer.alloc(n * n * 4);
	for (let y = 0; y < n; y++) for (let x = 0; x < n; x++) {
		const i = y * n + x, c = f((x + 0.5) / n, (y + 0.5) / n, i);
		for (let k = 0; k < 4; k++) px[i * 4 + k] = Math.round(clamp(c[k]) * 255);
	}
	writePng(name, n, n, px);
	console.log(name);
}
