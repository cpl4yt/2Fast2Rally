// Finishes the models tools/importmodels.js made. Run it after that, as often as you like:
//   node tools/polishmodels.js nature       trees, bushes and rocks
//   node tools/polishmodels.js cars [car]   liveries and wheels
//   node tools/polishmodels.js trackside    barriers, gantries, tents, flags and billboards
//
// nature: rounds the shading of crowns, trunks and rocks (no more triangles), and lays
//   foliage.png on by kind: stretched for bark, down the slope for needles, small on stone.
// trackside: scuffs and grime over the plain colours, lettering on the barriers, a new poster.
// cars: redraws the pack's 256 pixel liveries (kept in tools/liveries) at 1024 with clean
//   edges, soft shade in corners and under edges, shut lines, lamp ribs, grille slats,
//   lettering and road dirt; and builds new wheels with a round tyre, deep rim and spokes.
const fs = require("fs"), path = require("path"), zlib = require("zlib");
const root = path.join(__dirname, ".."), models = process.env.MODELS || path.join(root, "res", "models"), sources = path.join(__dirname, "liveries");

const clamp = (v, a = 0, b = 1) => Math.min(b, Math.max(a, v)), mix = (a, b, t) => a + (b - a) * t;
const step = (a, b, v) => { const t = clamp((v - a) / (b - a)); return t * t * (3 - 2 * t); };
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]], dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const unit = a => { const l = Math.hypot(a[0], a[1], a[2]) || 1; return [a[0] / l, a[1] / l, a[2] / l]; };
function hash(x, y, s) {
	let h = Math.imul(x, 374761393) ^ Math.imul(y, 668265263) ^ Math.imul(s, 1274126177);
	h = Math.imul(h ^ (h >>> 13), 1103515245); h = Math.imul(h ^ (h >>> 16), 2246822519);
	return ((h ^ (h >>> 15)) >>> 0) / 4294967296;
}
function noise(x, y, s) {
	const a = Math.floor(x), b = Math.floor(y), u = x - a, v = y - b, f = t => t * t * (3 - 2 * t);
	return mix(mix(hash(a, b, s), hash(a + 1, b, s), f(u)), mix(hash(a, b + 1, s), hash(a + 1, b + 1, s), f(u)), f(v));
}
const fbm = (x, y, s) => (noise(x, y, s) + 0.5 * noise(x * 2, y * 2, s + 1) + 0.25 * noise(x * 4, y * 4, s + 2)) / 1.75;

// --- PNG: any 8 bit one in, RGBA out. ---
function readPng(b) {
	const w = b.readUInt32BE(16), h = b.readUInt32BE(20), n = { 0: 1, 2: 3, 4: 2, 6: 4 }[b[25]], data = [];
	for (let o = 8; o < b.length;) { const l = b.readUInt32BE(o); if (b.toString("latin1", o + 4, o + 8) === "IDAT") data.push(b.subarray(o + 8, o + 8 + l)); o += 12 + l; }
	const raw = zlib.inflateSync(Buffer.concat(data)), s = w * n, d = Buffer.alloc(h * s), px = Buffer.alloc(w * h * 4);
	for (let y = 0; y < h; y++) for (let x = 0, f = raw[y * (s + 1)]; x < s; x++) {
		const a = x >= n ? d[y * s + x - n] : 0, u = y ? d[(y - 1) * s + x] : 0, c = x >= n && y ? d[(y - 1) * s + x - n] : 0;
		d[y * s + x] = raw[y * (s + 1) + 1 + x] + [0, a, u, (a + u) >> 1, paeth(a, u, c)][f];
	}
	for (let i = 0; i < w * h; i++) for (let k = 0; k < 4; k++) px[i * 4 + k] = n >= 3 ? (k < n ? d[i * n + k] : 255) : k < 3 ? d[i * n] : n === 2 ? d[i * n + 1] : 255;
	return { w, h, px };
}
function paeth(a, u, c) { const p = a + u - c, A = Math.abs(p - a), U = Math.abs(p - u), C = Math.abs(p - c); return A <= U && A <= C ? a : U <= C ? u : c; }
function writePng({ w, h, px }) {
	const s = w * 4, raw = Buffer.alloc(h * (s + 1));
	for (let y = 0; y < h; y++) {
		let best = Infinity;
		for (const f of [1, 2, 4]) {
			const o = Buffer.alloc(s + 1); let sum = 0; o[0] = f;
			for (let x = 0; x < s; x++) {
				const a = x >= 4 ? px[y * s + x - 4] : 0, u = y ? px[(y - 1) * s + x] : 0, c = x >= 4 && y ? px[(y - 1) * s + x - 4] : 0;
				const v = o[x + 1] = px[y * s + x] - (f === 1 ? a : f === 2 ? u : paeth(a, u, c)); sum += Math.min(v & 255, 256 - (v & 255));
			}
			if (sum < best) { best = sum; o.copy(raw, y * (s + 1)); }
		}
	}
	const chunk = (type, data) => { const b = Buffer.concat([Buffer.from(type), data]), l = Buffer.alloc(4), c = Buffer.alloc(4); l.writeUInt32BE(data.length); c.writeUInt32BE(zlib.crc32(b)); return Buffer.concat([l, b, c]); };
	const head = Buffer.alloc(13); head.writeUInt32BE(w, 0); head.writeUInt32BE(h, 4); head[8] = 8; head[9] = 6;
	return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", head), chunk("IDAT", zlib.deflateSync(raw, { level: 9 })), chunk("IEND", Buffer.alloc(0))]);
}

// --- .glb, as importmodels.js writes them: one mesh, one buffer. ---
function load(file) {
	const b = fs.readFileSync(file), l = b.readUInt32LE(12), j = JSON.parse(b.toString("utf8", 20, 20 + l)), bin = b.subarray(28 + l);
	const view = i => bin.subarray(j.bufferViews[i].byteOffset || 0, (j.bufferViews[i].byteOffset || 0) + j.bufferViews[i].byteLength);
	const read = i => { const a = j.accessors[i], v = view(a.bufferView), n = { SCALAR: 1, VEC2: 2, VEC3: 3 }[a.type], out = [];
		for (let k = 0; k < a.count; k++) { const r = []; for (let c = 0; c < n; c++) r.push(a.componentType === 5126 ? v.readFloatLE((k * n + c) * 4) : v.readUInt16LE((k * n + c) * 2)); out.push(n === 1 ? r[0] : r); } return out; };
	return { materials: j.materials, images: (j.images || []).map(i => Buffer.from(view(i.bufferView))), textures: j.textures || [],
		parts: j.meshes[0].primitives.map(p => { const pos = read(p.attributes.POSITION), nor = read(p.attributes.NORMAL), uv = read(p.attributes.TEXCOORD_0), ix = read(p.indices);
			const tris = []; for (let t = 0; t < ix.length; t += 3) tris.push([0, 1, 2].map(k => [...pos[ix[t + k]], ...nor[ix[t + k]], ...uv[ix[t + k]]])); return { material: p.material, tris }; }) };
}
function save(file, m) {
	const chunks = [], j = { asset: { version: "2.0", generator: "2Fast2Rally polishmodels.js" }, scene: 0, scenes: [{ nodes: [0] }], nodes: [{ mesh: 0 }], meshes: [{ primitives: [] }], materials: m.materials, accessors: [], bufferViews: [], buffers: [] };
	let size = 0;
	const view = b => { j.bufferViews.push({ buffer: 0, byteOffset: size, byteLength: b.length }); const pad = -b.length & 3; chunks.push(b, Buffer.alloc(pad)); size += b.length + pad; return j.bufferViews.length - 1; };
	const accessor = (b, type, componentType, count, extra) => j.accessors.push({ bufferView: view(b), type, componentType, count, ...extra }) - 1;
	for (const p of m.parts) {
		const seen = new Map(), v = [], ix = [];
		for (const t of p.tris) for (const c of t) { const key = c.map(x => x.toFixed(4)).join(); if (!seen.has(key)) { seen.set(key, v.length); v.push(c); } ix.push(seen.get(key)); }
		const column = (a, n) => Buffer.from(new Float32Array(v.flatMap(c => c.slice(a, a + n))).buffer), edge = f => [0, 1, 2].map(a => f(...v.map(c => Math.fround(c[a]))));
		j.meshes[0].primitives.push({ material: p.material, attributes: { POSITION: accessor(column(0, 3), "VEC3", 5126, v.length, { min: edge(Math.min), max: edge(Math.max) }), NORMAL: accessor(column(3, 3), "VEC3", 5126, v.length),
			TEXCOORD_0: accessor(column(6, 2), "VEC2", 5126, v.length) }, indices: accessor(Buffer.from(new Uint16Array(ix).buffer), "SCALAR", 5123, ix.length) });
	}
	if (m.images.length) { j.images = m.images.map(b => ({ mimeType: "image/png", bufferView: view(b) })); j.samplers = [{ magFilter: 9729, minFilter: 9987 }]; j.textures = m.textures; }
	j.buffers.push({ byteLength: size });
	let text = Buffer.from(JSON.stringify(j)); text = Buffer.concat([text, Buffer.alloc(-text.length & 3, 32)]);
	const head = Buffer.alloc(20), mid = Buffer.alloc(8);
	head.write("glTF", 0); head.writeUInt32LE(2, 4); head.writeUInt32LE(28 + text.length + size, 8); head.writeUInt32LE(text.length, 12); head.write("JSON", 16);
	mid.writeUInt32LE(size, 0); mid.write("BIN\0", 4);
	fs.writeFileSync(file, Buffer.concat([head, text, mid, ...chunks]));
}

// --- Nature ---
const spot = v => v.slice(0, 3).map(x => Math.round(x * 500)).join();
// Rounded normals: each corner's faces averaged by their angle, but not across edges sharper than `crease` degrees.
function smooth(tris, crease) {
	const flat = tris.map(t => unit(cross(sub(t[1], t[0]), sub(t[2], t[0])))), at = new Map(), limit = Math.cos(crease * Math.PI / 180);
	tris.forEach((t, i) => t.forEach((v, k) => {
		const a = unit(sub(t[(k + 1) % 3], v)), b = unit(sub(t[(k + 2) % 3], v)), key = spot(v);
		if (!at.has(key)) at.set(key, []); at.get(key).push({ i, w: Math.acos(clamp(dot(a, b), -1, 1)) });
	}));
	return tris.map((t, i) => t.map(v => {
		const n = [0, 0, 0];
		for (const o of at.get(spot(v))) if (dot(flat[o.i], flat[i]) >= limit) for (let k = 0; k < 3; k++) n[k] += flat[o.i][k] * o.w;
		return unit(n);
	}));
}
function polishNature() {
	const dir = path.join(models, "nature");
	for (const file of fs.readdirSync(dir).filter(f => f.endsWith(".glb"))) {
		const m = load(path.join(dir, file)), pine = file.startsWith("pine"), birch = file.startsWith("birch"), tree = /^(pine|birch|oak|dead)/.test(file);
		const leafy = m.parts.filter(p => /Green|Berry/.test(m.materials[p.material].name)), snow = m.parts.filter(p => m.materials[p.material].name === "Snow");
		const crownish = tree || file.startsWith("bush");
		// Leaves of every shade, and the snow on them, are one surface.
		const groups = [crownish ? [...leafy, ...snow] : [], ...m.parts.filter(p => !crownish || !(leafy.includes(p) || snow.includes(p))).map(p => [p])];
		for (const group of groups) {
			const tris = group.flatMap(p => p.tris), crown = group === groups[0]; if (!tris.length) continue;
			const name = m.materials[group[0].material].name, bark = tree && !crown;
			const normals = smooth(tris, crown ? 72 : bark ? 80 : 38);
			// Which clump of leaves (joined triangles) each belongs to, and its middle.
			const clump = new Map(), find = k => { while (clump.get(k) !== k) k = clump.get(k); return k; };
			for (const t of tris) { const k = t.map(spot); for (const s of k) if (!clump.has(s)) clump.set(s, s); clump.set(find(k[1]), find(k[0])); clump.set(find(k[2]), find(k[0])); }
			const middle = new Map();
			for (const t of tris) for (const v of t) { const k = find(spot(v)), c = middle.get(k) || [0, 0, 0, 0]; for (let a = 0; a < 3; a++) c[a] += v[a]; c[3]++; middle.set(k, c); }
			tris.forEach((t, i) => {
				const n = unit(cross(sub(t[1], t[0]), sub(t[2], t[0]))), steep = Math.abs(n[1]) <= 0.7, side = Math.abs(n[0]) > Math.abs(n[2]);
				let first = null;
				const bare = t.map(v => Math.hypot(v[0], v[2]) < 0.05);
				t.forEach((v, k) => {
					let nn = normals[i][k], uv;
					if (crown) {
						const c = middle.get(find(spot(v))), out = unit([v[0] - c[0] / c[3], pine ? 0 : v[1] - c[1] / c[3], v[2] - c[2] / c[3]]);
						nn = unit([0, 1, 2].map(a => nn[a] + out[a] * (pine ? 0.3 : 0.55) + (a === 1 ? 0.28 : 0)));
						// Light finds its way in under the branches.
						if (nn[1] < -0.3) nn = unit([nn[0] || out[0], -0.3 * Math.hypot(nn[0], nn[2]) || -0.1, nn[2] || out[2]]);
					}
					if (crown && pine) {
						// Round the trunk and down the slope.
						let a = Math.atan2(v[2], v[0]) / (2 * Math.PI);
						if (bare[k]) { const o = t.filter((_, q) => !bare[q]); a = o.length ? Math.atan2(o.reduce((s, q) => s + q[2], 0), o.reduce((s, q) => s + q[0], 0)) / (2 * Math.PI) : 0; }
						if (first === null) first = a; else a -= Math.round(a - first);
						uv = [a * 9, (Math.hypot(v[0], v[2]) - v[1]) / 2.3];
					}
					else {
						const [s, r] = steep ? (side ? [v[2], v[1]] : [v[0], v[1]]) : [v[0], v[2]];
						if (crown) uv = [s / 1.8, r / 1.8];
						else if (/Wood|White|Black/.test(name)) uv = birch ? [s / 3.1, r / 0.8] : file.startsWith("log") && !(steep && side) ? [r / 0.55, s / 3.2] : [s / 0.55, r / 3.2];
						else uv = [s / 0.62, r / 0.62];
					}
					t[k] = [v[0], v[1], v[2], ...nn, ...uv];
				});
			});
			let at = 0; for (const p of group) { p.tris = tris.slice(at, at + p.tris.length); at += p.tris.length; }
		}
		save(path.join(dir, file), m);
	}
	console.log("nature done");
}

// --- Lettering: strokes on a grid 4 wide and 6 tall, y up. ---
const letters = { A: ["0,0 2,6 4,0", "0.8,2.2 3.2,2.2"], B: ["0,0 0,6 3,6 4,5 4,4 3,3.2 0,3.2", "3,3.2 4,2.3 4,1 3,0 0,0"], C: ["4,5 3,6 1,6 0,5 0,1 1,0 3,0 4,1"], D: ["0,0 0,6 2.6,6 4,4.6 4,1.4 2.6,0 0,0"],
	E: ["4,6 0,6 0,0 4,0", "0,3 3,3"], F: ["4,6 0,6 0,0", "0,3 3,3"], G: ["4,5 3,6 1,6 0,5 0,1 1,0 3,0 4,1 4,2.8 2.4,2.8"], I: ["2,0 2,6"], K: ["0,0 0,6", "4,6 0,2.6", "1.4,3.7 4,0"], L: ["0,6 0,0 4,0"],
	M: ["0,0 0,6 2,2.6 4,6 4,0"], O: ["1,0 0,1 0,5 1,6 3,6 4,5 4,1 3,0 1,0"], R: ["0,0 0,6 3,6 4,5 4,3.8 3,2.8 0,2.8", "2,2.8 4,0"], S: ["4,5 3,6 1,6 0,5 0,4 1,3.2 3,2.8 4,2 4,1 3,0 1,0 0,1"], T: ["2,0 2,6", "0,6 4,6"],
	U: ["0,6 0,1 1,0 3,0 4,1 4,6"], V: ["0,6 2,0 4,6"], Y: ["0,6 2,3 4,6", "2,3 2,0"],
	0: ["1,0 0,1 0,5 1,6 3,6 4,5 4,1 3,0 1,0"], 1: ["0.8,4.8 2.2,6 2.2,0"], 2: ["0,5 1,6 3,6 4,5 4,3.9 0,0 4,0"], 3: ["0,5 1,6 3,6 4,5 4,4 3,3.2 4,2.3 4,1 3,0 1,0 0,1", "1.6,3.2 3,3.2"], 4: ["3,0 3,6 0,2 4,2"],
	5: ["4,6 0.4,6 0,3.2 1,3.8 3,3.8 4,2.8 4,1 3,0 1,0 0,1"], 6: ["3.6,6 1.6,5.4 0,3 0,1 1,0 3,0 4,1 4,2.4 3,3.4 1,3.4 0,2.4"], 7: ["0,6 4,6 1.4,0"], 8: ["1,3.2 0,4 0,5 1,6 3,6 4,5 4,4 3,3.2 1,3.2 0,2.2 0,1 1,0 3,0 4,1 4,2.2 3,3.2"], 9: ["0.4,0 2.4,0.6 4,3 4,5 3,6 1,6 0,5 0,3.6 1,2.6 3,2.6 4,3.6"] };
const pitch = 5.4;
const strokesOf = word => [...word].flatMap((c, i) => letters[c].flatMap(line => { const p = line.split(" ").map(q => q.split(",").map(Number)); return p.slice(1).map((b, k) => [p[k][0] + i * pitch, p[k][1], b[0] + i * pitch, b[1]]); }));
// How far (x, y) in letter units is from the nearest stroke.
const inkAt = (s, x, y) => { let d = 9; for (const [a, b, c, e] of s) { const u = c - a, v = e - b, t = clamp(((x - a) * u + (y - b) * v) / (u * u + v * v)); d = Math.min(d, Math.hypot(x - a - u * t, y - b - v * t)); } return d; };

// --- Cars ---
// Rim: spokes (0 for a pressed disc with holes), how many, colour, hub.
const wheels = {
	kestrel: ["spokes", 8, "ecece6", "cc2582"], bianca: ["spokes", 5, "c9a24a", "3a3a3e"], vespera: ["spokes", 6, "dcdedd", "d2231a"], imperia: ["spokes", 10, "3b3d43", "d2231a"], quattra: ["holes", 8, "dfe0de", "d2231a"],
	mito: ["holes", 10, "c4c7cf", "45464c"], vortex: ["spokes", 7, "97d624", "2a2b2e"], escala: ["spokes", 4, "b6b9c4", "e5c67a"], banshee: ["spokes", 6, "ecece6", "fbd996"],
};
const numbers = { kestrel: "50", bianca: "157", vespera: "124", imperia: "52", quattra: "123", vortex: "56", escala: "98", banshee: "110" };
const names = ["KALLIO", "BRUME", "FROSTVIK", "RIDGEBACK", "TURBO", "LIMIT", "OIL", "TYRES"];
const colour = h => [0, 2, 4].map(i => parseInt(h.slice(i, i + 2), 16));

// The picture k times as big with every colour's outline drawn smooth: each pixel takes the
// colour that is most of a soft spot round it, at twice the size, then halved.
function redraw(src, k) {
	const w = src.w * k, h = src.h * k, W = w * 2, big = new Int32Array(W * h * 2), px = Buffer.alloc(w * h * 4);
	const at = (x, y) => { x = clamp(x, 0, src.w - 1); y = clamp(y, 0, src.h - 1); return src.px.readUInt32LE((y * src.w + x) * 4); };
	for (let y = 0; y < h * 2; y++) for (let x = 0; x < W; x++) {
		const sx = (x + 0.5) / (2 * k) - 0.5, sy = (y + 0.5) / (2 * k) - 0.5, cx = Math.round(sx), cy = Math.round(sy), here = at(cx, cy);
		let same = true; for (let j = -2; j <= 2 && same; j++) for (let i = -2; i <= 2; i++) if (at(cx + i, cy + j) !== here) { same = false; break; }
		if (same) { big[y * W + x] = here | 0; continue; }
		// A wide spot rounds off the steps, but would swallow lines one pixel thin.
		let thin = false; for (let j = -1; j <= 1; j++) for (let i = -1; i <= 1; i++) { const q = at(cx + i, cy + j); if ((at(cx + i - 1, cy + j) !== q && at(cx + i + 1, cy + j) !== q) || (at(cx + i, cy + j - 1) !== q && at(cx + i, cy + j + 1) !== q)) thin = true; }
		const c = [], v = [], reach = thin ? 1 : 3;
		for (let j = -reach; j <= reach; j++) for (let i = -reach; i <= reach; i++) {
			const q = at(cx + i, cy + j), g = Math.exp(-((cx + i - sx) ** 2 + (cy + j - sy) ** 2) / (thin ? 0.62 : 2.6)), n = c.indexOf(q);
			if (n < 0) { c.push(q); v.push(g); } else v[n] += g;
		}
		big[y * W + x] = c[v.indexOf(Math.max(...v))] | 0;
	}
	for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) for (let c = 0; c < 4; c++) {
		let s = 0; for (const o of [0, 1, W, W + 1]) s += (big[y * 2 * W + x * 2 + o] >>> (c * 8)) & 255;
		px[(y * w + x) * 4 + c] = (s + 2) >> 2;
	}
	return { w, h, px };
}

// The number on its white disc, drawn afresh where the old one was: roof, left side, right side.
function roundels(img, src, text) {
	const k = img.w / src.w, line = strokesOf(text), long = text.length * pitch - 1.4;
	for (const [place, x0, x1, y0, y1] of [["top", 130, 200, 64, 128], ["left", 80, 140, 150, 192], ["right", 80, 140, 214, 256]]) {
		let a = 999, b = 999, c = -1, d = -1;
		for (let y = y0; y < y1; y++) for (let x = x0; x < x1; x++) { const i = (y * src.w + x) * 4; if (src.px[i] === 245 && src.px[i + 1] === 245 && src.px[i + 2] === 240) { a = Math.min(a, x); b = Math.min(b, y); c = Math.max(c, x); d = Math.max(d, y); } }
		if (c < 0) continue;
		const cx = (a + c + 1) / 2 * k, cy = (b + d + 1) / 2 * k, rx = ((c - a + 1) / 2 + 1.3) * k, ry = ((d - b + 1) / 2 + 1.3) * k, soft = 1 / Math.min(rx, ry);
		for (let y = Math.floor(cy - ry - 2); y <= cy + ry + 2; y++) for (let x = Math.floor(cx - rx - 2); x <= cx + rx + 2; x++) {
			const u = (x + 0.5 - cx) / rx, v = (y + 0.5 - cy) / ry, r = Math.hypot(u, v), i = (y * img.w + x) * 4; if (r > 1 + soft) continue;
			const [lx, ly] = place === "top" ? [v, u] : [place === "left" ? -u : u, -v], unitsWide = Math.max(long * 1.6, 15);   // the disc's width in letter units
			const ink = step(1.02, 0.62, inkAt(line, lx * unitsWide / 2 + long / 2, ly * 6.6 + 3)), ring = step(0.9 - soft, 0.9 + soft, r), on = step(1 + soft, 1 - soft, r);
			for (let q = 0; q < 3; q++) img.px[i + q] = mix(img.px[i + q], mix([246, 246, 241][q], [22, 22, 26][q], Math.max(ink, ring)), on);
		}
	}
}

// What rays meet: boxes in boxes of triangles.
function tracer(tris) {
	const box = list => { const b = [9, 9, 9, -9, -9, -9]; for (const t of list) for (const v of t) for (let a = 0; a < 3; a++) { b[a] = Math.min(b[a], v[a]); b[a + 3] = Math.max(b[a + 3], v[a]); } return b; };
	const build = list => {
		const b = box(list); if (list.length <= 6) return { b, list: list.map(t => ({ p: t[0], e: sub(t[1], t[0]), f: sub(t[2], t[0]) })) };
		const a = [0, 1, 2].reduce((m, i) => b[i + 3] - b[i] > b[m + 3] - b[m] ? i : m, 0); list.sort((s, t) => s[0][a] + s[1][a] + s[2][a] - t[0][a] - t[1][a] - t[2][a]);
		return { b, l: build(list.slice(0, list.length >> 1)), r: build(list.slice(list.length >> 1)) };
	};
	const top = build(tris.map(t => t.map(v => v.slice(0, 3))));
	return (o, d, far) => {   // distance to what is nearest, or far
		const stack = [top], inv = d.map(x => 1 / (x || 1e-9));
		while (stack.length) {
			const n = stack.pop(); let near = 1e-3, end = far;
			for (let a = 0; a < 3; a++) { const s = (n.b[a] - o[a]) * inv[a], t = (n.b[a + 3] - o[a]) * inv[a]; near = Math.max(near, Math.min(s, t)); end = Math.min(end, Math.max(s, t)); }
			if (near > end) continue;
			if (!n.list) { stack.push(n.l, n.r); continue; }
			for (const { p, e, f } of n.list) {
				const h = cross(d, f), det = dot(e, h); if (Math.abs(det) < 1e-9) continue;
				const s = sub(o, p), u = dot(s, h) / det; if (u < 0 || u > 1) continue;
				const q = cross(s, e), v = dot(d, q) / det; if (v < 0 || u + v > 1) continue;
				const t = dot(f, q) / det; if (t > 2e-3 && t < far) far = t;
			}
		}
		return far;
	};
}
// Calls put(pixel, bary) for each pixel a triangle covers in an n x n picture, and half a pixel round it.
function cover(t, n, put) {
	const q = t.map(v => [v[6] * n, v[7] * n]), area = (q[1][0] - q[0][0]) * (q[2][1] - q[0][1]) - (q[2][0] - q[0][0]) * (q[1][1] - q[0][1]); if (Math.abs(area) < 1e-3) return;
	const range = a => [clamp(Math.floor(Math.min(...q.map(p => p[a])) - 1), 0, n - 1), clamp(Math.ceil(Math.max(...q.map(p => p[a])) + 1), 0, n - 1)], [x0, x1] = range(0), [y0, y1] = range(1);
	const slack = [0, 1, 2].map(k => { const a = q[(k + 1) % 3], b = q[(k + 2) % 3]; return -0.75 * Math.hypot(b[0] - a[0], b[1] - a[1]) / Math.abs(area); });
	for (let y = y0; y <= y1; y++) for (let x = x0; x <= x1; x++) {
		const w = [0, 1, 2].map(k => { const a = q[(k + 1) % 3], b = q[(k + 2) % 3]; return ((b[0] - a[0]) * (y + 0.5 - a[1]) - (b[1] - a[1]) * (x + 0.5 - a[0])) / area; });
		if (w.every((v, k) => v >= slack[k])) put(y * n + x, w);
	}
}
const between = (t, w, a) => [0, 1, 2].map(k => t[0][a + k] * w[0] + t[1][a + k] * w[1] + t[2][a + k] * w[2]);

function livery(car, m, data, src) {
	const N = 1024, S = 256, img = redraw(src, 4), px = img.px; if (numbers[car]) roundels(img, src, numbers[car]);
	const isGlass = p => m.materials[p.material].alphaMode === "BLEND", painted = m.parts.filter(p => m.materials[p.material].pbrMetallicRoughness.baseColorTexture && m.materials[p.material].name !== "Plate");
	// How open to the sky each spot is.
	const seen = tracer(m.parts.filter(p => !isGlass(p)).flatMap(p => p.tris)), shade = new Float32Array(S * S).fill(-1), rays = 40, inside = new Uint8Array(S * S);
	for (const p of painted) for (const t of p.tris) cover(t, S, (i, w) => {
		// Of panels over one another the most open is the one in sight; a pixel only touched at its edge gives way.
		const within = w.every(v => v >= 0) ? 1 : 0; if (within < inside[i]) return;
		let q = w.map(v => Math.max(v, 0)); const total = q[0] + q[1] + q[2]; q = q.map(v => v / total * 0.92 + 0.08 / 3);
		const at = between(t, q, 0), n = unit(between(t, q, 3)), side = unit(cross(n, Math.abs(n[1]) < 0.9 ? [0, 1, 0] : [1, 0, 0])), up = cross(n, side), from = at.map((x, a) => x + n[a] * 4e-3);
		let open = 0;
		for (let r = 0; r < rays; r++) {
			const z = (r + 0.5) / rays, s = Math.sqrt(z), a = r * 2.39996 + hash(i, 1, 9) * 6.2832, c = Math.sqrt(1 - z);
			const d = [0, 1, 2].map(k => side[k] * s * Math.cos(a) + up[k] * s * Math.sin(a) + n[k] * c); open += seen(from, d, 0.45) / 0.45;
		}
		shade[i] = within > inside[i] ? open / rays : Math.max(shade[i], open / rays); inside[i] = within;
	});
	for (let pass = 0; pass < 3; pass++) { const was = shade.slice(); for (let i = 0; i < S * S; i++) if (was[i] < 0) { let s = 0, n = 0; for (const o of [-1, 1, -S, S]) if (was[i + o] >= 0) { s += was[i + o]; n++; } if (n) shade[i] = s / n; } }
	const open = (x, y) => { const u = clamp(x / 4 - 0.375, 0, S - 1.001), v = clamp(y / 4 - 0.375, 0, S - 1.001), a = Math.floor(u), b = Math.floor(v), g = (i, j) => { const q = shade[(b + j) * S + a + i]; return q < 0 ? 1 : q; }; return mix(mix(g(0, 0), g(1, 0), u - a), mix(g(0, 1), g(1, 1), u - a), v - b); };

	// Where on the car each pixel is.
	const where = new Array(N * N);
	for (const p of painted) { const kind = m.materials[p.material].name; for (const t of p.tris) cover(t, N, (i, w) => { if (where[i] && w.some(v => v < 0)) return; where[i] = { p: between(t, w, 0), n: unit(between(t, w, 3)), kind }; }); }
	const get = i => [px[i * 4], px[i * 4 + 1], px[i * 4 + 2]], set = (i, c) => { for (let k = 0; k < 3; k++) px[i * 4 + k] = clamp(c[k], 0, 255); }, light = c => 0.3 * c[0] + 0.59 * c[1] + 0.11 * c[2];

	// Lettering on plain paint, both sides alike: where along the car, height off the ground, size, word.
	const nth = Object.keys(wheels).indexOf(car), word = k => names[(nth * 3 + k) % names.length], y0 = data.belt;
	const jobs = [[data.frontAxleZ, y0 - 0.14, 0.055, word(0)], [data.rearAxleZ, y0 - 0.1, 0.075, word(1)], [data.rearAxleZ, y0 - 0.2, 0.04, word(2)], [0.1, y0 - 0.1, 0.055, word(4)]];
	for (const sign of [1, -1]) {
		const chart = []; for (let i = 0; i < N * N; i++) if (i >= N * N / 2 && where[i] && where[i].kind === "Body" && where[i].p[0] * sign > 0) chart.push(i);
		if (!chart.length) continue;
		// Pixels per metre, from two far apart. Forward is to the left.
		const row = chart.reduce((a, b) => where[b].p[2] > where[a].p[2] ? b : a), end = chart.reduce((a, b) => where[b].p[2] < where[a].p[2] ? b : a), low = chart.reduce((a, b) => where[b].p[1] < where[a].p[1] ? b : a), high = chart.reduce((a, b) => where[b].p[1] > where[a].p[1] ? b : a);
		const kx = ((end % N) - (row % N)) / (where[row].p[2] - where[end].p[2]), ky = (Math.floor(low / N) - Math.floor(high / N)) / (where[high].p[1] - where[low].p[1]);
		const X = z => row % N + (where[row].p[2] - z) * kx, Y = y => Math.floor(high / N) + (where[high].p[1] - y) * ky;
		for (const [z, y, size, w] of jobs) {
			const wide = (w.length * pitch - 1.4) / 6 * size * kx, tall = size * ky, line = strokesOf(w); let best = null;
			for (let dy = -0.16; dy <= 0.1; dy += 0.01) for (let dz = -0.5; dz <= 0.5; dz += 0.02) {
				const cx = Math.round(X(z + dz)), cy = Math.round(Y(y + dy)), cost = Math.abs(dy) * 1.5 + Math.abs(dz); if ((best && best.cost <= cost) || y + dy + size / 2 > data.belt - (car === "mito" ? 0.115 : 0.055)) continue;
				let ok = true, c0 = null;
				for (let v = -tall * 0.95; v <= tall * 0.95 && ok; v += 3) for (let u = -wide / 2 - 9; u <= wide / 2 + 9; u += 3) {
					const i = Math.round(cy + v) * N + Math.round(cx + u), q = where[i]; if (!q || q.kind !== "Body" || Math.abs(q.n[0]) < 0.72) { ok = false; break; }
					const c = get(i); c0 ||= c; if (Math.abs(c[0] - c0[0]) + Math.abs(c[1] - c0[1]) + Math.abs(c[2] - c0[2]) > 12) { ok = false; break; }
				}
				if (ok) best = { cost, cx, cy, ink: light(c0) > 120 ? [26, 28, 40] : [244, 243, 236] };
			}
			if (!best) continue;
			for (let v = -Math.ceil(tall); v <= tall; v++) for (let u = -Math.ceil(wide / 2 + 6); u <= wide / 2 + 6; u++) {
				const i = (best.cy + v) * N + best.cx + u, s = (-v / tall + 0.5) * 6; let lx = (sign * u / wide + 0.5) * (w.length * pitch - 1.4) - (s - 3) * 0.16;
				const k = step(0.72 + 3 / tall, 0.72 - 3 / tall, inkAt(line, lx, s)); if (k > 0) set(i, get(i).map((c, q) => mix(c, best.ink[q], k)));
			}
		}
	}

	// Shut lines of the bonnet, its two pins, and then everything the light and the road do.
	const nose = where.reduce((a, q) => q ? Math.max(a, q.p[2]) : a, 0), lineAt = d => step(0.0052, 0.0022, Math.abs(d)), half = data.width / 2 * 0.66, z0 = data.cabFront + 0.14, z1 = nose - 0.36;
	for (let i = 0; i < N * N; i++) {
		const q = where[i]; if (!q) continue;
		let c = get(i); const [x, y, z] = q.p, u = i % N, v = Math.floor(i / N), grain = hash(u, v, 21);
		if (q.kind === "Headlights") {
			if (light(c) > 150) { const rib = 0.5 + 0.5 * Math.cos(x * 2 * Math.PI / 0.019); c = c.map(a => a * (0.8 + 0.2 * rib)); }
		}
		else if (q.kind === "Taillights") { if (light(c) > 35) c = c.map(a => a * (0.8 + 0.28 * Math.abs(Math.sin(x * Math.PI / 0.013) * Math.sin(y * Math.PI / 0.013)))); }
		else {
			const lit = light(c);
			if (v < N / 4 && lit < 62 && Math.max(...c) - Math.min(...c) < 14 && q.n[2] > 0.3 && y > data.wheelRadius * 1.25 && y < data.belt) c = c.map(a => a * (0.55 + 0.75 * step(0.3, 0.75, Math.abs((y / 0.017) % 1 - 0.5) * 2)));   // grille
			if (q.n[1] > 0.6 && z < z1 + 0.02 && z > z0 - 0.02 && y < data.belt + 0.25) {
				const across = Math.abs(x), inside = across < half + 0.006 && z > z0 - 0.006 && z < z1 + 0.006;
				let line = inside ? Math.max(lineAt(across - half), lineAt(z - z0), lineAt(z - z1)) : 0;
				const pin = Math.hypot(across - half * 0.72, z - z1 + 0.09);
				if (pin < 0.017) c = pin < 0.006 ? [60, 60, 64] : pin < 0.0145 ? [196, 198, 202] : [40, 40, 44];
				c = c.map(a => a * (1 - 0.68 * line));
			}
		}
		// Shade, then dust thrown up by the wheels: thick at the sills, in splashes behind each one.
		const shut = (1 - open(u, v)) * (q.kind === "Body" ? 1 : 0.35); c = c.map((a, k) => a * (1 - Math.min(0.72, shut * [0.92, 0.9, 0.84][k])));
		const floor = y - data.wheelRadius * 0.62, behind = a => step(0.75, 0.1, a - z) * step(-0.15, 0.12, a - z), spray = Math.max(behind(data.frontAxleZ - data.wheelRadius), behind(data.rearAxleZ - data.wheelRadius));
		const reach = 0.2 + 0.3 * spray + 0.24 * (z < -nose * 0.86 ? 1 : 0), n = fbm(z * 5 + 40, y * 9 + x * 5 + 40, 31);
		let dust = 0.62 * step(reach, 0, floor + 0.2 * (n - 0.5)) + 0.1 * step(0.45, 0.8, fbm(z * 3 + 9, y * 3 + x * 3 + 9, 35)) * (q.n[1] > 0.6 ? 1 : 0.6);
		// Specks, thinning out upwards.
		const gu = Math.floor(u / 7), gv = Math.floor(v / 7), some = hash(gu, gv, 40), size = 0.7 + 1.5 * hash(gu, gv, 41) ** 3;
		if (some < 0.3 * step(reach * 1.6, 0, floor) * (0.4 + spray)) dust = Math.max(dust, 0.6 * step(size, size - 1, Math.hypot(u % 7 - 2 - 3 * hash(gu, gv, 42), v % 7 - 2 - 3 * hash(gu, gv, 43))));
		if (q.kind !== "Body") dust *= 0.4;
		dust *= 0.85 + 0.3 * grain;
		set(i, c.map((a, k) => mix(a, [146, 122, 96][k] * (0.75 + 0.5 * n), clamp(dust))));
	}
	// Past the edges, so nothing bleeds in from outside when it is seen small.
	const known = Uint8Array.from(where, q => q ? 1 : 0);
	for (let pass = 0; pass < 10; pass++) { const add = []; for (let i = N; i < N * N - N; i++) if (!known[i]) for (const o of [-1, 1, -N, N]) if (known[i + o]) { add.push([i, i + o]); break; } for (const [i, o] of add) { px.copy(px, i * 4, o * 4, o * 4 + 4); known[i] = 1; } }
	return img;
}

// A left wheel (its face towards +x) with its picture: the face, half the picture; the tread, a quarter; brake disc.
function wheel(car, data) {
	const [style, count, paint, hub] = wheels[car], R = data.wheelRadius, H = data.wheelWidth / 2, W = 512, h = 256, px = Buffer.alloc(W * h * 4, 255), rim = 0.69, turn = 2 * Math.PI;
	const col = colour(paint), hubC = colour(hub), road = car === "mito", put = (x, y, c, k = 1) => { for (let a = 0; a < 3; a++) px[(y * W + x) * 4 + a] = clamp(c[a] * k, 0, 255); };
	const word = strokesOf("RALLY"), around = 5 * pitch - 1.4;
	for (let y = 0; y < h; y++) for (let x = 0; x < 256; x++) {
		const u = (x - 127.5) / 124, v = (127.5 - y) / 124, r = Math.hypot(u, v), a = Math.atan2(v, u), g = 0.94 + 0.12 * hash(x, y, 61);
		if (r > rim) {
			// Sidewall: rubber, dusty towards the tread, with raised rings and lettering.
			let k = 1; for (const s of [0.735, 0.935]) k += 0.5 * step(0.008, 0.003, Math.abs(r - s));
			const dust = 0.45 * step(0.86, 1, r + 0.05 * (noise(u * 9 + 20, v * 9 + 20, 62) - 0.5)); let c = [34, 34, 36].map((q, i) => mix(q * k, [128, 108, 86][i], dust));
			for (const m of [0.25, 0.75]) { const t = ((m * turn - a) % turn + turn * 1.5) % turn - turn / 2, ink = inkAt(word, t * 0.83 / 0.105 * 6 + around / 2, (r - 0.775) / 0.105 * 6); c = c.map(q => mix(q, 205, 0.85 * step(0.95, 0.5, ink))); }
			put(x, y, c, g); continue;
		}
		let k = 0.9 + 0.12 * (r / rim), c = col;
		if (r > rim - 0.045) k = 1.12;
		else if (style === "holes") {
			const s = turn / count, t = ((a % s) + s) % s - s / 2, d = Math.hypot(r * Math.cos(t) - 0.47, r * Math.sin(t)), size = road ? 0.05 : 0.085;
			if (d < size) { c = [16, 16, 18]; k = 1; } else if (d < size + 0.022) k = 0.72; else if (Math.abs(r - 0.34) < 0.012) k = 0.75;
		}
		const five = turn / 5, t = ((a % five) + five) % five - five / 2, nut = Math.hypot(r * Math.cos(t) - 0.165, r * Math.sin(t));
		if (r < 0.225) { k = 0.82; c = col; if (nut < 0.026) { c = [170, 170, 176]; k = 1; } else if (nut < 0.038) k = 0.45; }
		if (r < 0.105) { c = hubC; k = r > 0.09 ? 0.6 : 1.05; }
		const dust = 0.34 * step(0.35, 0.8, noise(u * 6 + 9, v * 6 + 9, 64)) * step(0.1, 0.6, r); put(x, y, c.map((q, i) => mix(q * k, [140, 118, 92][i], dust)), g);
	}
	// Tread, going round up the picture, five repeats to a turn: blocks for loose roads, ribs for the old one.
	for (let y = 0; y < h; y++) for (let x = 256; x < 384; x++) {
		const u = (x - 256) / 128, v = y / h, side = Math.abs(u - 0.5) * 2, g = 0.9 + 0.2 * hash(x, y, 66); let low;
		if (road) low = [0.22, 0.5, 0.78].some(s => Math.abs(u - s + 0.012 * Math.sin(v * turn * 6)) < 0.035) || (side > 0.8 && (v * 12) % 1 < 0.2);
		else { const row = side < 0.3 ? 0 : side < 0.66 ? 1 : 2, f = (v * 4 + (row === 1 ? 0.5 : 0) + (row === 2 ? 0.2 : 0) + (u - 0.5) * (row ? 0.5 : 0) + 4) % 1; low = f < 0.24 || Math.abs(side - 0.3) < 0.06 || Math.abs(side - 0.66) < 0.06; }
		const dirt = low ? 0.55 : 0.22; put(x, y, [38, 38, 40].map((q, i) => mix(low ? q * 0.45 : q * 1.25, [126, 106, 82][i], dirt)), g);
	}
	for (let y = 0; y < h; y++) for (let x = 384; x < W; x++) {
		if (y >= 128) { put(x, y, y < 192 ? col : [24, 24, 26], y < 192 ? 0.72 : 1); continue; }
		const r = Math.hypot(x - 447.5, y - 63.5) / 62; put(x, y, r > 0.97 ? [20, 20, 22] : r > 0.5 ? [138, 138, 142] : [52, 52, 56], (0.9 + 0.1 * Math.sin(r * 160)) * (r > 0.5 && (Math.atan2(y - 63.5, x - 447.5) * 18 / turn + 18 + r * 3) % 1 < 0.12 ? 0.6 : 1));
	}

	const tris = [], faceUv = (y, z) => [(-z / R * 124 + 128) / W, (128 - y / R * 124) / h], spokeUv = [416 / W, 160 / h], darkUv = [416 / W, 224 / h], sides = 22;
	const add = (a, b, c, d) => { for (const t of d ? [[a, b, c], [a, c, d]] : [[a, b, c]]) { const n = cross(sub(t[1], t[0]), sub(t[2], t[0])), f = [0, 1, 2].map(k => t[0][3 + k] + t[1][3 + k] + t[2][3 + k]); tris.push(dot(n, f) < 0 ? [t[0], t[2], t[1]] : t); } };
	const point = (x, r, a, nx, nr, uv) => { const y = Math.cos(a) * r, z = Math.sin(a) * r, n = unit([nx, Math.cos(a) * nr, Math.sin(a) * nr]); return [x, y, z, ...n, ...(typeof uv === "function" ? uv(y, z) : uv)]; };
	// A band from ring a to ring b: [x, radius, normal along x, normal outwards, uv or how far across the tread].
	const band = (a, b, tread) => { for (let i = 0; i < sides; i++) { const p = i / sides * turn, q = (i + 1) / sides * turn, at = (k, t, s) => point(k[0] * H, k[1] * R, t, k[2], k[3], tread ? [(258 + 124 * k[4]) / W, s / sides * 5] : k[4]); add(at(a, p, i), at(b, p, i), at(b, q, i + 1), at(a, q, i + 1)); } };
	band([0.86, rim + 0.005, 1, -0.5, faceUv], [1, 0.82, 1, 0.1, faceUv]); band([1, 0.82, 1, 0.1, faceUv], [0.9, 0.955, 0.75, 0.65, faceUv]);
	band([0.9, 0.955, 0.75, 0.65, 0], [0.68, 1, 0.12, 1, 0.13], true); band([0.68, 1, 0.12, 1, 0.13], [-0.68, 1, -0.12, 1, 0.87], true); band([-0.68, 1, -0.12, 1, 0.87], [-0.92, 0.94, -0.75, 0.65, 1], true);
	band([-0.92, 0.94, -1, 0.2, darkUv], [-0.86, 0.6, -1, 0, darkUv]);
	band([0.86, rim + 0.005, 1, 0, faceUv], [0.8, rim - 0.05, 0.6, -0.8, faceUv]); band([0.8, rim - 0.05, 0, -1, spokeUv], [style === "holes" ? 0.36 : -0.1, rim - 0.08, 0, -1, spokeUv]);
	const disc = (x, r, nx, uv) => { for (let i = 0; i < sides; i += 2) add(point(x * H, 0, 0, 1, 0, uv), point(x * H, r * R, i / sides * turn, 1, nx, uv), point(x * H, r * R, (i + 2) / sides * turn, 1, nx, uv)); };
	const ringOf = (a, b) => band(a, b);
	if (style === "holes") { ringOf([0.36, rim - 0.07, 1, 0.3, faceUv], [0.5, 0.36, 1, 0.3, faceUv]); ringOf([0.5, 0.36, 1, 0.2, faceUv], [0.42, 0.2, 1, -0.2, faceUv]); disc(0.42, 0.21, 0, faceUv); }
	else {
		disc(-0.12, rim - 0.07, 0, (y, z) => [(448 + z / R / 0.62 * 60) / W, (64 + y / R / 0.62 * 60) / h]);
		const w1 = Math.min(0.17, 0.5 / count * 1.15), w0 = w1 * 0.72;
		for (let i = 0; i < count; i++) {
			const a = (i + 0.5) / count * turn, ca = Math.cos(a), sa = Math.sin(a), at = (x, r, s, n, uv) => { const y = (ca * r - sa * s) * R, z = (sa * r + ca * s) * R; return [x * H, y, z, ...unit([n[0], -sa * n[1], ca * n[1]]), ...(uv || faceUv(y, z))]; };
			const o = [0.42, 0.16], e = [0.6, rim - 0.045];
			add(at(o[0], o[1], -w0, [1, -0.25]), at(e[0], e[1], -w1, [1, -0.25]), at(e[0], e[1], w1, [1, 0.25]), at(o[0], o[1], w0, [1, 0.25]));
			for (const s of [-1, 1]) add(at(o[0], o[1], s * w0, [0.1, s], spokeUv), at(e[0], e[1], s * w1, [0.1, s], spokeUv), at(0.05, e[1], s * w1 * 0.8, [0.1, s], darkUv), at(0.05, o[1], s * w0 * 0.8, [0.1, s], darkUv));
		}
		band([0.05, 0.225, 0, 1, spokeUv], [0.44, 0.215, 0.2, 1, spokeUv]); disc(0.44, 0.22, 0.15, faceUv);
	}
	// Hub cap.
	for (let i = 0; i < 10; i++) { const p = i / 10 * turn, q = (i + 1) / 10 * turn, x0 = style === "holes" ? 0.42 : 0.44; add(point(x0 * H, 0.105 * R, p, 0.3, 1, faceUv), point((x0 + 0.2) * H, 0.075 * R, p, 0.8, 0.6, faceUv), point((x0 + 0.2) * H, 0.075 * R, q, 0.8, 0.6, faceUv), point(x0 * H, 0.105 * R, q, 0.3, 1, faceUv));
		add(point((x0 + 0.2) * H, 0, 0, 1, 0, faceUv), point((x0 + 0.2) * H, 0.075 * R, p, 1, 0.2, faceUv), point((x0 + 0.2) * H, 0.075 * R, q, 1, 0.2, faceUv)); }
	return { materials: [{ name: "Wheel", pbrMetallicRoughness: { metallicFactor: 0, baseColorTexture: { index: 0 } } }], images: [writePng({ w: W, h, px })], textures: [{ source: 0, sampler: 0 }], parts: [{ material: 0, tris }] };
}

function polishCars(only) {
	const dir = path.join(models, "cars"); fs.mkdirSync(sources, { recursive: true });
	for (const car of Object.keys(wheels)) {
		if (only && car !== only) continue;
		const data = JSON.parse(fs.readFileSync(path.join(dir, car + ".json"))), body = load(path.join(dir, car + "_body.glb")), lower = load(path.join(dir, car + "_lower.glb"));
		// The livery is the picture on the body panels; the mini's number plate has its own.
		const pictureOf = (m, name) => { const mat = m.materials.find(x => x.name === name); return mat ? m.textures[mat.pbrMetallicRoughness.baseColorTexture.index].source : -1; };
		for (const [name, suffix] of [["Body", ""], ["Plate", "_plate"]]) {
			const from = pictureOf(body, name), keep = path.join(sources, car + suffix + ".png"); if (from < 0) continue;
			if (!fs.existsSync(keep)) { if (body.images[from].readUInt32BE(16) > 256) throw new Error(car + ": no source picture"); fs.writeFileSync(keep, body.images[from]); }
			const src = readPng(fs.readFileSync(keep)), out = writePng(name === "Body" ? livery(car, body, data, src) : redraw(src, 2));
			body.images[from] = out; const to = pictureOf(lower, name); if (to >= 0) lower.images[to] = out;
		}
		const w = wheel(car, data);
		save(path.join(dir, car + "_body.glb"), body); save(path.join(dir, car + "_lower.glb"), lower); save(path.join(dir, car + "_wheel.glb"), w);
		console.log(car, "wheel", w.parts[0].tris.length, "tris");
	}
}

// --- Trackside ---
function picture(w, h, f) { const px = Buffer.alloc(w * h * 4, 255); for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) { const c = f(x + 0.5, y + 0.5); for (let k = 0; k < 3; k++) px[(y * w + x) * 4 + k] = clamp(Array.isArray(c) ? c[k] : c, 0, 255); } return writePng({ w, h, px }); }
// Centred text `tall` pixels high: 1 on the ink, 0 off it.
function writing(text, cx, cy, tall, bold = 0.75, slant = 0.16) {
	const line = strokesOf(text.replace(/ /g, "")), gap = text.indexOf(" "), long = text.length * pitch - 1.4, k = 6 / tall;
	if (gap >= 0) for (let i = 0, n = 0; i < text.length; i++) if (text[i] !== " ") for (const p of strokesOf(text[i])) line[n++] = [p[0] + i * pitch, p[1], p[2] + i * pitch, p[3]];
	return (x, y) => { const v = (cy - y) * k + 3, u = (x - cx) * k + long / 2 - (v - 3) * slant; return v < -2 || v > 8 || u < -2 || u > long + 2 ? 0 : step(bold + k * 0.7, bold - k * 0.7, inkAt(line, u, v)); };
}
function polishTrackside() {
	const dir = path.join(models, "trackside"), N = 128, wrap = (x, y, n, s) => { const u = x / N * n, v = y / N * n, f = (a, b) => noise(a, b, s), t = u / n, q = v / n; return mix(mix(f(u + n, v + n), f(u, v + n), t), mix(f(u + n, v), f(u, v), t), q); };
	const scuffs = Float32Array.from({ length: N * N }, () => 0);
	for (let i = 0; i < 26; i++) { let x = hash(i, 0, 80) * N, y = hash(i, 1, 80) * N; const a = (hash(i, 2, 80) - 0.5) * 0.8, l = 8 + 40 * hash(i, 3, 80); for (let t = 0; t < l; t++) { scuffs[(Math.floor(y + N) % N) * N + Math.floor(x + N) % N] = Math.sin(Math.PI * t / l) * hash(i, 4, 80); x += Math.cos(a); y += Math.sin(a); } }
	const weather = picture(N, N, (x, y) => 246 - 46 * step(0.45, 0.85, 0.6 * wrap(x, y, 4, 81) + 0.4 * wrap(x, y, 11, 82)) - 60 * scuffs[Math.floor(y) * N + Math.floor(x)] - 10 * hash(Math.floor(x), Math.floor(y), 83));
	// A barrier: u along it, v down it. Grubby at the foot, tyre rubber on the slope.
	const barrier = text => { const ink = writing(text, 128, 33, 30); return picture(256, 128, (x, y) => {
		const n = fbm(x / 26, y / 26, 84), low = step(70, 128, y + 40 * (n - 0.5)), joint = Math.abs(x - 128) < 1.2 && y > 58 || x < 2 || x > 254 ? 0.6 : 1, rub = step(0.62, 0.8, noise(x / 40, y / 5, 86)) * step(50, 80, y);
		const base = (244 - 34 * n - 10 * hash(x | 0, y | 0, 85)) * joint * (1 - 0.35 * rub), k = [1, 0.9, 0.76].map((q, i) => mix(1, q * 0.62, low)); return k.map(q => mix(base * q, 34, 0.9 * ink(x, y) * (0.75 + 0.25 * n))); }); };
	// The poster: hills, a road to the sun, and what is on.
	const title = writing("RALLY", 150, 74, 62, 0.8), under = writing("KALLIO", 150, 148, 40, 0.8);
	const ridge = (x, a, b, c) => a + b * Math.sin(x / 47 + c) + b * 0.6 * Math.sin(x / 19 + c * 3), poster = picture(512, 256, (x, y) => {
		let c = [mix(250, 238, y / 256), mix(196, 120, y / 200), mix(96, 62, y / 200)]; const d = Math.hypot(x - 392, y - 112); if (d < 54) c = [255, 238, 196];
		if (y > ridge(x, 150, 11, 1)) c = [150, 70, 66]; if (y > ridge(x, 178, 9, 3)) c = [84, 44, 62]; if (y > ridge(x, 205, 6, 5)) c = [42, 30, 48];
		const t = (y - 128) / 128; if (t > 0.18 && Math.abs(x - 392 - 34 * Math.sin(t * 5) * (1 - t) - 12) < 4 + 78 * t * t) c = [226, 196, 150];
		c = c.map((q, i) => mix(q, [250, 246, 236][i], Math.max(title(x, y), 0))); c = c.map((q, i) => mix(q, [250, 246, 236][i], under(x, y)));
		if (x < 7 || x > 505 || y < 7 || y > 249) c = [250, 246, 236]; const n = fbm(x / 40, y / 40, 88); return c.map(q => q * (1.04 - 0.16 * n) - 5 * hash(x | 0, y | 0, 89)); });
	for (const file of fs.readdirSync(dir).filter(f => f.endsWith(".glb"))) {
		const m = load(path.join(dir, file)), wall = file.startsWith("barrier"), all = m.parts.flatMap(p => p.tris.flat()), size = a => Math.max(...all.map(v => v[a])), extra = [];
		// Pictures it came with stay (the poster's is replaced), and one is added for the plain parts.
		const own = m.materials.map(q => q.pbrMetallicRoughness.baseColorTexture && !q.plain && !(q.extras && q.extras.plain) ? m.images[m.textures[q.pbrMetallicRoughness.baseColorTexture.index].source] : null);
		m.images = []; m.textures = []; const use = b => { let i = m.images.indexOf(b); if (i < 0) { i = m.images.push(b) - 1; m.textures.push({ source: i, sampler: 0 }); } return { index: i }; };
		const plain = wall ? barrier(file.includes("red") ? "KALLIO" : "BRUME") : weather;
		m.materials.forEach((q, i) => { if (own[i]) q.pbrMetallicRoughness.baseColorTexture = use(q.name === "tankco" ? poster : own[i]); else { q.pbrMetallicRoughness.baseColorTexture = use(plain); q.extras = { plain: true }; } });
		for (const p of m.parts) if (!own[p.material]) for (const t of p.tris) {
			const n = unit(cross(sub(t[1], t[0]), sub(t[2], t[0]))), a = n.map(Math.abs);
			for (const v of t) [v[6], v[7]] = wall ? (a[0] > 0.7 ? [v[2] / 1.9 + 0.75, 1 - v[1] / size(1)] : [0.5 + (n[2] < 0 ? -1 : 1) * v[0] / (2 * size(0)), a[1] > 0.95 ? 0.02 : 1 - v[1] / size(1)])
				: a[1] > a[0] && a[1] > a[2] ? [v[0] / 1.6, v[2] / 1.6] : a[0] > a[2] ? [v[2] / 1.6, v[1] / 1.6] : [v[0] / 1.6, v[1] / 1.6];
		}
		save(path.join(dir, file), m);
	}
	console.log("trackside done");
}

if (process.argv[2] === "nature") polishNature();
else if (process.argv[2] === "trackside") polishTrackside();
else if (process.argv[2] === "cars") polishCars(process.argv[3]);
else { console.error("usage: node tools/polishmodels.js nature|trackside|cars [car]"); process.exit(1); }
