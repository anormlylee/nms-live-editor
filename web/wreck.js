// 在后台算拦截机的外观、存下找到的每一艘、按条件筛。页面只收合条件的那几艘，所以找几百万艘也不会卡
// forge 按条件算一颗种子（页面另开几个这个程序专门算，和找船的互不耽误），最多试 most 个。每秒回一次 forged 说一共试了几个，算出来了带 ship，试完了还没有带 over
// vet 是 GPU 挑出来的种子，准确地核对一遍，头一颗合的照 forged 的样子回，都不合回 none
// 收：start 新一轮（hits 是上次找到的，先放进来）；add 新找到的一批；rule 筛选条件，each 把它拆成一条条；want 页面要显示多少艘；beat 要不要催；sample 随便抽多少艘估算稀有度
// 回：stored 这一批存好了；matched 一共合条件几艘，busy 还没筛完，from 起的 list 是新的合条件的船；odds 样品里合条件几艘，clash 是哪两条要求互相矛盾，guess 估计每多少艘有一艘；lost 读不到游戏文件的原因；beat 该取下一批了
import { chooser, designer, forger, hues, solid, suits } from './nms.js'
export { hues }
const ready = Promise.all([designer(), solid()])
const TINTS = [''], tintAt = c => { const i = TINTS.indexOf(c); return i < 0 ? TINTS.push(c) - 1 : i }   // 出现过的颜色，存的时候只记是第几个
let design = null, real = null, plain = false   // plain：读不到游戏文件，只能列位置
const loading = ready.then(([d, r]) => { design = d; real = r }, e => { plain = true; postMessage({ lost: e.message }) })
function look(seed) { const d = design(seed), r = real(d.parts), [main, trim] = hues(d.coat); return { parts: [...r], bare: [...d.parts].filter(p => !r.has(p)), main, trim } }

// 每艘存成几个定长的数，按六万多艘一块。样子最多记两百万艘（约 160 兆），再后面的要重新筛时现算
const BLOCK = 65536, WIDE = 10, LOOKS = 2000000, names = new Map
const bitOf = n => names.get(n) ?? (names.set(n, names.size), names.size - 1)
let id = -1, count = 0, blocks = [], hits = [], scan = 0, sent = 0, want = 0, rule = null, test = null, each = [], turn = 0, olds = null, sample = [], pumping = false, beat = 0
function put([code, far, seed, star, on]) {
  if (olds?.has(code)) return                                // 接着上次找时，开头会有几艘重复
  const n = count++, at = n % BLOCK
  if (!at) blocks.push({ code: new BigUint64Array(BLOCK), seed: new BigUint64Array(BLOCK), far: new Float32Array(BLOCK), star: new Uint8Array(BLOCK), on: new Uint8Array(BLOCK), ...n < LOOKS && !plain ? { parts: new Uint32Array(BLOCK * WIDE), bare: new Uint32Array(BLOCK * WIDE), hue: new Uint8Array(BLOCK), trim: new Uint8Array(BLOCK) } : {} })
  const b = blocks[blocks.length - 1]
  b.code[at] = BigInt('0x' + code); b.seed[at] = BigInt('0x' + seed); b.far[at] = far; b.star[at] = star; b.on[at] = on
  if (!b.parts) return
  const l = look(b.seed[at]), mark = (row, list) => { for (const p of list) { const k = bitOf(p); if (k < WIDE * 32) row[at * WIDE + (k >> 5)] |= 1 << (k & 31) } }
  mark(b.parts, l.parts); mark(b.bare, l.bare); b.hue[at] = tintAt(l.main); b.trim[at] = tintAt(l.trim)
}
function ship(n) {   // 还原成页面用的样子
  const b = blocks[n / BLOCK | 0], at = n % BLOCK, w = { code: b.code[at].toString(16).toUpperCase().padStart(14, '0'), far: b.far[at], seed: b.seed[at].toString(16).toUpperCase().padStart(16, '0'), star: b.star[at], on: b.on[at] }
  return plain ? { ...w, parts: null } : { ...w, ...look(b.seed[at]) }
}
// 一艘船合不合条件。rule：star 恒星颜色，main 主色、trim 副色（色号，空的是没有副色），parts 点选的零件，looks 常用样子（every 要全有；has 有其中一个零件，none 一个都没有）
const none = { main: [], trim: [], parts: [], looks: [] }
const passes = (main, trim, has, bare, r = rule, t = test) => (!r.main.length || r.main.includes(main)) && (!r.trim.length || r.trim.includes(trim)) && (!r.parts.length || t(has, bare)) && suits(r.looks, has)
function fits(n) {
  const b = blocks[n / BLOCK | 0], at = n % BLOCK
  if (rule.star.length && !rule.star.includes(b.star[at])) return false
  if (plain || !(rule.main.length || rule.trim.length || rule.parts.length || rule.looks.length)) return true
  if (!b.parts) { const l = look(b.seed[at]); return meets(l, rule, test) }
  const bit = row => p => { const k = names.get(p); return k !== undefined && (row[at * WIDE + (k >> 5)] >>> (k & 31) & 1) === 1 }
  return passes(TINTS[b.hue[at]], TINTS[b.trim[at]], bit(b.parts), bit(b.bare))
}
function tell() {
  const from = sent, list = []; while (sent < hits.length && sent < want) list.push(ship(hits[sent++]))
  postMessage({ id, turn, matched: hits.length, busy: scan < count, from, list })
}
function pump() {   // 筛一小会儿就让一让，免得耽误取下一批
  pumping = false; if (!rule) return
  const end = performance.now() + 40; while (scan < count && (scan & 63 || performance.now() < end)) { if (fits(scan)) hits.push(scan); scan++ }
  tell(); if (scan < count) again()
}
function again() { if (!pumping) { pumping = true; setTimeout(pump) } }
const compile = parts => design && chooser(design.tree, p => !real.seen.has(p), new Set(parts)), meets = (l, r, t) => passes(l.main, l.trim, p => l.parts.includes(p), p => l.bare.includes(p), r, t)
// 样品里一艘都没有时，看是不是有两条要求从不同时出现。按各自的多少本该碰上十艘以上却一艘没有，才算矛盾，免得把少见说成矛盾
function clashes() {
  const own = each.map(e => { const r = { ...none, ...e }, t = compile(r.parts); return sample.map(l => meets(l, r, t)) }), many = own.map(o => o.filter(Boolean).length), out = []
  for (let i = 0; i < own.length; i++) for (let j = i + 1; j < own.length; j++) if (many[i] * many[j] >= 10 * sample.length && !own[i].some((v, k) => v && own[j][k])) out.push([each[i].name, each[j].name])
  return out
}
// 样品里一艘都没有又不矛盾时，估算有多少见：从常见的要求开始逐条相乘。有的零件只长在另一样下面（副翼长在反折的上翼上），
// 所以每条的机会要在它依附的那样里量，否则会重复计算；hard 是最挑的三条，被别的要求带着必有的不算，去掉它也不会更容易
function guess() {
  const asks = each.map(e => { const r = { ...none, ...e }, t = compile(r.parts); return { name: e.name, ok: new Set(sample.filter(l => meets(l, r, t))) } }).sort((a, b) => b.ok.size - a.ok.size)
  const both = (a, b) => { let n = 0; for (const l of b.ok) if (a.ok.has(l)) n++; return n }
  let all = 1; const hard = []
  asks.forEach((a, i) => {
    const alone = Math.max(a.ok.size, .5) / sample.length; let rate = alone
    for (const b of asks.slice(0, i)) if (b.ok.size >= 100) { const r = both(a, b) / b.ok.size; if (r > alone * 1.4) rate = Math.max(rate, r) }
    all *= rate; if (!asks.some(b => b !== a && b.ok.size && b.ok.size < a.ok.size && both(a, b) === b.ok.size)) hard.push([a.name, Math.round(1 / rate)])
  })
  return { guess: 1 / all, hard: hard.sort((a, b) => b[1] - a[1]).slice(0, 3) }
}
const odds = () => { if (!rule || !sample.length) return; const n = sample.filter(l => meets(l, rule, test)).length; postMessage({ turn, odds: n, of: sample.length, clash: n ? [] : clashes(), ...n ? {} : guess() }) }
// 随便试种子，直到配出一艘合条件的。快筛由 forger 做，每秒几百万个，碰上了再准确地判断一遍
let forging = 0
function forge({ id, rule, code, paint, most }) {
  const mine = ++forging, next = forger(code, paint), t = compile(rule.parts); let tries = 0, told = performance.now()
  ;(function go() {
    if (mine !== forging) return
    for (const end = performance.now() + 60; performance.now() < end;) {
      const got = next(20000); tries += got.tries; if (!got.seed) continue
      const l = look(got.seed); if (meets(l, { ...none, ...rule }, t)) return postMessage({ forged: id, tries, ship: { seed: got.seed.toString(16).toUpperCase().padStart(16, '0'), ...l } })
    }
    if (tries >= most) return postMessage({ forged: id, tries, over: true })
    if (performance.now() - told > 1000) { told = performance.now(); postMessage({ forged: id, tries }) } setTimeout(go)
  })()
}
function vet({ id, rule, seeds }) {
  const t = compile(rule.parts)
  for (const seed of seeds) { const l = look(BigInt('0x' + seed)); if (meets(l, { ...none, ...rule }, t)) return postMessage({ forged: id, ship: { seed, ...l } }) }
  postMessage({ forged: id, none: true })
}
// 正在找的时候每隔一会儿催页面去取结果。页面自己的定时器在后台会被浏览器放慢到几秒甚至一分钟一次，这里的不会
globalThis.onmessage = async ({ data }) => {
  if ('beat' in data) { clearInterval(beat); beat = data.beat ? setInterval(() => postMessage({ beat: true }), 300) : 0; return }
  await loading                                              // 等着的消息按先后继续，次序不会乱
  if (data.forge) { if (design) forge(data.forge); return }
  if (data.vet) { if (design) vet(data.vet); return }
  if ('unforge' in data) { forging++; return }
  if ('want' in data) { want = data.want; if (rule) tell() }
  if (data.rule) { rule = data.rule; turn = data.turn; each = data.each || []; test = compile(rule.parts); hits = []; scan = sent = 0; odds(); again() }
  if ('start' in data) { id = data.start; count = scan = sent = 0; blocks = []; hits = []; olds = null; const old = data.hits || []; old.forEach(put); olds = old.length ? new Set(old.map(w => w[0])) : null; again() }
  if (data.add && data.id === id) { data.add.forEach(put); postMessage({ id, stored: true }); again() }
  if (data.sample && design) { sample = Array.from({ length: data.sample }, (_, i) => look(BigInt.asUintN(64, BigInt(i + 1) * 0x9E3779B97F4A7C15n))); odds() }
}
