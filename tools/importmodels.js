// Makes the game's car, trackside, people and nature models from four CC0 packs:
//   cars:   "Rally Cars Low Poly 3D Models", Kayque Rotondo, https://github.com/kayquer/rally-cars-low-poly-3d-models
//   racing: "Racing Kit" 1.2, Kenney, https://opengameart.org/content/racing-kit
//   people: "Animated Characters Pack", Quaternius, https://opengameart.org/content/animated-characters-pack
//   nature: "Ultimate Nature Pack", Quaternius, https://quaternius.itch.io/150-lowpoly-nature-models
//
//   node tools/importmodels.js cars   <folder with the pack's .glb files>
//   node tools/importmodels.js racing "<Racing Kit>/Models/glTF format"
//   node tools/importmodels.js people "<Animated Characters Pack>/FBX"
//   node tools/importmodels.js nature "<Ultimate Nature Pack>/OBJ"
//
// Per game car it writes <car>_body.glb (doors and all, closed), <car>_lower.glb (what
// shows from inside: up to the window line, plus the bonnet), <car>_wheel.glb (a left
// one, centred) and <car>.json (measurements the game fits the car and cockpit with).
// Trackside pieces are scaled and stood on the origin. People are copied as they are.
// Trees and rocks lose most of their triangles, and get a _far version with hardly any
// and a _snow one.
const fs = require("fs"), path = require("path");

const cars = {
	kestrel: "rally_hatchback_quartzo", bianca: "rally_exotic_arpao", vespera: "rally_hatchback_pitoco",
	imperia: "rally_sedan_granito", quattra: "rally_hatchback_vespeiro", mito: "street_hatchback_bombom",
	vortex: "rally_hatchback_ametista", escala: "rally_coupe_facho", banshee: "rally_suv_sertao",
};
// Kenney piece, how much bigger (its units are 10 m), name in the game.
const trackside = [["overheadLights", 1, "gantry_start"], ["overhead", 1, "gantry_finish"], ["flagRed", 0.45, "flag"], ["flagCheckers", 0.45, "flag_finish"],
	["tent", 0.42, "tent"], ["billboardLow", 0.6, "billboard"], ["barrierRed", 0.75, "barrier_red"], ["barrierWhite", 0.75, "barrier_white"]];
const people = ["Casual_Male", "Casual_Female", "Casual2_Male", "Casual2_Female", "Casual3_Male", "Casual3_Female", "Casual_Bald", "Worker_Male", "Worker_Female"];

const what = process.argv[2], from = process.argv[3], to = path.join(__dirname, "..", "res", "models", what === "racing" ? "trackside" : what || "");
if (!["cars", "racing", "people", "nature"].includes(what) || !from) { console.error("usage: node tools/importmodels.js cars|racing|people|nature <pack folder>"); process.exit(1); }
const licence = (name, by, url) => fs.writeFileSync(path.join(to, "LICENSE.txt"), `"${name}" by ${by}\n${url}\nCC0 1.0 (public domain): https://creativecommons.org/publicdomain/zero/1.0/\nPrepared for the game by tools/importmodels.js.\n`);

function load(file) {
	if (file.endsWith(".gltf")) {
		// Its numbers and pictures are beside it: put them in one buffer, as in a .glb.
		const j = JSON.parse(fs.readFileSync(file)), beside = u => fs.readFileSync(path.join(path.dirname(file), decodeURIComponent(u)));
		let bin = beside(j.buffers[0].uri);
		for (const i of j.images || []) { const b = beside(i.uri); i.bufferView = j.bufferViews.push({ buffer: 0, byteOffset: bin.length, byteLength: b.length }) - 1; bin = Buffer.concat([bin, b]); }
		return { j, bin };
	}
	const b = fs.readFileSync(file), length = b.readUInt32LE(12);
	return { j: JSON.parse(b.toString("utf8", 20, 20 + length)), bin: b.subarray(28 + length) };
}
function numbers({ j, bin }, index) {
	const a = j.accessors[index], v = j.bufferViews[a.bufferView];
	const width = { SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4 }[a.type];
	const size = { 5121: 1, 5123: 2, 5125: 4, 5126: 4 }[a.componentType];
	const get = { 5121: "readUInt8", 5123: "readUInt16LE", 5125: "readUInt32LE", 5126: "readFloatLE" }[a.componentType];
	const start = (v.byteOffset || 0) + (a.byteOffset || 0), stride = v.byteStride || width * size, out = [];
	for (let i = 0; i < a.count; ++i) {
		const row = [];
		for (let k = 0; k < width; ++k) row.push(bin[get](start + i * stride + k * size));
		out.push(row);
	}
	return out;
}
// The triangles of the nodes `want` accepts, as { material, v: 3 x [x y z nx ny nz u v] }.
function triangles(model, want, centred) {
	const { j } = model, out = [], parent = {};
	j.nodes.forEach((n, i) => (n.children || []).forEach(c => parent[c] = i));
	j.nodes.forEach((n, i) => {
		if (n.mesh == null || !want(n.name)) return;
		const at = [0, 0, 0];
		if (!centred) for (let k = i; k != null; k = parent[k]) (j.nodes[k].translation || []).forEach((t, a) => at[a] += t);
		for (const p of j.meshes[n.mesh].primitives) {
			const pos = numbers(model, p.attributes.POSITION), nor = numbers(model, p.attributes.NORMAL);
			const uv = p.attributes.TEXCOORD_0 != null ? numbers(model, p.attributes.TEXCOORD_0) : null;
			const index = numbers(model, p.indices).map(r => r[0]);
			for (let t = 0; t < index.length; t += 3)
				out.push({ material: p.material, v: [0, 1, 2].map(k => { const q = index[t + k]; return [...pos[q].map((x, a) => x + at[a]), ...nor[q], ...(uv ? uv[q] : [0, 0])]; }) });
		}
	});
	return out;
}
const srgb = x => x <= 0.0031308 ? x * 12.92 : 1.055 * Math.pow(x, 1 / 2.4) - 0.055;

function write(file, model, tris, linear) {
	const { j, bin } = model, chunks = []; let size = 0;
	const out = { asset: { version: "2.0", generator: "2Fast2Rally importmodels.js" }, scene: 0, scenes: [{ nodes: [0] }], nodes: [{ mesh: 0 }],
		meshes: [{ primitives: [] }], materials: [], accessors: [], bufferViews: [], buffers: [] };
	const view = b => { chunks.push(b); out.bufferViews.push({ buffer: 0, byteOffset: size, byteLength: b.length }); size += b.length; const pad = -size & 3; if (pad) { chunks.push(Buffer.alloc(pad)); size += pad; } return out.bufferViews.length - 1; };
	const pictures = {};
	// Glass goes last, over what is behind it.
	const order = [...new Set(tris.map(t => t.material))].sort((a, b) => (j.materials[a].alphaMode === "BLEND") - (j.materials[b].alphaMode === "BLEND") || a - b);
	for (const m of order) {
		const seen = new Map(), verts = [], index = [];
		for (const t of tris) if (t.material === m) for (const v of t.v) {
			const key = v.map(x => x.toFixed(4)).join();
			if (!seen.has(key)) { seen.set(key, verts.length); verts.push(v); }
			index.push(seen.get(key));
		}
		const column = (a, n) => Buffer.from(new Float32Array(verts.flatMap(v => v.slice(a, a + n))).buffer);
		const accessor = (b, type, componentType, count, extra) => { out.accessors.push({ bufferView: view(b), type, componentType, count, ...extra }); return out.accessors.length - 1; };
		const lo = [0, 1, 2].map(a => Math.min(...verts.map(v => v[a]))), hi = [0, 1, 2].map(a => Math.max(...verts.map(v => v[a])));
		out.meshes[0].primitives.push({ material: out.materials.length, attributes: {
			POSITION: accessor(column(0, 3), "VEC3", 5126, verts.length, { min: lo, max: hi }), NORMAL: accessor(column(3, 3), "VEC3", 5126, verts.length), TEXCOORD_0: accessor(column(6, 2), "VEC2", 5126, verts.length) },
			indices: accessor(Buffer.from(new Uint16Array(index).buffer), "SCALAR", 5123, index.length) });
		const old = j.materials[m], made = { name: old.name, pbrMetallicRoughness: { metallicFactor: 0 } }, base = old.pbrMetallicRoughness;
		if (old.alphaMode) made.alphaMode = old.alphaMode;
		// The engine draws colours as they are written, so they are stored as seen (sRGB).
		// Kenney's already are.
		if (base.baseColorFactor) made.pbrMetallicRoughness.baseColorFactor = base.baseColorFactor.map((x, k) => k < 3 && linear ? srgb(x) : x);
		if (base.baseColorTexture) {
			const source = j.textures[base.baseColorTexture.index].source;
			if (pictures[source] == null) {
				const v = j.bufferViews[j.images[source].bufferView], start = v.byteOffset || 0;
				(out.images ||= []).push({ mimeType: "image/png", bufferView: view(Buffer.from(bin.subarray(start, start + v.byteLength))) });
				(out.samplers ||= [{ magFilter: 9729, minFilter: 9987 }]);
				(out.textures ||= []).push({ source: out.images.length - 1, sampler: 0 });
				pictures[source] = out.textures.length - 1;
			}
			made.pbrMetallicRoughness.baseColorTexture = { index: pictures[source] };
		}
		out.materials.push(made);
	}
	out.buffers.push({ byteLength: size });
	let text = Buffer.from(JSON.stringify(out)); text = Buffer.concat([text, Buffer.alloc(-text.length & 3, 32)]);
	const head = Buffer.alloc(20), mid = Buffer.alloc(8);
	head.write("glTF", 0); head.writeUInt32LE(2, 4); head.writeUInt32LE(28 + text.length + size, 8); head.writeUInt32LE(text.length, 12); head.write("JSON", 16);
	mid.writeUInt32LE(size, 0); mid.write("BIN\0", 4);
	fs.writeFileSync(file, Buffer.concat([head, text, mid, ...chunks]));
}

// What is left of a triangle below height y.
function below(t, y) {
	const poly = [];
	for (let i = 0; i < 3; ++i) {
		const a = t.v[i], b = t.v[(i + 1) % 3];
		if (a[1] <= y) poly.push(a);
		if ((a[1] <= y) !== (b[1] <= y)) { const k = (y - a[1]) / (b[1] - a[1]); poly.push(a.map((x, n) => x + (b[n] - x) * k)); }
	}
	const out = [];
	for (let i = 2; i < poly.length; ++i) out.push({ material: t.material, v: [poly[0], poly[i - 1], poly[i]] });
	return out;
}

fs.mkdirSync(to, { recursive: true });
if (what === "people") {
	for (const p of people) fs.copyFileSync(path.join(from, p + ".fbx"), path.join(to, p.toLowerCase() + ".fbx"));
	licence("Animated Characters Pack", "Quaternius", "https://opengameart.org/content/animated-characters-pack");
}
if (what === "racing") {
	for (const [name, scale, as] of trackside) {
		const model = load(path.join(from, name + ".gltf")), tris = triangles(model, () => true);
		const all = tris.flatMap(t => t.v), middle = [0, 1, 2].map(a => { const v = all.map(p => p[a]), lo = Math.min(...v), hi = Math.max(...v); return a === 1 ? lo : (lo + hi) / 2; });
		// Flags turn round their pole.
		if (name.startsWith("flag")) { const pole = all.filter(p => p[1] < middle[1] + 1); middle[0] = (Math.min(...pole.map(p => p[0])) + Math.max(...pole.map(p => p[0]))) / 2; }
		for (const t of tris) t.v = t.v.map(p => p.map((x, a) => a < 3 ? (x - middle[a]) * scale * 10 : x));
		write(path.join(to, as + ".glb"), model, tris, false);
		console.log(as, tris.length, "tris", [0, 1, 2].map(a => { const v = tris.flatMap(t => t.v.map(p => p[a])); return (Math.max(...v) - Math.min(...v)).toFixed(2); }).join(" x "));
	}
	licence("Racing Kit", "Kenney (www.kenney.nl)", "https://opengameart.org/content/racing-kit");
}
if (what === "cars") for (const [car, name] of Object.entries(cars)) {
	const model = load(path.join(from, name + ".glb")), { j } = model;
	const shell = triangles(model, n => !/^(Wheel_|Shadow|Interior)/.test(n)), inside = triangles(model, n => n === "Interior");
	const isGlass = t => j.materials[t.material].name === "Glass";
	const glass = shell.filter(isGlass), solid = shell.filter(t => !isGlass(t));

	// The windscreen and the rear window are the panes that face mostly along the car.
	const pane = way => glass.filter(t => t.v.every(v => v[5] * way > 0.3)).flatMap(t => t.v);
	const front = pane(1), rear = pane(-1), top = Math.max(...glass.flatMap(t => t.v.map(v => v[1])));
	const pick = (list, k, best) => list.reduce((a, b) => best(b[k], a[k]) ? b : a), more = (a, b) => a > b, less = (a, b) => a < b;
	const sides = glass.filter(t => t.v.every(v => Math.abs(v[3]) > 0.6)).flatMap(t => t.v);
	const node = n => j.nodes.find(x => x.name === n).translation;
	const wheel = triangles(model, n => n === "Wheel_FL", true), w = wheel.flatMap(t => t.v);
	const all = solid.flatMap(t => t.v), size = a => Math.max(...all.map(v => v[a])) - Math.min(...all.map(v => v[a]));
	const roof = Math.max(...inside.flatMap(t => t.v.map(v => v[1]))) + 0.05;
	const belt = Math.min(...sides.map(v => v[1])), cabFront = pick(front, 2, more)[2];
	const data = { length: size(2), width: 2 * Math.max(...triangles(model, n => /^Door_L_mesh/.test(n)).filter(t => j.materials[t.material].name === "Body").flatMap(t => t.v.map(v => v[0]))), height: size(1),
		wheelRadius: Math.max(...w.map(v => v[1])), wheelWidth: 2 * Math.max(...w.map(v => v[0])),
		trackHalf: node("Wheel_FL")[0], frontAxleZ: node("Wheel_FL")[2], rearAxleZ: node("Wheel_RL")[2],
		belt, roofY: Math.max(roof, top + 0.04), cabFront, cabBack: pick(rear, 2, less)[2], roofFront: pick(front, 1, more)[2], roofBack: pick(rear, 1, more)[2] };
	for (const k in data) data[k] = +data[k].toFixed(3);
	// Where its left lamps are, and the row of extra ones.
	for (const [key, material, way] of [["headlight", "Headlights", 1], ["taillight", "Taillights", -1], ["lamps", "Lamp", 1]]) {
		const v = solid.filter(t => j.materials[t.material].name === material).flatMap(t => t.v).filter(p => p[0] > (key === "lamps" ? -9 : 0.2) && p[2] * way > 0);
		if (v.length) data[key] = [0, 1, 2].map(a => +((Math.min(...v.map(p => p[a])) + Math.max(...v.map(p => p[a]))) / 2).toFixed(3));
	}
	data.number = !name.startsWith("street");   // painted on already
	data.source = name;

	write(path.join(to, car + "_body.glb"), model, [...shell, ...inside], true);
	write(path.join(to, car + "_lower.glb"), model, solid.flatMap(t => t.v.every(v => v[2] > cabFront - 0.02) ? [t] : below(t, belt + 0.02)), true);
	write(path.join(to, car + "_wheel.glb"), model, wheel, true);
	fs.writeFileSync(path.join(to, car + ".json"), JSON.stringify(data, null, 2) + "\n");
	console.log(car.padEnd(8), shell.length, "tris", JSON.stringify(data));
}
if (what === "cars") licence("Rally Cars Low Poly 3D Models", "Kayque Rotondo", "https://github.com/kayquer/rally-cars-low-poly-3d-models");

if (what === "nature") {
	// Name in the game: pack model, its snowy one, height in metres, how far it may reach
	// sideways, and triangles near and far (the trunk's come on top).
	const nature = {
		pine_a: ["PineTree_1", "PineTree_Snow_1", 12.5, 3.1, 360, 34], pine_b: ["PineTree_3", "PineTree_Snow_3", 13.5, 3.2, 400, 38],
		pine2_a: ["PineTree_2", "PineTree_Snow_2", 12, 2.6, 340, 34], pine2_b: ["PineTree_4", "PineTree_Snow_4", 11, 2.4, 340, 34],
		birch_a: ["BirchTree_2", "BirchTree_Snow_2", 11, 3.4, 200, 28], birch_b: ["BirchTree_3", "BirchTree_Snow_3", 11.5, 3.4, 240, 30],
		birch2_a: ["BirchTree_5", "BirchTree_Snow_5", 12, 3.2, 260, 32], birch2_b: ["BirchTree_1", "BirchTree_Snow_1", 10, 3.6, 260, 32],
		oak_a: ["CommonTree_3", "CommonTree_Snow_3", 9.5, 4.0, 300, 34], oak_b: ["CommonTree_5", "CommonTree_Snow_5", 9, 4.2, 260, 32],
		oak2_a: ["CommonTree_4", "CommonTree_Snow_4", 8.5, 3.8, 240, 30], oak2_b: ["CommonTree_2", "CommonTree_Snow_2", 9, 4.0, 300, 34],
		dead_a: ["CommonTree_Dead_2", "CommonTree_Dead_Snow_2", 8.5, 4.0, 0, 0], dead_b: ["CommonTree_Dead_5", "CommonTree_Dead_Snow_5", 8, 4.0, 0, 0],
		rock1: ["Rock_Moss_6", "Rock_Snow_6", 1.35, 1.1, 120, 20], rock2: ["Rock_5", "Rock_Snow_5", 1.25, 1.0, 120, 20],
		rock3: ["Rock_7", "Rock_Snow_7", 1.2, 1.0, 120, 20], rock4: ["Rock_Moss_4", "Rock_Snow_4", 1.4, 1.2, 130, 22],
		stump: ["TreeStump", "TreeStump_Snow", 0.65, 0.75, 160, 24], log: ["WoodLog", "WoodLog_Snow", 0.7, 1.35, 220, 28],
		bush_a: ["Bush_1", "Bush_Snow_1", 0.95, 0.8, 110, 16], bush_b: ["BushBerries_2", "Bush_Snow_2", 0.85, 0.7, 150, 16],
	};
	const sub = (a, b) => a.map((x, i) => x - b[i]), cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
	const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2], unit = a => { const l = Math.hypot(...a) || 1; return a.map(x => x / l); };

	// An .obj as { p: corners, f: [a, b, c, material] }, corners in the same place shared.
	function loadObj(file) {
		const raw = [], p = [], at = new Map(), f = [], colours = {}; let m = null;
		for (const line of fs.readFileSync(file.replace(/\.obj$/, ".mtl"), "utf8").split(/\r?\n/)) {
			const w = line.trim().split(/\s+/);
			if (w[0] === "newmtl") m = w[1].replace(/\.\d+$/, ""); else if (w[0] === "Kd") colours[m] = w.slice(1, 4).map(Number);
		}
		const corner = i => { const v = raw[i], key = v.map(x => x.toFixed(4)).join(); if (!at.has(key)) { at.set(key, p.length); p.push(v); } return at.get(key); };
		for (const line of fs.readFileSync(file, "utf8").split(/\r?\n/)) {
			const w = line.trim().split(/\s+/);
			if (w[0] === "v") raw.push(w.slice(1, 4).map(Number));
			else if (w[0] === "usemtl") m = w[1].replace(/\.\d+$/, "");
			else if (w[0] === "f") {
				const c = w.slice(1).map(x => corner(parseInt(x) - 1));
				for (let i = 2; i < c.length; ++i) if (c[0] !== c[i - 1] && c[i - 1] !== c[i] && c[i] !== c[0]) f.push([c[0], c[i - 1], c[i], m]);
			}
		}
		return { p, f, colours };
	}

	// Fewer triangles: again and again closes the edge that changes the shape least
	// (Garland and Heckbert's quadrics). Edges between two materials hold their line.
	function simplify(points, faces, wanted) {
		const p = points.map(v => v.slice()), q = p.map(() => new Float64Array(10)), uses = p.map(() => new Set());
		faces = faces.map(f => f.slice());
		const plane = (i, n, d, k) => { const a = [...n, d], Q = q[i]; let c = 0; for (let x = 0; x < 4; ++x) for (let y = x; y < 4; ++y) Q[c++] += a[x] * a[y] * k; };
		const error = (Q, v) => Q[0] * v[0] * v[0] + 2 * Q[1] * v[0] * v[1] + 2 * Q[2] * v[0] * v[2] + 2 * Q[3] * v[0] + Q[4] * v[1] * v[1] + 2 * Q[5] * v[1] * v[2] + 2 * Q[6] * v[1] + Q[7] * v[2] * v[2] + 2 * Q[8] * v[2] + Q[9];
		const normal = f => cross(sub(p[f[1]], p[f[0]]), sub(p[f[2]], p[f[0]]));
		const edges = new Map();
		faces.forEach((f, i) => {
			const n = normal(f), area = Math.hypot(...n), u = unit(n);
			for (let k = 0; k < 3; ++k) {
				uses[f[k]].add(i); plane(f[k], u, -dot(u, p[f[0]]), area);
				const a = f[k], b = f[(k + 1) % 3], key = Math.min(a, b) + "," + Math.max(a, b);
				if (!edges.has(key)) edges.set(key, []); edges.get(key).push(i);
			}
		});
		for (const [key, by] of edges) if (by.length !== 2 || faces[by[0]][3] !== faces[by[1]][3]) {
			const [a, b] = key.split(",").map(Number), e = sub(p[b], p[a]);
			for (const i of by) { const n = unit(cross(e, unit(normal(faces[i])))); for (const v of [a, b]) plane(v, n, -dot(n, p[a]), dot(e, e) * 2); }
		}
		const alive = faces.map(() => true); let left = faces.length;
		const cost = (a, b) => {
			const Q = q[a].map((x, i) => x + q[b][i]); let best = null;
			for (const v of [p[a], p[b], p[a].map((x, i) => (x + p[b][i]) / 2)]) { const e = error(Q, v); if (!best || e < best.e) best = { e, v }; }
			return { ...best, e: best.e + 1e-9 * dot(sub(p[a], p[b]), sub(p[a], p[b])) };
		};
		const turns = (a, b, v) => { for (const i of uses[a]) {
			const f = faces[i]; if (f[0] === b || f[1] === b || f[2] === b) continue;
			const n = normal(f), was = Math.hypot(...n); if (was < 1e-6) continue;   // a sliver faces nowhere
			const c = [0, 1, 2].map(k => f[k] === a ? v : p[f[k]]);
			if (dot(n, unit(cross(sub(c[1], c[0]), sub(c[2], c[0])))) < 0.1 * was) return true;
		} return false; };

		// The cheapest edge on top of a heap; entries from before a corner moved are skipped.
		const heap = [], stamp = p.map(() => 0);
		const push = e => { let i = heap.push(e) - 1; while (i) { const up = (i - 1) >> 1; if (heap[up].e <= e.e) break; heap[i] = heap[up]; i = up; } heap[i] = e; };
		const pop = () => { const top = heap[0], e = heap.pop(); if (heap.length) { let i = 0; for (;;) { let c = i * 2 + 1; if (c >= heap.length) break; if (c + 1 < heap.length && heap[c + 1].e < heap[c].e) ++c; if (heap[c].e >= e.e) break; heap[i] = heap[c]; i = c; } heap[i] = e; } return top; };
		const offer = (a, b, over) => push({ ...cost(a, b), a, b, sa: stamp[a], sb: stamp[b], over });
		const beside = a => { const s = new Set(); for (const i of uses[a]) for (let k = 0; k < 3; ++k) if (faces[i][k] !== a) s.add(faces[i][k]); return s; };
		for (const key of edges.keys()) offer(...key.split(",").map(Number));
		while (left > wanted && heap.length) {
			const { a, b, v, e, sa, sb, over } = pop();
			if (stamp[a] !== sa || stamp[b] !== sb) continue;
			// One that would fold the surface over waits until there is little else.
			if (!over && (turns(a, b, v) || turns(b, a, v))) { push({ a, b, v, e: e * 20 + 1e-3, sa, sb, over: true }); continue; }
			p[a] = v; for (let i = 0; i < 10; ++i) q[a][i] += q[b][i];
			for (const i of uses[b]) { const f = faces[i]; for (let k = 0; k < 3; ++k) if (f[k] === b) f[k] = a; uses[a].add(i); }
			uses[b].clear(); ++stamp[b]; ++stamp[a];
			for (const i of [...uses[a]]) { const f = faces[i]; if (f[0] === f[1] || f[1] === f[2] || f[2] === f[0]) { alive[i] = false; --left; for (const k of f.slice(0, 3)) uses[k].delete(i); } }
			for (const c of beside(a)) offer(a, c);
		}
		return { p, f: faces.filter((_, i) => alive[i]) };
	}

	const bark = new Set(["Wood", "White", "Black", "LightWood"]);
	for (const [as, names] of Object.entries(nature)) for (const snowy of [0, 1]) {
		const [, , height, reach, near, far] = names, o = loadObj(path.join(from, names[snowy] + ".obj"));
		// The snow and mushrooms come and go, so sizes are those of the plain model.
		const plain = loadObj(path.join(from, names[0] + ".obj")), lo = Math.max(0, Math.min(...plain.p.map(v => v[1]))), tall = Math.max(...plain.p.map(v => v[1])) - lo;
		const tree = height > 5, foot = tree ? plain.p.filter(v => v[1] < lo + tall * 0.06) : plain.p, mid = a => { const v = foot.map(p => p[a]); return (Math.min(...v) + Math.max(...v)) / 2; };
		const cx = mid(0), cz = mid(2), up = height / tall, wide = Math.max(...plain.p.map(v => Math.hypot(v[0] - cx, v[2] - cz)));
		const across = Math.min(up, reach / wide);
		const place = v => { const x = (v[0] - cx) * across, y = (v[1] - lo) * up, z = (v[2] - cz) * across; return as === "log" ? [z, y, -x] : [x, y, z]; };
		const p = o.p.map(place), isWood = f => tree && bark.has(f[3]);
		if (as.startsWith("pine")) {
			// Its trunk is stout: slimmer, round its own middle.
			const own = [...new Set(o.f.filter(isWood).flatMap(f => f.slice(0, 3)))], was = own.map(k => p[k]);
			for (const k of own) {
				const ring = was.filter(v => Math.abs(v[1] - p[k][1]) < height * 0.04), middle = a => (Math.min(...ring.map(v => v[a])) + Math.max(...ring.map(v => v[a]))) / 2;
				const x = middle(0), z = middle(2); p[k] = [x + (p[k][0] - x) * 0.55, p[k][1], z + (p[k][2] - z) * 0.55];
			}
			if (!snowy) console.log(as, "trunk", Math.max(...own.map(k => p[k]).filter(v => v[1] < 2).map(v => Math.hypot(v[0], v[2]))).toFixed(2));
		}
		const wood = o.f.filter(isWood), leaf = o.f.filter(f => !isWood(f)), dead = tree && !near;
		const out = [];
		for (const simple of [false, true]) {
			const parts = [];
			if (leaf.length && !dead) parts.push(simplify(p, leaf, simple ? far : near));
			if (dead) parts.push(simplify(p, o.f, simple ? 60 : 380));
			else if (wood.length && !simple) parts.push(simplify(p, wood, 110));
			else if (wood.length) {
				// From afar the trunk is a bent three-sided stick into the crown.
				const low = Math.min(...leaf.flatMap(f => f.slice(0, 3).map(k => p[k][1]))), crown = leaf.flatMap(f => f.slice(0, 3).map(k => p[k])).filter(v => v[1] > low + height * 0.05);
				const mean = v => [0, 1, 2].map(a => v.reduce((s, x) => s + x[a], 0) / v.length);
				const ring = y => { const v = wood.flatMap(f => f.slice(0, 3).map(k => p[k])).filter(v => Math.abs(v[1] - y) < height * 0.05); return v.length ? [mean(v)[0], y, mean(v)[2]] : null; };
				const stops = [[0, 0, 0], ring(Math.max(low * 0.6, height * 0.12)), mean(crown)].filter(Boolean), r = Math.max(0.12, height * 0.014), P = [], F = [];
				stops.forEach((s, i) => { for (let k = 0; k < 3; ++k) P.push([s[0] + Math.cos(k * 2.094) * r * (1.3 - i * 0.3), s[1], s[2] + Math.sin(k * 2.094) * r * (1.3 - i * 0.3)]); });
				for (let i = 0; i + 1 < stops.length; ++i) for (let k = 0; k < 3; ++k) { const a = i * 3 + k, b = i * 3 + (k + 1) % 3; F.push([a, a + 3, b, wood[0][3]], [b, a + 3, b + 3, wood[0][3]]); }
				parts.push({ p: P, f: F });
			}
			const materials = Object.keys(o.colours), tris = [];
			for (const part of parts) for (const f of part.f) {
				const v = f.slice(0, 3).map(k => part.p[k]), n = unit(cross(sub(v[1], v[0]), sub(v[2], v[0])));
				const [s, t] = Math.abs(n[1]) > 0.7 ? [0, 2] : Math.abs(n[0]) > Math.abs(n[2]) ? [2, 1] : [0, 1];   // flat on, whichever way it faces
				tris.push({ material: materials.indexOf(f[3]), v: v.map(c => [...c, ...n, c[s] / 1.6, c[t] / 1.6]) });
			}
			const model = { j: { materials: materials.map(name => ({ name, pbrMetallicRoughness: { baseColorFactor: [...o.colours[name], 1] } })) } };
			write(path.join(to, as + (snowy ? "_snow" : "") + (simple ? "_far" : "") + ".glb"), model, tris, true);
			out.push(tris.length);
		}
		if (!snowy) {
			// What a car meets: up to its roof.
			const hit = p.filter(v => v[1] > 0.25 && v[1] < 1.4), side = a => hit.length ? Math.max(...hit.map(v => Math.abs(v[a]))).toFixed(2) : "-";
			console.log(as.padEnd(9), names[snowy].padEnd(18), out.join(" / "), "tris, squeezed", (across / up).toFixed(2), "half", side(0), side(2));
		}
	}
	licence("Ultimate Nature Pack", "Quaternius", "https://quaternius.itch.io/150-lowpoly-nature-models");
}
