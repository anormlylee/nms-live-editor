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
  seed() { const lo = this.next(); return Dice.blend(lo, this.next()) }
  static blend(lo, hi) { let x = BigInt(hi) << 32n | BigInt(lo); x ^= x >> 33n; x = x * 0x64DD81482CBD31D7n & Mask; x ^= x >> 33n; x = x * 0xE36AA5C613612997n & Mask; return x ^ x >> 33n }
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
// 颜色写成 #rrggbb
const hex = c => '#' + c.slice(0, 3).map(v => Math.round(v * 255).toString(16).padStart(2, '0')).join('')
export const ORANGE = '#ec6928', BLACK = '#141414'
// 看上去是什么颜色由盖在外面的涂装定：一号是亮橙，盖住底色；二号透出底色；三号是黑的，边上露出底色；四号有自己的颜色，边上露出底色。
// 对照六十多张实际画出的图核对过。返回主色和副色，没有副色的是空的
export function hues(coat) {
  const at = n => coat.find(l => l.layer === n), base = at('BASE')?.colour ? hex(at('BASE').colour) : '', over = at('OVERLAY')
  switch (/OVERLAY\.(\d)/i.exec(over?.file)?.[1]) {
    case '1': return [ORANGE, '']
    case '3': return [BLACK, base]
    case '4': return [over.colour ? hex(over.colour) : base, base]
    default: return [base, '']
  }
}
export function hueOf(c) {   // 归到哪个色系
  if (!c) return ''
  const [r, g, b] = [1, 3, 5].map(i => parseInt(c.slice(i, i + 2), 16) / 255), v = Math.max(r, g, b), d = v - Math.min(r, g, b), q = v ? d / v : 0
  if (v < .2) return '黑'
  if (q < .17) return v > .8 ? '白' : '灰'
  const h = (v === r ? (g - b) / d + 6 : v === g ? (b - r) / d + 2 : (r - g) / d + 4) * 60 % 360
  return h > 20 && h < 62 && q < .45 && v > .8 ? '米' : h < 16 || h >= 340 ? '红' : h < 44 ? '橙' : h < 72 ? '黄' : h < 165 ? '绿' : h < 200 ? '青' : h < 232 ? '蓝' : h < 340 ? '紫' : '红'
}
// 上色的门道：用哪块调色板、64 格各是第几号颜色、一共哪些颜色、有哪几种涂装。和这里认识的不一样（游戏更新了）就返回 null，颜色只在找到以后再筛
function tints(layers, palettes) {
  const at = n => layers.find(l => l.name === n), base = at('BASE')?.list, over = at('OVERLAY')?.list, no = over?.map(t => /OVERLAY\.(\d)/i.exec(t.file)?.[1])
  if (base?.length !== 1 || base[0].alt !== 0 || no?.join() !== '1,2,3,4' || layers.indexOf(at('OVERLAY')) !== 1 || layers.some(l => l.chance !== 1) || over.some(t => t.chance !== over[0].chance)) return null
  const p = base[0].palette, from = 0x20 + p * 0x410; if (over[3].alt !== 1 || over[3].palette !== p || [0, 1, 2, 3, 4].indexOf(palettes.i(from + 0x400)) > 0) return null
  const all = Array.from({ length: 64 }, (_, i) => hex([0, 4, 8].map(k => palettes.f(from + i * 16 + k)))), list = [...new Set(all)]
  return { skip: p * 10, ids: all.map(c => list.indexOf(c)), list }
}
// 主色副色编成给模块的筛法（格式见 src/looks.h）和大约多少见；没选颜色时返回 null
export function painter(paint, { main = [], trim = [] }) {
  if (!paint || !main.length && !trim.length) return null
  const m = c => !main.length || main.includes(c), t = c => !trim.length || trim.includes(c), all = 2n ** 64n - 1n, mask = f => paint.list.every(f) ? all : paint.list.reduce((n, c, i) => f(c) ? n | 1n << BigInt(i) : n, 0n)
  const tm = mask(t), mm = mask(m), same = tm === mm && !(tm & tm - 1n)   // 两色涂装的主色和副色一定不同：两边都只剩同一个颜色，就是没有
  const coats = [[m(ORANGE) && t('') ? all : 0n, all], [t('') ? mm : 0n, all], [m(BLACK) ? tm : 0n, all], same ? [0n, 0n] : [tm, mm]], part = b => paint.ids.filter(i => b >> BigInt(i) & 1n).length / 64
  return { code: [paint.skip, ...paint.ids, ...coats.flat().map(b => b.toString(16))].join('.'), rate: coats.reduce((n, [a, b]) => n + part(a) * part(b), 0) / coats.length }
}
// 倒着算种子。游戏的随机数每走一步等于把 64 位的状态乘以 A、对 M 取余，所以“第几个随机数要落在哪一段”对起头的状态是一组线性条件：
// 合条件的状态排成规整的格子，先挑出几百个落在正中间的，再加上许多很小的格子步子，得到的每一个都已经合颜色和头几个部件，不用一个个碰运气。
// 返回 gain（一个顶随便试的多少个）、middle 和 small（各给一个落在正中间的状态、一个小步子，随便哪两个相加都行）、grid（给 build/nmsgpu 的同一套格子）；没有能倒着算的条件时返回 null
const MUL = 0x5A76F899n, MOD = (MUL << 32n) - 1n, mod = x => (x %= MOD) < 0n ? x + MOD : x, pow = (a, n) => { let r = 1n; for (; n; n >>= 1n, a = a * a % MOD) if (n & 1n) r = r * a % MOD; return r }
function aimer(root, coats, ids, skip) {
  const dims = new Map, add = (t, lot) => { if (!dims.has(t)) dims.set(t, lot) }        // 第几个随机数 → 它可以落在哪几段（[起, 宽]，都是 0 到 1 之间）
  // 颜色：第四个随机数定涂装，跳过 skip 个以后两个定底色、两个定盖色
  let pairs = null, draws = []
  if (coats) {
    const sets = skip < 4 ? [] : coats.map((c, w) => { const out = []; for (let a = 0; a < 64; a++) if (c[0][a]) for (let b = 0; b < 64; b++) { let k = b; while (ids[k] === ids[a]) k = k + 1 & 63; if (c[1][k]) out.push([w, a, b]) } return out })
    pairs = sets.flat(); if (!pairs.length) return null
    if (pairs.length < coats.length * 4096) { draws = [4]; if (sets.some(s => s.length && s.length < 4096)) draws.push(skip + 1, skip + 2, ...pairs.length === new Set(pairs.map(p => p[0] * 64 + p[1])).size * 64 ? [] : [skip + 3, skip + 4]) } else pairs = null
  }
  const spot = (t, [w, a, b]) => t === 4 ? [w / 4, 1 / 4] : [[a >> 3, a & 7, b >> 3, b & 7][t - skip - 1] / 8, 1 / 8]
  let t = 0
  for (const g of root) {
    const on = g.flatMap((o, i) => o.dead ? [] : [i]), go = i => 2 * (g[i].skip || g[i].kids.length); if (!on.length) return null; t++
    if (on.length < g.length && !draws.includes(t)) add(t, on.map(i => [i / g.length, 1 / g.length]))
    if (on.some(i => go(i) !== go(on[0]))) break                                       // 后面的排在第几个已经说不准了
    t += go(on[0])
  }
  // 条件越多，能走的小步子越少；先放下最不挑的
  const ROOM = .2, free = [...dims].sort((a, b) => a[1].length * a[1][0][1] - b[1].length * b[1][0][1]), wide = n => [...draws.map(t => t === 4 ? 1 / 4 : 1 / 8), ...free.slice(0, n).map(d => d[1][0][1])]
  let many = free.length; const steps = n => wide(n).reduce((a, w) => a * w * ROOM, Number(MOD)); while (many && steps(many) < 2 ** 28) many--
  const at = [...draws, ...free.slice(0, many).map(d => d[0])], size = wide(many), n = at.length; if (!n || steps(many) < 2 ** 24) return null
  const gain = 1 / ((pairs ? pairs.length / 4 / 4096 : 1) * free.slice(0, many).reduce((a, d) => a * d[1].length * d[1][0][1], 1)); if (gain < 2) return null
  // 格子的一组短边（LLL 约化）。第 j 维除以那一段的宽，几维一样要紧
  const far = at.map(t => pow(MUL, BigInt(t + 1))), back = pow(far[0], MOD - 2n)         // M 是素数
  const b = at.map((_, i) => at.map((_, j) => i ? i === j ? MOD : 0n : mod(far[j] * back))), real = v => v.map((x, j) => Number(x) / Number(MOD) / size[j]), dot = (x, y) => x.reduce((s, v, i) => s + v * y[i], 0)
  for (let k = 1, guard = 0; k < n && guard < 5000; guard++) {
    const star = [], norm = [], mu = []
    const one = i => { const v = real(b[i]), o = [...v]; mu[i] = []; for (let j = 0; j < i; j++) { mu[i][j] = dot(v, star[j]) / norm[j]; for (let c = 0; c < n; c++) o[c] -= mu[i][j] * star[j][c] } star[i] = o; norm[i] = dot(o, o) }
    for (let i = 0; i <= k; i++) one(i)
    for (let j = k - 1; j >= 0; j--) { const q = Math.round(mu[k][j]); if (q) { const w = BigInt(q); b[k] = b[k].map((x, c) => x - w * b[j][c]); one(k) } }
    if (norm[k] >= (.99 - mu[k][k - 1] ** 2) * norm[k - 1]) k++; else { [b[k], b[k - 1]] = [b[k - 1], b[k]]; k = Math.max(1, k - 1) }
  }
  const edge = b.map(real), from = b.map(v => mod(v[0] * back)), turn = inverse(edge)   // from：每条短边对应的起头状态
  // 离 goal 最近的格点：返回状态和它真正落在哪
  const near = goal => { const c = turn[0].map((_, i) => Math.round(goal.reduce((s, g, j) => s + g * turn[j][i], 0))); return [c, edge[0].map((_, j) => c.reduce((s, k, i) => s + k * edge[i][j], 0))] }
  const state = c => mod(c.reduce((s, k, i) => s + BigInt(k) * from[i], 0n)), any = a => a[Math.floor(Math.random() * a.length)]
  function middle(most = Infinity) {                                                     // 随便挑一种合法的落法，取它正中间一带的格点。有的搭配在游戏里凑不到一起，就没有格点
    for (let k = 0; k < most; k++) {
      const p = pairs && any(pairs), lot = [...draws.map(t => spot(t, p)), ...free.slice(0, many).map(d => any(d[1]))], low = lot.map(([l], j) => l / size[j])
      const [c, v] = near(low.map(l => l + ROOM / 2 + Math.random() * (1 - ROOM))); if (v.every((x, j) => x >= low[j] + ROOM / 2 && x <= low[j] + 1 - ROOM / 2)) return state(c)
    }
  }
  if (middle(5000) === undefined) return null
  function small(room) { for (;;) { const [c, v] = near(edge.map(() => (Math.random() - .5) * room)); if (v.every(x => Math.abs(x) <= room / 2)) return state(c) } }
  const grid = () => [n, ...Array.from({ length: 256 }, () => middle()).map(x => x.toString(16)), ...from.map(x => x.toString(16)), ...edge.flat().map(x => (x / ROOM).toExponential(12))].join()
  return { gain, middle, small: () => small(ROOM), grid }
}
function inverse(m) {
  const n = m.length, a = m.map((r, i) => [...r, ...r.map((_, j) => +(i === j))])
  for (let i = 0; i < n; i++) { let p = i; for (let r = i + 1; r < n; r++) if (Math.abs(a[r][i]) > Math.abs(a[p][i])) p = r; [a[i], a[p]] = [a[p], a[i]]; const d = a[i][i]; a[i] = a[i].map(x => x / d); for (let r = 0; r < n; r++) if (r !== i) { const f = a[r][i]; if (f) a[r] = a[r].map((x, c) => x - f * a[i][c]) } }
  return a.map(r => r.slice(n))
}
// 试种子的快筛：和 src/looks.h 里的一样算法，用普通的数算，比大整数快几十倍。返回的函数一次试几个，碰上合条件的就停。
// 能倒着算的就用 aimer 给的起头，tries 折成随便试的个数；gain 是一个顶几个，grid 是给显卡的格子
export function forger(code, paint) {
  let V = 0, C = 0, at = 0
  const step = () => { const x = (V & 65535) * 0x5A76F899 + C, y = (V >>> 16) * 0x5A76F899 + Math.floor(x / 65536); C = Math.floor(y / 65536); return V = ((y & 65535) << 16 | x & 65535) >>> 0 }
  // Dice.blend 的普通数写法，结果放在 L、H
  let L = 0, H = 0
  const times = (bl, bh) => { const x = (L & 65535) * bl, y = (L >>> 16) * bl + Math.floor(x / 65536), h = Math.imul(L, bh) + Math.imul(H, bl) + Math.floor(y / 65536); L = (y % 65536 << 16 | x % 65536) >>> 0; H = h >>> 0 }
  const blend = (lo, hi) => { L = (lo ^ hi >>> 1) >>> 0; H = hi; times(0x2CBD31D7, 0x64DD8148); L = (L ^ H >>> 1) >>> 0; times(0x13612997, 0xE36AA5C6); L = (L ^ H >>> 1) >>> 0 }
  const sow = (lo, hi) => { V = lo || 1; C = (hi ^ lo ^ (lo >>> 16 | lo << 16)) >>> 0 }
  const n = (code || '0').split('.').map(Number), table = () => Array.from({ length: n[at++] }, () => Array.from({ length: n[at++] }, () => { const v = n[at++]; return v < -1 ? { skip: 0, kids: Array.from({ length: -2 - v }, table) } : { dead: v === -1, skip: v, kids: [] } })), root = table()
  const p = paint ? paint.split('.') : null, ids = p?.slice(1, 65).map(Number), coats = p && Array.from({ length: (p.length - 65) / 2 }, (_, i) => [65, 66].map(k => { const b = BigInt('0x' + p[k + i * 2]); return ids.map(id => !!(b >> BigInt(id) & 1n)) }))   // 按格子记能不能用
  function fits(list) {                                      // V、C 先放好起头的状态
    const later = []
    for (const g of list) { const o = g[Math.floor(step() * g.length / 4294967296)]; if (o.dead) return false; for (let k = 2 * o.skip; k > 0; k--) step(); for (const k of o.kids) { const a = step(), b = step(); if (k.length) later.push(k, a, b) } }
    for (let i = 0; i < later.length; i += 3) { blend(later[i + 1], later[i + 2]); sow(L, H); if (!fits(later[i])) return false }
    return true
  }
  function tinted() {
    const v = V, n = C; step(); step(); step(); const c = coats[Math.min(coats.length - 1, Math.floor(step() * coats.length / 4294967296))]; if (!c[0].includes(true) || !c[1].includes(true)) return false
    V = v; C = n; for (let k = +p[0]; k > 0; k--) step(); const slot = () => { const a = step(); return a >>> 29 << 3 | step() >>> 29 }
    const a = slot(); if (!c[0][a]) return false; let b = slot(); while (ids[b] === ids[a]) b = b + 1 & 63; return c[1][b]
  }
  const s = crypto.getRandomValues(new Uint32Array(4)), roll = () => { const t = s[1] << 9, r = s[0] + s[3] >>> 0; s[2] ^= s[0]; s[3] ^= s[1]; s[1] ^= s[2]; s[0] ^= s[3]; s[2] ^= t; s[3] = s[3] << 11 | s[3] >>> 21; return r }
  const aim = aimer(root, coats, ids, p ? +p[0] : 0)
  if (!aim) return Object.assign(many => { for (let k = 1; k <= many; k++) { const lo = roll(), hi = roll(); sow(lo, hi); if (!fits(root)) continue; sow(lo, hi); if (!coats || tinted()) return { tries: k, seed: BigInt(hi) << 32n | BigInt(lo) } } return { tries: many } }, { gain: 1 })
  // 一圈圈地配对：每圈把小步子走一遍，起头的轮着换，这样挨着出的也不会挤在同一种配色里；每两个只配一次，配完换一批起头的
  const LOT = 16384, MID = 64, store = (n, make) => { const low = new Float64Array(n), high = new Float64Array(n); for (let j = 0; j < n; j++) { const x = make(); low[j] = Number(x & 0xFFFFFFFFn); high[j] = Number(x >> 32n) } return { low, high } }; let i = LOT, round = MID, small = null, mid = null
  return Object.assign(many => {
    for (let k = 1; k <= many; k++) {
      if (i === LOT) { i = 0; if (++round >= MID) { round = 0; small ||= store(LOT, aim.small); mid = store(MID, aim.middle) } }
      const m = i + round & MID - 1; let lo = mid.low[m] + small.low[i], hi = mid.high[m] + small.high[i++]; if (lo > 4294967295) { lo -= 4294967296; hi++ } if (hi >= 0x5A76F899 || hi === 0x5A76F898 && lo === 4294967295) { hi -= 0x5A76F899; if (++lo > 4294967295) { lo = 0; hi++ } }   // 相加后对 M 取余
      if (!lo) continue
      V = lo; C = hi; if (!fits(root)) continue; V = lo; C = hi; if (coats && !tinted()) continue
      return { tries: k * aim.gain, seed: BigInt((hi ^ lo ^ (lo >>> 16 | lo << 16)) >>> 0) << 32n | BigInt(lo) }
    }
    return { tries: many * aim.gain }
  }, { gain: aim.gain, grid: aim.grid })
}
// 快速搜索用：把筛选条件编成给模块的筛法（格式见 src/looks.h）。只看抽中了哪些零件，宁可放宽也不漏，准确的筛选仍由 chooser 做。
// 返回 code 和 rate（大约多少艘里合一艘的倒数）；没有能提前筛的条件时返回 null
export function planner({ tree, shape }, { parts = [], looks = [] }) {
  const picked = new Set(parts), under = o => o.kids.flat().some(k => picked.has(k.id) || under(k))
  // 每个条件是一组零件，抽中其中任何一个就算过；各条件都要过
  const asks = groups => groups.flatMap(g => {
    const on = g.length > 1 ? g.filter(o => picked.has(o.id) || under(o)) : g, ids = on.map(o => o.id), many = g.length > 1
    return [...many && on.length ? [ids] : [], ...on.flatMap(o => asks(o.kids).map(c => many ? [...c, ...ids.filter(id => id !== o.id)] : c))]
  })
  const wants = asks(tree)
  for (const { every, opts } of looks) if (every) wants.push(...opts.filter(o => o.has).map(o => o.has)); else if (opts.every(o => o.has)) wants.push(opts.flatMap(o => o.has))
  const holds = (o, c) => c.has(o.id) || o.kids.some(l => l.some(g => g.some(k => holds(k, c))))
  // 一张表要过 list 里的条件。条件分散在几组里时不好提前判断，就放过去
  function build(list, clauses) {
    const mine = list.map(() => [])
    for (const c of clauses) { const at = list.flatMap((g, i) => g.some(o => holds(o, c)) ? [i] : []); if (!at.length) return null; if (at.length === 1) mine[at[0]].push(c) }
    let last = 0, rate = 1
    const groups = list.map((g, i) => {
      let sum = 0
      const code = g.map(o => {
        const open = mine[i].filter(c => !c.has(o.id)); if (open.some(c => !holds(o, c))) return '-1'
        const each = o.kids.map(() => []); for (const c of open) { const at = o.kids.flatMap((l, k) => l.some(g => g.some(x => holds(x, c))) ? [k] : []); if (at.length === 1) each[at[0]].push(c) }
        const below = o.kids.map((l, k) => build(l, each[k])); if (below.includes(null)) return '-1'
        sum += below.reduce((n, b) => n * b.rate, 1)
        return below.some(b => b.count) ? [-2 - below.length, ...below.map(b => b.code)].join('.') : '' + below.length
      })
      if (code.some(c => c === '-1' || c.startsWith('-'))) last = i + 1
      rate *= sum / g.length; return [g.length, ...code].join('.')
    })
    return { count: last, rate, code: [last, ...groups.slice(0, last)].join('.') }
  }
  const plan = build(shape, wants.map(c => new Set(c)))
  return plan ? plan.count ? { code: plan.code, rate: plan.rate } : null : { code: '', rate: 0 }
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
  // shape：和 tree 一样是整棵树，但下层按掷种子的先后分成一张张表，空的也占一次，算到第几个随机数要靠它
  const shape = L => L.map(l => l.map(o => ({ id: o.id, kids: [...o.kids, ...o.refs.map(r => guides.get(r) || [])].map(shape) })))
  return Object.assign(seed => { seed = BigInt.asUintN(64, seed); return { parts: pick(list, seed, p => guides.get(p)), coat: paint(layers, seed, colours(palettes, seed, most)) } }, { tree: tree(list), shape: shape(list), paint: tints(layers, palettes) })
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
// 常用样子的条件：every 要全有；has 有其中一个零件就算，none 一个都没有才算
export const suits = (looks, has) => looks.every(({ every, opts }) => { const one = o => o.has ? o.has.some(has) : !o.none.some(has); return every ? opts.every(one) : opts.some(one) })
// 最上面一层选哪几个，和用哪种涂装，靠的是同一串随机数，所以有的部件和有的涂装永远凑不到一起（比如座舱 2 加盖板就没有主副两色的）。
// 不去推哪个对哪个，直接试种子：该碰上六十次却一次没有，就是凑不到一起
export function rooted(design) {
  const { tree, paint } = design, memo = new Map, all = 'ffffffffffffffff', under = (o, ids) => ids.has(o.id) || o.kids.some(g => g.some(k => under(k, ids)))
  // limits 是最上层每组各剩哪几个，kinds 是四种涂装各能不能用
  function can(limits, kinds) {
    const n = kinds.filter(Boolean).length, key = JSON.stringify([limits, kinds]); if (!n) return false; if (n === kinds.length) return true
    if (!memo.has(key)) { const q = planner(design, { parts: limits.flat() }), next = forger(q?.code, [paint.skip, ...paint.ids, ...kinds.flatMap(k => k ? [all, all] : ['0', '0'])].join('.')); memo.set(key, !!next(Math.ceil(60 * kinds.length / n / (q?.rate || 1))).seed) }
    return memo.get(key)
  }
  // 按条件，最上层每组还能是哪几个；没有限制的组不列
  function limits({ parts = [], looks = [] }) {
    const picked = new Set(parts)
    return tree.filter(g => g.length > 1).flatMap(g => {
      let left = g.filter(o => under(o, picked)); if (!left.length) left = g
      for (const { every, opts } of looks) for (const some of every ? opts.map(o => [o]) : [opts]) if (some.every(o => o.has)) { const ids = some.flatMap(o => o.has), own = g.filter(o => ids.some(id => under(o, new Set([id])))); if (ids.every(id => own.some(o => under(o, new Set([id]))))) left = left.filter(o => own.includes(o)) }
      return left.length && left.length < g.length ? [left.map(o => o.id)] : []
    })
  }
  const kinds = rule => { const p = painter(paint, { main: rule.main || [], trim: rule.trim || [] }); if (!p) return [true, true, true, true]; const c = p.code.split('.').slice(65); return Array.from({ length: c.length / 2 }, (_, i) => c[i * 2] !== '0' && c[i * 2 + 1] !== '0') }
  return { can, limits, kinds }
}
// 部件和颜色凑不到一起时，返回是哪几组部件（最上层的编号）和这样的船只会有哪几种涂装；没有这种问题返回 null
export function discord(design, rule) {
  if (!design.paint) return null
  const { can, limits, kinds } = design.roots ||= rooted(design), own = limits(rule), want = kinds(rule); if (!want.includes(true) || can(own, want)) return null
  return { parts: own.filter((_, i) => can(own.filter((_, k) => k !== i), want)), kinds: want.flatMap((_, k) => can(own, want.map((_, i) => i === k)) ? [k] : []) }
}
// 这样的部件和颜色，有没有哪一艘船同时满足。颜色菜单用它把选了也没有船的颜色灰掉
export function able(design, rule) {
  if (!design.paint) return true
  const { can, limits, kinds } = design.roots ||= rooted(design), want = kinds(rule); return want.includes(true) && can(limits(rule), want)
}
// 不等种子，直接按条件拼一艘出来看：选了的照做，没选的沿用 last 里的，last 里没有合适的才随便抽。部件自相矛盾、拼不出来时返回 null
export function composer(design, real) {
  const any = l => l[Math.random() * l.length | 0], empty = id => !real.seen.has(id), roll = () => crypto.getRandomValues(new BigUint64Array(1))[0], kind = coat => +(/OVERLAY\.(\d)/i.exec(coat.find(l => l.layer === 'OVERLAY')?.file)?.[1] || 0) - 1
  const holds = (o, ids) => ids.has(o.id) || o.kids.some(g => g.some(k => holds(k, ids)))
  return (rule, last) => {
    const { main = [], trim = [], parts = [], looks = [] } = rule, test = chooser(design.tree, empty, new Set(parts)), paint = design.paint && painter(design.paint, { main, trim }); if (paint?.rate === 0) return null
    const roots = design.paint && (design.roots ||= rooted(design)), want = roots?.kinds(rule), odd = design.paint && discord(design, rule), fine = c => { const [m, t] = hues(c); return (!main.length || main.includes(m)) && (!trim.length || trim.includes(t)) }
    for (let n = 0; n < 600; n++) {
      const picks = new Set(parts), got = new Set, stay = n ? 1 - n / 200 : 1   // 沿用旧的合不上条件，就一次比一次放开
      for (const { every, opts } of looks) for (const o of every ? opts : [any(opts)]) if (o.has) picks.add(any(o.has))
      ;(function walk(groups) { for (const g of groups) { const on = g.filter(o => holds(o, picks)), pool = on.length ? on : g, o = last && Math.random() < stay && pool.find(o => last.parts.has(o.id)) || any(pool); got.add(o.id); walk(o.kids) } })(design.tree)
      const seen = real(got); if (parts.length && !test(p => seen.has(p), p => got.has(p) && !seen.has(p)) || !suits(looks, p => seen.has(p))) continue
      const own = roots?.limits({ parts: [...got] }); if (roots && !odd && !roots.can(own, want)) continue
      let coat = last?.coat; const k = coat && kind(coat)
      if (!coat || !fine(coat) || roots && !odd && k >= 0 && !roots.can(own, want.map((_, i) => i === k))) {
        const g = roots ? forger(odd ? '' : planner(design, { parts: own.flat() })?.code, paint?.code)(3e6) : {}, made = design(g.seed ?? roll()).coat; if (!fine(made)) continue
        coat = made.map(l => ({ ...l, colour: l.colour && [...l.colour] }))
      }
      const [m, t] = hues(coat); return { parts: got, seen: [...seen], coat, main: m, trim: t }
    }
    return null
  }
}
