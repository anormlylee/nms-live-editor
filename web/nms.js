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
function descriptor(m, a = 0x20) {
  return m.arr(a, 0x20).map(l => m.arr(l, 0xC8).map(d => ({ id: m.fix(d, 32), refs: m.arr(d + 0x30, 16).map(p => m.str(p)),
    kids: m.arr(d + 0x20, 16).map(c => descriptor(m, m.list(c)[0])) })))
}
export function material(m) {
  const a = 0x20
  return { name: m.str(a + 0x40), flags: m.arr(a, 4).map(x => m.i(x)), kind: m.u8[a + 0x9d], maps: Object.fromEntries(m.arr(a + 0x50, 0x50).map(x => [m.str(x + 0x30), m.str(x + 0x20)])),
    num: Object.fromEntries(m.arr(a + 0x70, 0x30).map(x => [m.str(x + 0x20), [0, 4, 8, 12].map(k => m.f(x + k))])) }
}
// 矩阵按行存，v' = M v
export const mul = (a, b) => { const r = Array(12); for (let i = 0; i < 3; i++) for (let j = 0; j < 4; j++) r[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + (j === 3 ? a[i * 4 + 3] : 0); return r }
export function local(t) {
  const [x, y, z] = t.slice(0, 3).map(v => v * Math.PI / 180), c = Math.cos, s = Math.sin
  const X = [1, 0, 0, 0, 0, c(x), -s(x), 0, 0, s(x), c(x), 0], Y = [c(y), 0, s(y), 0, 0, 1, 0, 0, -s(y), 0, c(y), 0], Z = [c(z), -s(z), 0, 0, s(z), c(z), 0, 0, 0, 0, 1, 0]
  const r = mul(mul(Y, X), Z); for (let i = 0; i < 3; i++) { for (let j = 0; j < 3; j++) r[i * 4 + j] *= t[3 + j]; r[i * 4 + 3] = t[6 + i] } return r
}
export const unit = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0]
// 一个模型：场景树、网格数据、骨骼。网格的数据不转换，原样交给显卡
export class Model {
  constructor(sceneBuf, dataBuf, headBuf) {
    this.scene = scene(new Bin(sceneBuf)); const d = new Bin(dataBuf), h = new Bin(headBuf), at = 0x20; this.table = new Map
    for (const x of d.arr(at, 0x48)) this.table.set(d.dv.getBigUint64(x + 0x30, true) + ':' + d.str(x), { rest: d.raw(x + 0x10), pos: d.raw(x + 0x20), index: d.i(x + 0x38), split: d.i(x + 0x3c) })
    this.skin = h.arr(at + 0x130, 4).map(x => h.i(x)); this.unbind = h.arr(at + 0x80, 0x68).map(x => [0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14].map(k => h.f(x + k * 4)))
  }
  // pos 每点 16 字节：位置和两套贴图坐标，都是半精度。rest 每点 stride 字节，末四字节是法线
  mesh(n) {
    const m = this.table.get(n.at.HASH + ':' + n.name.toUpperCase()); if (!m) throw Error('没有网格 ' + n.name)
    return { pos: m.pos, rest: m.rest.subarray(0, m.split), index: m.rest.subarray(m.split, m.split + m.index), count: +n.at.BATCHCOUNT, wide: m.index / n.at.BATCHCOUNT === 4, stride: m.split / (m.pos.length / 16),
      bones: this.skin.slice(+n.at.FIRSTSKINMAT, +n.at.LASTSKINMAT) }
  }
}
// 列出场景里的网格和引用：parts 是它上面的零件名；给了 pose（关节名到摆法）就按它摆；bones 收集每个关节的位置
export function leaves(n, M = unit, parts = [], pose = null, out = [], bones = []) {
  M = mul(M, n.type === 'JOINT' && pose?.get(n.name) || local(n.t)); if (n.type === 'COLLISION') return out
  if (n.name[0] === '_') parts = [...parts, n.name.toUpperCase()]
  if (n.type === 'JOINT') bones[+n.at.JOINTINDEX] = M
  if (n.type === 'REFERENCE' || n.type === 'MESH') out.push({ n, M, parts, bones })
  for (const k of n.kids) leaves(k, M, parts, pose, out, bones); return out
}
// 动画某一帧里各关节的摆法。每个旋转三个 16 位数：最高位合起来说明省掉了哪个分量，其余是另外三个分量
export function pose(m, frame) {
  const at = 0x20, frames = m.arr(at + 0x30, 0x30), one = frames[(frame + frames.length) % frames.length], out = new Map
  const find = (o, i, group) => { const n = m.list(one + o)[1] / group; return i < n ? m.list(one + o)[0] + i * group * (o ? 16 : 2) : m.list(at + o)[0] + (i - n) * group * (o ? 16 : 2) }
  for (const x of m.arr(at + 0x40, 0x20)) {
    const r = find(0, m.i(x + 16), 3), s = find(0x10, m.i(x + 20), 1), t = find(0x20, m.i(x + 24), 1), u = [0, 2, 4].map(k => m.dv.getUint16(r + k, true)), q = u.map(v => ((v & 0x7fff) - 0x3fff) / 0x3fff * Math.SQRT1_2)
    q.splice(3 - (u[0] >> 15 << 1 | u[1] >> 15), 0, Math.sqrt(Math.max(0, 1 - q[0] ** 2 - q[1] ** 2 - q[2] ** 2)))
    const [a, b, c, w] = q, S = [0, 4, 8].map(k => m.f(s + k)), T = [0, 4, 8].map(k => m.f(t + k))
    out.set(m.str(x), [(1 - 2 * (b * b + c * c)) * S[0], 2 * (a * b - c * w) * S[1], 2 * (a * c + b * w) * S[2], T[0], 2 * (a * b + c * w) * S[0], (1 - 2 * (a * a + c * c)) * S[1], 2 * (b * c - a * w) * S[2], T[1],
      2 * (a * c - b * w) * S[0], 2 * (b * c + a * w) * S[1], (1 - 2 * (a * a + b * b)) * S[2], T[2]])
  }
  return out
}
// 掷零件：游戏的算法，每一层都从上一层再掷两次得到新种子
const Mask = (1n << 64n) - 1n
class Dice {
  constructor(x) { const lo = x & 0xFFFFFFFFn, hi = x >> 32n; this.w = lo || 1n; this.c = hi ^ lo ^ ((lo >> 16n | lo << 16n) & 0xFFFFFFFFn) }
  next() { const t = this.w * 0x5A76F899n + this.c; this.w = t & 0xFFFFFFFFn; this.c = t >> 32n; return this.w }
  seed() { let x = this.next(); x |= this.next() << 32n; x ^= x >> 33n; x = x * 0x64DD81482CBD31D7n & Mask; x ^= x >> 33n; x = x * 0xE36AA5C613612997n & Mask; return x ^ x >> 33n }
}
function pick(list, seed, guides, out = new Set) {
  const d = new Dice(seed)
  for (const L of list) {
    if (L.some(o => out.has(o.id))) continue
    const o = L[Number(d.next() * BigInt(L.length) >> 32n)]; out.add(o.id)
    for (const k of o.kids) pick(k, d.seed(), guides, out)
    for (const p of o.refs) { const s = d.seed(), g = guides(p); if (g) pick(g, s, guides, out) }
  }
  return out
}
function textureList(m) {
  return Array.from({ length: 8 }, (_, i) => 0x20 + i * 0x48).map(a => ({ name: m.fix(a + 0x20, 16), group: m.fix(a, 16), chance: m.f(a + 0x40),
    list: m.arr(a + 0x30, 0x60).map(x => ({ name: m.fix(x + 0x10, 32), file: m.str(x + 0x30), alt: m.i(x + 0x40), palette: m.i(x + 0x48), chance: m.f(x + 0x4c), need: m.i(x + 0x50) })).filter(t => t.need !== 1) }))   // 1 是警用涂装，普通拦截机不会用
   .filter(l => l.list.length)
}
// 每块调色板抽五个互不相同的颜色
function colours(m, seed, count = 52) {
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
function paint(layers, seed, palettes) {
  const d = new Dice(seed), f = Math.fround, roll = () => f(Number(d.next()) * 2 ** -32), out = []
  for (const l of layers) {
    if (!(l.chance > 0) || l.chance <= roll()) continue
    const total = l.list.reduce((s, t) => f(s + t.chance), 0), r = f(total * roll()); let s = 0
    const t = l.list.find(t => r < (s = f(s + t.chance))); if (!t) continue
    out.push({ layer: l.name, ...t, colour: t.alt === 7 || t.alt === 6 ? null : palettes[t.palette][Math.min(t.alt, 3)] })
  }
  return out
}
// 资源路径到游戏文件。失败时说明是哪个
export async function get(p) { const r = await fetch('/game/' + p.replace(/\\/g, '/').toLowerCase()); if (!r.ok) throw Object.assign(Error(await r.text() || '读不到 ' + p), { none: r.status === 404 }); return r.arrayBuffer() }
// 只要最精细、有材质的网格；名字带 LOD1 以上的是远看用的粗模型
export const drawn = n => n.type === 'MESH' && !!n.at.MATERIAL && !/LOD[1-9]$/i.test(n.name)
export const HULL = 'MODELS/COMMON/SPACECRAFT/SENTINELSHIP/SENTINELSHIP_PROC'
// 有些零件抽中了却是空的，比如竖翼的上下翼面都空，看上去就是没有机翼。返回的函数从抽中的零件里挑出真有模型的
export async function solid(load = get) {
  const ways = new Map
  await (async function walk(path, above) {
    const more = []
    for (const l of leaves(scene(new Bin(await load(path))), unit, above)) if (drawn(l.n)) ways.set(l.parts.join(), l.parts); else if (l.n.type === 'REFERENCE' && /WINGSB/i.test(l.n.at.SCENEGRAPH)) more.push([l.n.at.SCENEGRAPH, l.parts])
    for (const m of more) await walk(...m)
  })(HULL + '.SCENE.MBIN', [])
  // seen：哪些零件有模型，不在里面的就是“没有这个零件”一类的空选项
  return Object.assign(parts => new Set([...ways.values()].filter(w => w.every(p => parts.has(p))).flat()), { seen: new Set([...ways.values()].flat()) })
}
// 拦截机的零件表、涂装表和调色板；返回的函数按外观种子算出选了哪些零件、每层涂装用哪张贴图和什么颜色
export async function designer(load = get) {
  const read = async p => new Bin(await load(p)), refs = new Set, guides = new Map
  const [list, layers, palettes] = await Promise.all([read(HULL + '.DESCRIPTOR.MBIN').then(m => descriptor(m)), read('TEXTURES/COMMON/ROBOTS/SENTINELPROC.TEXTURE.MBIN').then(textureList), read('METADATA/SIMULATION/SOLARSYSTEM/COLOURS/BASECOLOURPALETTES.MBIN')])
  ;(function walk(L) { for (const l of L) for (const o of l) { o.refs.forEach(r => refs.add(r)); o.kids.forEach(walk) } })(list)
  // 引用的子模型里只有箱式机翼自己还要再选零件，其余（引擎的火焰）没有零件表
  await Promise.all([...refs].filter(r => /WINGSB/i.test(r)).map(async r => guides.set(r, descriptor(await read(r.replace(/SCENE\.MBIN$/i, 'DESCRIPTOR.MBIN'))))))
  const most = 1 + Math.max(0, ...layers.flatMap(l => l.list.map(t => t.palette)))   // 调色板依次抽，后面用不到的不必抽
  // tree：整棵零件树，一层是若干组，每组是互斥的几个选项，选项下面还有下一层
  const tree = L => L.map(l => l.map(o => ({ id: o.id, kids: [...o.kids, ...o.refs.map(r => guides.get(r) || [])].flatMap(tree) })))
  return Object.assign(seed => { seed = BigInt.asUintN(64, seed); return { parts: pick(list, seed, p => guides.get(p)), coat: paint(layers, seed, colours(palettes, seed, most)) } }, { tree: tree(list) })
}
// 按零件筛选。picked 是点选的零件：同一组里选了几个就是任意一个；选了下层的零件，上面各层自然也要对。
// 返回的函数接两个判断：这艘船看得见某零件吗、抽中了某零件但它是空的吗。只编译和点选有关的那几枝，几百万艘也筛得动
export function chooser(tree, empty, picked) {
  const under = o => o.kids.flat().some(k => picked.has(k.id) || under(k))
  // 下面的细节选了“没有”，上级也可能整个是空的，比如横翼选了“没有”就是看不到机翼的横翼船
  const wantsNone = o => o.kids.flat().some(k => picked.has(k.id) && empty(k.id) || wantsNone(k))
  const build = groups => groups.flatMap(g => {
    const on = g.length > 1 ? g.filter(o => picked.has(o.id) || under(o)) : g
    const ways = on.map(o => ({ id: g.length > 1 ? o.id : '', bare: empty(o.id) || wantsNone(o), kids: build(o.kids) }))
    return !ways.length || g.length < 2 && !ways[0].kids.length ? [] : [ways]
  })
  const fits = (rules, has, bare) => rules.every(ways => ways.some(w => (!w.id || has(w.id) || w.bare && bare(w.id)) && fits(w.kids, has, bare)))
  const rules = build(tree)
  return (has, bare) => fits(rules, has, bare)
}
