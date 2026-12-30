// 读无人深空的场景、模型、材质文件。浏览器和 node 通用
const td = new TextDecoder()
export class Bin {
  constructor(buf) { this.u8 = buf.buffer ? new Uint8Array(buf.buffer, buf.byteOffset, buf.byteLength) : new Uint8Array(buf); this.dv = new DataView(this.u8.buffer, this.u8.byteOffset, this.u8.byteLength) }
  i(a) { return this.dv.getInt32(a, true) } f(a) { return this.dv.getFloat32(a, true) }
  list(a) { return [a + this.dv.getUint32(a, true) + this.dv.getInt32(a + 4, true) * 4294967296, this.i(a + 8)] }
  arr(a, size) { const [p, n] = this.list(a); return Array.from({ length: Math.max(0, n) }, (_, i) => p + i * size) }
  raw(a) { const [p, n] = this.list(a); return n > 0 ? this.u8.subarray(p, p + n) : new Uint8Array() }
  text(u) { const e = u.indexOf(0); return td.decode(e < 0 ? u : u.subarray(0, e)) }
  str(a) { return this.text(this.raw(a)) } fix(a, n) { return this.text(this.u8.subarray(a, a + n)) }
}
export function scene(m, a = 0x20) {
  return { name: m.str(a + 0x30), type: m.fix(a + 0x40, 16), t: Array.from({ length: 9 }, (_, i) => m.f(a + 0x50 + i * 4)),
    at: Object.fromEntries(m.arr(a, 0x20).map(x => [m.fix(x, 16), m.str(x + 16)])), kids: m.arr(a + 0x10, 0x80).map(x => scene(m, x)) }
}
export function descriptor(m, a = 0x20) {
  return m.arr(a, 0x20).map(l => m.arr(l, 0xC8).map(d => ({ id: m.fix(d, 32), refs: m.arr(d + 0x30, 16).map(p => m.str(p)),
    kids: m.arr(d + 0x20, 16).map(c => descriptor(m, m.list(c)[0])) })))
}
export function material(m) {
  const a = 0x20
  return { name: m.str(a + 0x40), flags: m.arr(a, 4).map(x => m.i(x)), kind: m.u8[a + 0x9d], maps: Object.fromEntries(m.arr(a + 0x50, 0x50).map(x => [m.str(x + 0x30), m.str(x + 0x20)])),
    num: Object.fromEntries(m.arr(a + 0x70, 0x30).map(x => [m.str(x + 0x20), [0, 4, 8, 12].map(k => m.f(x + k))])) }
}
export function half(h) { const s = h & 0x8000 ? -1 : 1, e = h >> 10 & 31, f = h & 1023; return e ? e < 31 ? s * 2 ** (e - 15) * (1 + f / 1024) : NaN : s * 2 ** -14 * f / 1024 }
// 矩阵按行存，v' = M v
export const mul = (a, b) => { const r = Array(12); for (let i = 0; i < 3; i++) for (let j = 0; j < 4; j++) r[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + (j === 3 ? a[i * 4 + 3] : 0); return r }
export function local(t) {
  const [x, y, z] = t.slice(0, 3).map(v => v * Math.PI / 180), c = Math.cos, s = Math.sin
  const X = [1, 0, 0, 0, 0, c(x), -s(x), 0, 0, s(x), c(x), 0], Y = [c(y), 0, s(y), 0, 0, 1, 0, 0, -s(y), 0, c(y), 0], Z = [c(z), -s(z), 0, 0, s(z), c(z), 0, 0, 0, 0, 1, 0]
  const r = mul(mul(Y, X), Z); for (let i = 0; i < 3; i++) { for (let j = 0; j < 3; j++) r[i * 4 + j] *= t[3 + j]; r[i * 4 + 3] = t[6 + i] } return r
}
export const put = (M, p) => [0, 4, 8].map(k => M[k] * p[0] + M[k + 1] * p[1] + M[k + 2] * p[2] + M[k + 3])
export const unit = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0]
export class Model {
  constructor(sceneBuf, dataBuf) {
    this.scene = scene(new Bin(sceneBuf)); const d = new Bin(dataBuf); this.table = new Map
    for (const x of d.arr(0x20, 0x48)) { const h = d.dv.getBigUint64(x + 0x30, true) + ':' + d.str(x); this.table.set(h, { b: d.raw(x + 0x10), p: d.raw(x + 0x20), i: d.i(x + 0x38), v: d.i(x + 0x3c) }) }
  }
  mesh(n) {
    const m = this.table.get(n.at.HASH + ':' + n.name.toUpperCase()); if (!m) throw Error('没有网格 ' + n.name + JSON.stringify(n.at))
    const nv = m.p.length / 16, count = +n.at.BATCHCOUNT, wide = m.i / count === 4, b = m.b.slice(), p = m.p.slice(), P = new Uint16Array(p.buffer)
    const pos = new Float32Array(nv * 3), uv = new Float32Array(nv * 2), uv2 = new Float32Array(nv * 2)
    for (let i = 0; i < nv; i++) { for (let k = 0; k < 3; k++) pos[i * 3 + k] = half(P[i * 8 + k]); for (let k = 0; k < 2; k++) { uv[i * 2 + k] = half(P[i * 8 + 4 + k]); uv2[i * 2 + k] = half(P[i * 8 + 6 + k]) } }
    const at = m.v / nv - 4, V = new DataView(b.buffer), nor = new Float32Array(nv * 3)
    for (let i = 0; i < nv; i++) { const u = V.getUint32(i * (at + 4) + at, true); let x = (u & 1023) / 511.5 - 1, y = (u >>> 10 & 1023) / 511.5 - 1; const z = 1 - Math.abs(x) - Math.abs(y); if (z < 0) { const t = x; x = (1 - Math.abs(y)) * (t < 0 ? -1 : 1); y = (1 - Math.abs(t)) * (y < 0 ? -1 : 1) } const l = Math.hypot(x, y, z); nor[i * 3] = x / l; nor[i * 3 + 1] = y / l; nor[i * 3 + 2] = z / l }
    return { nv, nor, index: wide ? new Uint32Array(b.slice(m.v).buffer, 0, count) : new Uint16Array(b.slice(m.v).buffer, 0, count), pos, uv, uv2, rest: b.subarray(0, m.v) }
  }
}
// 列出场景里所有最精细的网格：parts 是它上面的零件名
export function leaves(n, M = unit, parts = [], out = [], joint = null) {
  M = mul(M, local(n.t)); if (n.type === 'COLLISION') return out
  if (n.name[0] === '_') parts = [...parts, n.name.toUpperCase()]
  if (n.type === 'JOINT') joint = n.name
  if (n.type === 'REFERENCE' || n.type === 'MESH' && !+(n.at.LODLEVEL || 0)) out.push({ n, M, parts, joint })
  for (const k of n.kids) leaves(k, M, parts, out, joint); return out
}
// 掷零件：游戏的算法，每一层都从上一层再掷两次得到新种子
const Mask = (1n << 64n) - 1n
class Dice {
  constructor(x) { const lo = x & 0xFFFFFFFFn, hi = x >> 32n; this.w = lo || 1n; this.c = hi ^ lo ^ ((lo >> 16n | lo << 16n) & 0xFFFFFFFFn) }
  next() { const t = this.w * 0x5A76F899n + this.c; this.w = t & 0xFFFFFFFFn; this.c = t >> 32n; return this.w }
  seed() { let x = this.next(); x |= this.next() << 32n; x ^= x >> 33n; x = x * 0x64DD81482CBD31D7n & Mask; x ^= x >> 33n; x = x * 0xE36AA5C613612997n & Mask; return x ^ x >> 33n }
}
export function pick(list, seed, guides, out = new Set) {
  const d = new Dice(seed)
  for (const L of list) {
    if (L.some(o => out.has(o.id))) continue
    const o = L[Number(d.next() * BigInt(L.length) >> 32n)]; out.add(o.id)
    for (const k of o.kids) pick(k, d.seed(), guides, out)
    for (const p of o.refs) { const s = d.seed(), g = guides(p); if (g) pick(g, s, guides, out) }
  }
  return out
}
export function textureList(m) {
  return Array.from({ length: 8 }, (_, i) => 0x20 + i * 0x48).map(a => ({ name: m.fix(a + 0x20, 16), group: m.fix(a, 16), chance: m.f(a + 0x40),
    list: m.arr(a + 0x30, 0x60).map(x => ({ name: m.fix(x + 0x10, 32), file: m.str(x + 0x30), average: [0, 4, 8].map(k => m.f(x + k)), alt: m.i(x + 0x40), palette: m.i(x + 0x48), chance: m.f(x + 0x4c), need: m.i(x + 0x50) })).filter(t => t.need !== 1) })).filter(l => l.list.length)
}
// 每块调色板抽五个互不相同的颜色
export function colours(m, seed, count = 52) {
  const d = new Dice(seed), out = []
  for (let p = 0; p < count; p++) {
    const a = 0x20 + p * 0x410, kind = m.i(a + 0x400), at = i => [0, 4, 8, 12].map(k => m.f(a + i * 16 + k)), got = []
    for (let n = 0; n < 5; n++) {
      const r = Number(d.next()), c = Number(d.next()) >>> 29
      let i = kind === 1 ? 0 : kind === 2 ? r >>> 31 << 5 | c & 4 : kind === 3 ? c : kind === 4 ? (r >>> 30 << 4 | c) & ~1 : r >>> 29 << 3 | c, v = at(i)
      for (let k = 0; k < 64 && got.some(g => (g[0] - v[0]) ** 2 + (g[1] - v[1]) ** 2 + (g[2] - v[2]) ** 2 < 2 ** -32); k++) { i = i + 1 & 63; v = at(i) }
      got.push(v)
    }
    out.push(got)
  }
  return out
}
export function paint(layers, seed, palettes) {
  const d = new Dice(seed), f = Math.fround, roll = () => f(Number(d.next()) * 2 ** -32), out = []
  for (const l of layers) {
    if (!(l.chance > 0) || l.chance <= roll()) continue
    const total = l.list.reduce((s, t) => f(s + t.chance), 0), r = f(total * roll()); let s = 0
    const t = l.list.find(t => r < (s = f(s + t.chance))); if (!t) continue
    out.push({ layer: l.name, ...t, colour: t.alt === 7 || t.alt === 6 ? null : palettes[t.palette][Math.min(t.alt, 3)] })
  }
  return out
}
