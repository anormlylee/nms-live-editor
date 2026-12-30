// 用真实游戏文件核对飞船外观的算法。标准答案与“无人深空助手”的结果逐项相同，恢复-ψ 那艘还与真机画面核对过
// 用法：node test/ship.mjs http://127.0.0.1:端口   每行以 + 或 - 开头，表示通过或失败
import { Bin, HULL, Model, chooser, designer, drawn, leaves, material, pose, solid } from '../web/nms.js'
const get = async p => { const r = await fetch(process.argv[2] + '/game/' + p.replace(/\\/g, '/').toLowerCase()); if (!r.ok) throw Error(await r.text()); return r.arrayBuffer() }
let bad = 0; const ok = (name, good, info = '') => { console.log((good ? '+ ' : '- ') + '飞船外观：' + name + (good ? '' : '  ' + info)); if (!good) bad++ }
const KNOWN = [
  ['EE81E37B0327D93F', '_PIT_C _LIGHTS_C _TOPFLAP_A _WINGS_V _WINGSO_OFLIP _VAR_1 _EXTRAWINGS_NULLQ _WINGSU_LEGS _SKIRT_A _SIDEENGINES_A2 _UNDERWING_A _ASIDES_A4 _AFRONT_SNOUT2 _GRILL_NULL1 _AALTSKIRT_NULL _AENDWINGS_NULL _ENGINEFLAME_1 _ASKIRTING_A1S10', 'FIXED1 OVERLAY2 BASE1=239,245,251'],
  ['B5E0906D925FF298', '_PIT_B _LIGHTS_D1 _TOPFLAP_NULL _WINGS_V _WINGSO_OFLIP _VAR_1 _EXTRAWINGS_TOPS4Q _TYPE_WHITE1Q _WINGSU_LEGS _SKIRT_A _SIDEENGINES_A2 _UNDERWING_A _ASIDES_AE _AFRONT_SNOUT2 _GRILL_NULL1 _AALTSKIRT_A _VAR_A7 _AENDWINGS_NULL _ENGINEFLAME_1 _ASKIRTING_A1S11', 'FIXED1 OVERLAY4=213,226,241 BASE1=101,173,195'],
  ['DF9D935E8327CFE0', '_PIT_A _TOPFLAP_NULL _WINGS_H _WINGS1_C _EXWINGSB_NULL4 _SKIRT_A _SIDEENGINES_A2 _UNDERWING_NULL _ASIDES_A4 _AFRONT_SNOUT1 _AALTSKIRT_NULL _AENDWINGS_ANT _ENGINEFLAME_6 _ASKIRTING_A1S3', 'FIXED2 OVERLAY3 BASE1=244,185,40'],
  ['D46F63ACF7BCED28', '_PIT_A _TOPFLAP_NULL _WINGS_B _CARRIAGE_B _NWBOT_CARRIAGE _CARRIAGE_HALFBOT _TYPE_WHITE6B15 _NWTOP_FULL _EXTENSIONSTOP_A _TYPE_SENTINEL4EB _ANTS_14B _SKIRT_B _SKIRTWINGS_A _ALTSKIRTING_A _ASKIRTING_A1S15 _ENGINE_NULL2', 'FIXED2 OVERLAY1 BASE1=241,96,83']]
const design = await designer(get), real = await solid(get)
for (const [seed, parts, coat] of KNOWN) {
  const d = design(BigInt('0x' + seed)), got = d.coat.map(c => c.layer + c.name + (c.colour ? '=' + c.colour.slice(0, 3).map(v => Math.round(v * 255)) : '')).join(' ')
  ok(`${seed} 的零件和涂装`, [...d.parts].join(' ') === parts && got === coat, [...d.parts].join(' ') + ' ' + got)
}
let bare = 0, both = 0; for (let i = 1n; i <= 500n; i++) { const p = real(design(i * 0x9E3779B97F4A7C15n).parts); bare += !['_WINGS_V', '_WINGS_H', '_WINGS_B'].some(w => p.has(w)); both += p.has('_CARRIAGE_A') && p.has('_CARRIAGE_B') }
ok('空的零件不算，互斥的零件不会同时有', bare > 10 && bare < 80 && !both, [bare, both].join())
// 面板上部件树的筛选。单独选中每一项（不必先选上层），筛出来的应当正是抽中了它的船
{
  const page = await (await fetch(process.argv[2] + '/')).text(), names = page.slice(page.indexOf('const PART={}'), page.indexOf('let partTree=')), empty = id => !real.seen.has(id)
  const { PART } = new Function(names + '\nreturn{PART}')(), ships = [], odd = [], plain = []; let count = 0
  const sift = picked => { const test = chooser(design.tree, empty, new Set(picked)); return ships.filter(s => test(p => s.parts.has(p), p => s.bare.has(p))) }, same = (a, b) => a.length === b.length && a.every((s, i) => s === b[i])
  for (let i = 1n; i <= 3000n; i++) { const all = design(i * 0x9E3779B97F4A7C15n).parts, p = real(all); ships.push({ all, parts: p, bare: new Set([...all].filter(x => !p.has(x))) }) }
  ;(function walk(groups, above) {
    for (const g of groups) for (const o of g) {
      if (g.length > 1) {
        count++; if (PART[g[0].id]?.[1].length !== g.length) plain.push(o.id)
        const want = ships.filter(s => real.seen.has(o.id) ? s.parts.has(o.id) : s.all.has(o.id)), got = sift([o.id]), full = sift([...above, o.id]); if (!want.length || !same(got, want) || !same(full, want)) odd.push(`${o.id} ${got.length}/${full.length}/${want.length}`)
      }
      walk(o.kids, g.length > 1 ? [...above, o.id] : above)
    }
  })(design.tree, [])
  ok(`${count} 个零件选项单独点、连上层一起点都筛得对`, count >= 268 && !odd.length, odd.join()); ok('零件选项都有中文名', !plain.length, plain.join())
  const two = sift(['_WINGS1H_OTOP', '_PIT_C', '_PIT_A']); ok('同一组任选其一、不同组都要满足', two.length > 0 && same(two, ships.filter(s => s.parts.has('_WINGS1H_OTOP') && (s.parts.has('_PIT_C') || s.parts.has('_PIT_A')))), two.length)
  // 后台程序：存下、筛选、换条件、接着上次找
  const said = []; let bell = () => {}; const net = globalThis.fetch
  globalThis.postMessage = m => { said.push(m); bell() }; globalThis.fetch = u => net(String(u)[0] === '/' ? process.argv[2] + u : u)
  await import('../web/wreck.js'); const send = data => globalThis.onmessage({ data }), until = async f => { for (const end = Date.now() + 20000; !f() && Date.now() < end;) await new Promise(r => { bell = r; setTimeout(r, 50) }); return f() }
  const row = (_, i) => { const n = BigInt(i + 1); return [(n << 40n | 0x2804D0En).toString(16).toUpperCase().padStart(14, '0'), i, BigInt.asUintN(64, n * 0x9E3779B97F4A7C15n).toString(16).toUpperCase().padStart(16, '0'), i % 5, 1 + i % 8] }, all = Array.from({ length: 3000 }, row)
  const rule = (turn, r, each) => send({ turn, each, rule: { star: [], hue: [], parts: [], looks: [], ...r } }), result = async turn => { const mine = () => said.filter(m => m.turn === turn && 'matched' in m); await until(() => mine().at(-1)?.busy === false && mine().at(-1).matched <= mine().flatMap(m => m.list).length); return mine().flatMap(m => m.list) }
  send({ want: Infinity }); send({ start: 7, hits: [] }); await rule(1, { parts: ['_WINGS1H_OTOP'] }); for (let i = 0; i < 3000; i += 1000) await send({ id: 7, add: all.slice(i, i + 1000) }); await until(() => said.filter(m => m.stored).length === 3)
  const need = p => ships.flatMap((s, i) => s.parts.has(p) ? [all[i][0]] : []), code = l => l.map(w => w.code).join()
  let got = await result(1); ok('后台边存边筛，次序和内容都对', got.length > 0 && code(got) === need('_WINGS1H_OTOP').join() && got.every(w => { const o = all[parseInt(w.code.slice(0, 4), 16) - 1]; return o[1] === w.far && o[2] === w.seed && o[3] === w.star && o[4] === w.on && w.parts.includes('_WINGS1H_OTOP') }), got.length)
  await rule(2, { parts: ['_PIT_C'], star: [1, 2] }); got = await result(2); ok('换了条件会重新筛已经找到的', got.length > 0 && code(got) === all.filter((w, i) => [1, 2].includes(w[3]) && ships[i].parts.has('_PIT_C')).map(w => w[0]).join(), got.length)
  await rule(3, { looks: [{ every: false, opts: [{ none: ['_WINGS_V', '_WINGS_H', '_WINGS_B'] }] }] }); got = await result(3); ok('常用样子里的“没有”也筛得对', got.length > 0 && code(got) === all.filter((w, i) => !['_WINGS_V', '_WINGS_H', '_WINGS_B'].some(p => ships[i].parts.has(p))).map(w => w[0]).join(), got.length)
  send({ start: 8, hits: all.slice(0, 5) }); send({ id: 8, add: all.slice(3, 10) }); await rule(4, {}); got = await result(4); ok('接着上次找：上次的船放回来，重复的不列两遍', code(got) === all.slice(0, 10).map(w => w[0]).join(), got.length)
  send({ want: 4 }); await rule(5, {}); await until(() => said.some(m => m.turn === 5 && m.matched === 10)); ok('页面要几艘就只给几艘', said.filter(m => m.turn === 5 && m.list).flatMap(m => m.list).length === 4)
  const look = (...has) => ({ every: false, opts: [{ has }] }), ask = async (turn, rows, parts = []) => { await rule(turn, { looks: rows.map(r => r[1]), parts: parts.map(q => q[1]) }, [...rows.map(([name, l]) => ({ name, looks: [l] })), ...parts.map(([name, id]) => ({ name, parts: [id] }))]); await until(() => said.some(m => m.turn === turn && 'odds' in m)); return said.find(m => m.turn === turn && 'odds' in m) }
  send({ sample: 10000 }); let o = await ask(6, [['上翼反折', look('_WINGSO_OFLIP')], ['下面是腿', look('_WINGSU_LEGS')]]); ok('上下层能同时要求，不算冲突', o.odds > 50 && !o.clash.length, JSON.stringify(o))
  o = await ask(7, [['上层张开', look('_WINGS1C_OPENTOP', '_WINGS1H_OTOP')], ['下层张开', look('_WINGS1_OBOT', '_WINGS1H_OPENBOT')]], [['座舱 3', '_PIT_C']]); ok('说得出是哪两项冲突', o.odds === 0 && JSON.stringify(o.clash) === '[["上层张开","下层张开"]]', JSON.stringify(o))
  const nine = [['座舱 2', '_PIT_B', 3], ['三叉', '_LIGHTS_C1', 12], ['上翼反折', '_WINGSO_OFLIP', 4], ['副翼', '_EXTRAWINGS_TOPS4Q', 2], ['腿', '_WINGSU_LEGS', 4], ['竖翼', '_WINGS_V', 3], ['护鼻', '_AFRONT_SNOUT2', 2], ['尖翼', '_AALTSKIRT_A', 2], ['机身 1', '_SKIRT_A', 2], ['光斑 1', '_ENGINEFLAME_1', 7], ['裙板 1', '_ASKIRTING_A6', 8]], real9 = nine.reduce((n, x) => n * x[2], 1)   // 每组几选一，乘起来就是真正的少见程度
  o = await ask(8, [], nine); ok('极少见的估得出大约多少见，也不误报冲突', o.odds === 0 && !o.clash.length && o.guess > real9 / 2.5 && o.guess < real9 * 2.5, JSON.stringify([real9, o]))
  globalThis.fetch = net
}
const read = async p => new Bin(await get(p)), model = async p => { const b = p.replace(/\.SCENE\.MBIN$/i, '.GEOMETRY'); return new Model(...await Promise.all([get(p), get(b + '.DATA.MBIN.MACOS'), get(b + '.MBIN.MACOS')])) }
const take = await read('MODELS/COMMON/SPACECRAFT/SENTINELSHIP/ANIMS/SENTINELTAKEOFF.ANIM.MBIN'), first = pose(take, 0), last = pose(take, -1)
for (const p of [HULL + '.SCENE.MBIN', HULL.replace(/[^/]+$/, 'PARTS/WINGSB.SCENE.MBIN')]) {
  const m = await model(p), list = leaves(m.scene).filter(l => drawn(l.n)), far = (a, b) => Math.max(...a.map((v, i) => Math.abs(v - b[i]))); let wrong = [], kinds = new Set
  for (const { n } of list) { const q = m.mesh(n), I = q.wide ? new Uint32Array(q.index.slice().buffer) : new Uint16Array(q.index.slice().buffer); if (I.length !== q.count || I.some(i => i >= q.pos.length / 16) || q.bones.length > 32 || q.bones.some(b => !m.unbind[b])) wrong.push(n.name); kinds.add(n.at.MATERIAL) }
  for (const k of kinds) if (![11, 18, 19, 45, 62].includes(material(await read(k)).kind)) wrong.push(k)
  ok(`${p.split('/').at(-1)} 的 ${list.length} 个网格都读得通`, list.length > 100 && !wrong.length, wrong.slice(0, 5).join())
  const still = leaves(m.scene)[0].bones, start = leaves(m.scene, undefined, [], first)[0].bones, end = leaves(m.scene, undefined, [], last)[0].bones
  ok(`${p.split('/').at(-1)} 起飞动画从停泊的样子开始，最后变了样`, still.every((b, i) => far(b, start[i]) < .02) && still.some((b, i) => far(b, end[i]) > .5), still.map((b, i) => far(b, start[i]).toFixed(3)).join())
}
process.exit(bad ? 1 : 0)
