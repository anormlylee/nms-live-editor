// 用真实游戏文件核对飞船外观的算法。标准答案与“无人深空助手”的结果逐项相同，恢复-ψ 那艘还与真机画面核对过
// 用法：node test/ship.mjs http://127.0.0.1:端口   每行以 + 或 - 开头，表示通过或失败
import { execFileSync, spawn } from 'child_process'; import { mkdtempSync, rmSync } from 'fs'; import { tmpdir } from 'os'
import { BLACK, ORANGE, Bin, HULL, Model, able, chooser, composer, designer, discord, forger, hues, painter, planner, drawn, leaves, material, pose, solid } from '../web/nms.js'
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
  const rule = (turn, r, each) => send({ turn, each, rule: { star: [], main: [], trim: [], parts: [], looks: [], ...r } }), result = async turn => { const mine = () => said.filter(m => m.turn === turn && 'matched' in m); await until(() => mine().at(-1)?.busy === false && mine().at(-1).matched <= mine().flatMap(m => m.list).length); return mine().flatMap(m => m.list) }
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
  // 快速搜索的筛法：面板编、模块（C++）算，拿两万个种子和准确的筛选对，一艘都不许漏，入围比例也要和预计的一样
  const dir = mkdtempSync(tmpdir() + '/nms-looks-'), tool = dir + '/looks', here = new URL('.', import.meta.url).pathname; execFileSync('clang++', ['-std=c++17', '-O2', '-o', tool, here + 'looks.cpp'])
  const seeds = Array.from({ length: 20000 }, (_, i) => BigInt.asUintN(64, BigInt(i + 7) * 0x9E3779B97F4A7C15n)), flock = seeds.map(s => { const x = design(s).parts, v = real(x); return [p => v.has(p), p => x.has(p) && !v.has(p)] }), run = (code, list, paint, ...more) => execFileSync(tool, [code || '-', paint || '-', ...more], { input: list.join('\n'), maxBuffer: 1e8 }).toString().trim().split('\n')
  const every = []; (function walk(L) { for (const g of L) for (const o of g) { if (g.length > 1) every.push(o.id); walk(o.kids) } })(design.tree)
  const rules = [...every.filter((_, i) => i % 9 === 0).map(id => ({ parts: [id] })), { parts: ['_WINGSU_LEGS', '_WINGS_H'] }, { parts: ['_PIT_B', '_LIGHTS_C1', '_WINGS_V'], looks: [look('_WINGSO_OFLIP')] }, { looks: [look('_LIGHTS_C', '_LIGHTS_C1')] }, { looks: [{ every: true, opts: [{ has: ['_ALTSKIRTING_A', '_AALTSKIRT_A'] }, { has: ['_ENGINE_A'] }] }] }, { looks: [look('_WINGSU_LEGS'), { opts: [{ none: ['_LIGHTS_C'] }] }] }]
  let lost = 0, off = []; for (const r of rules) {
    const plan = planner(design, r); if (!plan) { off.push(r); continue }
    const c = chooser(design.tree, p => !real.seen.has(p), new Set(r.parts || [])), pass = run(plan.code, seeds.map(s => s.toString(16))).map(l => l[0] === '1'), n = pass.filter(Boolean).length, near = plan.rate * seeds.length
    flock.forEach(([has, bare], i) => { if (!pass[i] && (!r.parts || c(has, bare)) && (r.looks || []).every(({ every: all, opts }) => opts[all ? 'every' : 'some'](o => o.has ? o.has.some(has) : !o.none.some(has)))) lost++ }); if (Math.abs(n - near) > 5 * Math.sqrt(near) + 5) off.push([r, n, near])
  }
  ok(`快速搜索的筛法：${rules.length} 种条件都不漏，入围比例与预计一致`, !lost && !off.length, JSON.stringify([lost, off.slice(0, 3)]))
  ok('快速搜索的筛法：互相矛盾的条件直接说没有', planner(design, { looks: [look('_WINGSO_OFLIP'), look('_WINGS1_O')] }).rate === 0); ok('快速搜索的筛法：没选样子就没有筛法', planner(design, {}) === null && planner(design, { looks: [{ opts: [{ none: ['_WINGS_V'] }] }] }) === null)
  // GPU 搜索：同样的筛法翻成显卡程序，挑出来的应当和处理器算的逐条相同，次序也一样
  {
    const card = here + '../build/nmsgpu', start = args => new Promise(done => { const p = spawn(card, args.map(String)); let out = ''; p.stdout.setEncoding('utf8').on('data', t => out += t); p.on('close', () => done(out)) })   // 输入要一直开着，断了它就退出
    let n = 7, total = 0; const roll = k => (n = n * 48271 % 2147483647) % k, tints = design.paint.list, wrong = [], jobs = []
    if ((await start([0, 0, 0, 1, 0, 1, '1.2.-1.-1', '', 0])).startsWith('E ')) console.log('跳过  GPU 搜索和处理器比对（没有能用的显卡）')
    else {
      for (let t = 0; t < 24; t++) {
        const parts = Array.from({ length: 1 + roll(3) }, () => every[roll(every.length)]), main = roll(2) ? Array.from({ length: 1 + roll(12) }, () => tints[roll(tints.length)]).concat(roll(3) ? [] : [BLACK]) : [], trim = roll(3) ? [] : ['', tints[roll(tints.length)]]
        const plan = t % 8 === 7 ? null : planner(design, { parts }), paint = painter(design.paint, { main, trim }); if (plan ? !plan.code : !paint) continue
        const purple = t % 2, rows = purple ? 6000 : 3, from = (BigInt(roll(256)) << 32n | BigInt(t % 5 ? roll(2147483647) : 0xFFFFFFF0)).toString(16)   // 有的从编号末尾开始，看绕回去对不对
        jobs.push(async () => {
          const want = run(plan?.code, [], paint?.code, 'card', from, rows, purple).filter(l => l && (purple || !l.startsWith('H 3E8'))).join('\n'), out = await start([from, 0, 0, purple, 1 - purple, 1, plan?.code || '', paint?.code || '', rows]), got = out.split('\n').filter(l => l[0] === 'H').join('\n')   // 不找紫色时不看 1000 号
          if (got !== want || !out.endsWith('D\n')) wrong.push([parts, main.length, trim.length, purple]); total += want.split('\n').length
        })
      }
      // 种子计算：挑出来的真合条件、不重样，合的比例也和算出来的一样（少了就是漏，多了就是错）。条件挑成一批能碰上十来颗的，几百颗才看得准
      const paint8 = design.paint.list
      const give = (look, hue, grid, ms) => new Promise(done => { const p = spawn(card, ['seed', 'FFFFFFFFF0000000', look, hue, ...grid ? [grid] : []]); let out = ''; p.stdin.write('f'); p.stdout.setEncoding('utf8').on('data', t => out += t); p.on('close', () => { const l = out.slice(0, out.lastIndexOf('\n')).split('\n'); done({ said: l, seeds: l.filter(x => x[0] === 'S').flatMap(x => x.slice(2).split(' ')), tries: +(l.filter(x => x[0] === 'T').at(-1)?.split(' ')[1] || 0) }) }); setTimeout(() => p.stdin.end(), ms) })
      const both = (ids, hue) => { const p = planner(design, { parts: ids }), c = hue && painter(design.paint, hue), f = forger(p.code, c?.code); return { ids, p: p.code, c: c?.code || '', rate: p.rate * (c?.rate || 1), gain: f.gain, grid: f.grid, fits: s => { const d = design(BigInt('0x' + s)), [m, t] = hues(d.coat); return ids.every(id => d.parts.has(id)) && (!hue?.main || hue.main.includes(m)) && (!hue?.trim || hue.trim.includes(t)) } } }
      // 挑一艘够少见的真船，要它的全部部件：一批最多给 32 颗，太常见会给不全。最上层的部件和涂装用的是挨着的随机数，不完全互不相干，所以先用处理器量一下实际比例
      const roots = new Set(design.tree.flat().map(o => o.id)), rareOf = (hue, least) => {
        for (const s of seeds.slice(0, 5000)) {
          const ids = [...design(s).parts]; if (1 / (planner(design, { parts: ids }).rate || 1) < least || !able(design, { parts: ids, ...hue })) continue
          const q = both(ids, hue), rare = 1 / q.rate / (hue ? q.gain : 1); if (rare < least || rare > least * 3) continue
          const top = both(ids.filter(id => roots.has(id)), hue), f = forger(top.p, top.c); let hits = 0, tries = 0; while (hits < 4000) { const g = f(1e6); tries += g.tries; hits += !!g.seed } q.rate *= hits / (tries * top.rate); return q
        }
      }, close = (n, mean, same) => n > 300 && Math.abs(n - mean) < 4 * Math.sqrt(same * mean) + .03 * mean
      const roll7 = rareOf(null, 6e7); const g7 = await give(roll7.p, '', '', 3000), mean7 = g7.tries * roll7.rate
      ok(`GPU 种子计算：不漏不多（${g7.seeds.length} 颗，应有约 ${Math.round(mean7)} 颗），都合条件，不重样`, close(g7.seeds.length, mean7, 1) && new Set(g7.seeds).size === g7.seeds.length && g7.seeds.slice(0, 200).every(roll7.fits), [1 / roll7.rate, g7.said.at(-1)])
      for (const [name, hue] of [['主色和副色', { main: [paint8[3], paint8[9]], trim: [paint8[5]] }], ['只有主色', { main: [paint8[7]] }], ['黑色涂装配副色', { main: [BLACK], trim: [paint8[1], paint8[2]] }]]) {
        const q = rareOf(hue, 3e7), all = []; let tries = 0; for (let k = 0; k < 6; k++) { const g = await give(q.p, q.c, q.grid(), 1000); all.push(...g.seeds); tries += g.tries }
        const mean = tries * q.gain * q.rate, kinds = new Set(all).size
        ok(`GPU 倒着算：${name}，一个顶 ${Math.round(q.gain)} 个，不漏不多（${all.length} 颗，应有约 ${Math.round(mean)} 颗），都合条件`, q.gain > 20 && close(all.length, mean, 1.3) && kinds > all.length * .75 && all.slice(0, 300).every(q.fits), [1 / q.rate / q.gain, kinds])
      }
      ok('GPU 种子计算：条件或格子读不懂时说明', (await give('x', '', '', 200)).said.join().startsWith('E ') && (await give(roll7.p, '', '3,1,2', 200)).said.join().startsWith('E ') && (await give(roll7.p, '', '2,' + '1,'.repeat(258) + '0,0,0,0', 200)).said.join().startsWith('E '))
      for (const j of jobs) await j(); ok(`GPU 搜索：${jobs.length} 种随机条件，和处理器算的逐条相同`, !wrong.length && total > 20000, JSON.stringify([total, wrong.slice(0, 3)]))
    }
  }
  // 真游戏里找到的几个星系：紫色的、步数特别的 1000 号、普通的，可能的外观种子里都要有真正的那一个
  const known = [['03E900E9F6D6DE', 'A85AA6CAF930997F'], ['03EA00E9F6D6DE', '50C72EFEC8EFC9F5'], ['03E800E9F6C6DD', 'D5F6B1E3271B32F7'], ['001400E9F6D6DE', '90708DF37A0E7808']], calc = run('1.1.0', known.map(k => k[0]), '', 'x'); ok('由星系编号算出的外观种子里有真正的那一个，紫色的只有它', known.every((k, i) => calc[i].includes(k[1])) && calc[0].trim() === known[0][1] && calc[1].trim() === known[1][1], calc.map(l => l.length).join())
  // 颜色：两万艘逐一对照，正好相同，不许漏也不许多
  const { paint } = design, coats = seeds.map(s => hues(design(s).coat)), tone = (t, want, near) => { const p = painter(paint, want), got = run('', seeds.map(s => s.toString(16)), p.code).map(l => l === '1'), n = got.filter(Boolean).length; ok(`颜色筛法：${t}，一艘不差`, coats.every(([m, b], i) => got[i] === ((!want.main || want.main.includes(m)) && (!want.trim || want.trim.includes(b)))) && Math.abs(n - p.rate * seeds.length) <= 5 * Math.sqrt(p.rate * seeds.length), JSON.stringify([n, p.rate * seeds.length])) }
  ok('颜色：游戏里一共 60 种', paint?.list.length === 60 && new Set(coats.flat()).size === 63, paint?.list.length)
  tone('主色一种', { main: ['#3d87da'] }); tone('主色三种含亮橙', { main: ['#ec6928', '#64b288', '#ffffff'] }); tone('没有副色', { trim: [''] }); tone('黑色涂装配蓝副色', { main: ['#141414'], trim: ['#3d87da', '#416eb4'] }); tone('副色几种', { trim: paint.list.slice(0, 20) }); tone('主副都选', { main: paint.list.slice(5, 40), trim: paint.list.slice(20, 50) }); tone('不可能的搭配', { main: ['#ec6928'], trim: ['#3d87da'] })
  // 出种子：面板里的快筛和模块里的逐个相同，配出来的真合条件
  const nine9 = { parts: nine.map(x => x[1]) }, blue = { main: ['#3d87da'] }, code9 = planner(design, nine9).code, f = forger(planner(design, { parts: ['_PIT_B', '_WINGSU_LEGS'] }).code, painter(paint, blue).code), made = Array.from({ length: 40 }, () => { let g; while (!(g = f(1e5)).seed); return g.seed })
  ok('出种子：配出来的四十艘都合条件，也各不相同', made.every(s => { const x = design(s), v = real(x.parts); return v.has('_PIT_B') && v.has('_WINGSU_LEGS') && hues(x.coat)[0] === '#3d87da' }) && new Set(made).size === 40)
  ok('出种子：和模块里的筛法判断相同', run(planner(design, { parts: ['_PIT_B', '_WINGSU_LEGS'] }).code, made.map(s => s.toString(16)), painter(paint, blue).code).every(l => l === '1'))
  const g9 = forger(code9), t0 = Date.now(); let tries = 0, hit; while (!hit && Date.now() - t0 < 30000) { const g = g9(1e6); tries += g.tries; hit = g.seed } ok(`出种子：一百多万艘才有一艘的也配得出（每秒试 ${Math.round(tries / (Date.now() - t0 + 1) / 100) / 10} 百万个）`, hit && nine.every(x => real(design(hit).parts).has(x[1]) || design(hit).parts.has(x[1])), tries)
  send({ forge: { id: 5, rule: { ...blue, parts: ['_PIT_B'] }, code: planner(design, { parts: ['_PIT_B'] }).code, paint: painter(paint, blue).code, most: 1e8 } }); await until(() => said.some(m => m.forged === 5 && m.ship)); const gem = said.find(m => m.forged === 5 && m.ship).ship; ok('后台能配一艘出来', gem?.main === '#3d87da' && gem.parts.includes('_PIT_B') && hues(design(BigInt('0x' + gem.seed)).coat)[0] === '#3d87da', JSON.stringify(gem))
  const plain9 = forger(planner(design, { parts: ['_PIT_B'] }).code, '')(1e5); ok('出种子：没选颜色也配得出', plain9.seed && design(plain9.seed).parts.has('_PIT_B'))
  // 倒着算：每一颗都合颜色和头几个部件，碰上的比例和随便试算出来的一样，几种颜色机会也一样
  const tone60 = paint.list, trial = (name, parts, hue, least) => {
    const p = parts.length ? planner(design, { parts }) : { code: '', rate: 1 }, c = hue ? painter(paint, hue) : { code: '', rate: 1 }, f = forger(p.code, c.code), seen = new Map, end = Date.now() + 2500; let tries = 0, hits = 0, good = true
    while (hits < 3000 && Date.now() < end) { const g = f(2e5); tries += g.tries; if (!g.seed) continue; if (hits++ < 400) { const d = design(g.seed), h = hues(d.coat); good &&= parts.every(id => d.parts.has(id)) && (!hue?.main || hue.main.includes(h[0])) && (!hue?.trim || hue.trim.includes(h[1])); seen.set(h.join(), (seen.get(h.join()) || 0) + 1) } }
    const mean = tries * p.rate * c.rate; ok(`倒着算：${name}，一个顶 ${Math.round(f.gain)} 个，碰上 ${hits} 颗，应有约 ${Math.round(mean)} 颗`, good && f.gain >= least && hits > 200 && Math.abs(hits - mean) < 5 * Math.sqrt(mean) + .02 * mean, [[...seen].slice(0, 6), tries]); return seen
  }
  const pairOf = trial('主副各一种', [], { main: [tone60[3]], trim: [tone60[9]] }, 10000); ok('倒着算：只出要的那一种搭配', [...pairOf.keys()].join() === tone60[3] + ',' + tone60[9], [...pairOf])
  const fourOf = trial('主色两种、副色两种', [], { main: [tone60[3], tone60[4]], trim: [tone60[9], tone60[10]] }, 2000); ok('倒着算：四种搭配都出得来', fourOf.size === 4 && Math.min(...fourOf.values()) > 40, [...fourOf])
  trial('主色一种', [], { main: [tone60[7]] }, 20); trial('没有副色的单色', [], { main: [tone60[7]], trim: [''] }, 200); trial('黑色涂装配副色', [], { main: [BLACK], trim: [tone60[2]] }, 200); trial('主色含亮橙', [], { main: [ORANGE, tone60[2]] }, 2); trial('一半的颜色', [], { main: tone60.slice(5, 40), trim: tone60.slice(20, 50) }, 2)
  trial('只选部件', ['_PIT_B', '_WINGSU_LEGS'], null, 2); trial('部件加颜色', ['_PIT_B', '_WINGSU_LEGS'], { main: [tone60[3]], trim: [tone60[9]] }, 10000)
  // 部件和颜色凑不凑得到一起：最上层的每一种组合配四种涂装，和两万艘真抽出来的对
  const tops = design.tree.filter(g => g.length > 1), kindOf = c => +/OVERLAY\.(\d)/i.exec(c.find(l => l.layer === 'OVERLAY').file)[1] - 1, seenTop = new Set(seeds.map(s => { const d = design(s); return [...tops.map(g => g.find(o => d.parts.has(o.id)).id), kindOf(d.coat)].join() })), wrongTop = []
  discord(design, { parts: ['_PIT_B'], main: ['#ec6928'] }); let combos = 0
  ;(function each(i, own) { if (i === tops.length) { for (let k = 0; k < 4; k++) { combos++; const may = design.roots.can(own.map(id => [id]), [0, 1, 2, 3].map(n => n === k)); if (may !== seenTop.has([...own, k].join())) wrongTop.push([...own, k, may].join(' ')) } return } for (const o of tops[i]) each(i + 1, [...own, o.id]) })(0, [])
  ok(`部件和涂装的 ${combos} 种组合，凑不凑得到一起都判断对`, combos >= 100 && !wrongTop.length, wrongTop.slice(0, 5).join('；'))
  const white = ['#e6e6e6', '#eff5fb', '#d5e2f1', '#f3f3f3'], no = discord(design, { parts: ['_PIT_B', '_TOPFLAP_A', '_WINGS_V', '_SKIRT_A'], main: white, trim: white })
  ok('凑不到一起时只说真正有关的那两项', JSON.stringify(no) === '{"parts":[["_PIT_B"],["_TOPFLAP_A"]],"kinds":[0,1]}', JSON.stringify(no)); ok('凑得到一起的不误报', !discord(design, { parts: ['_PIT_B', '_TOPFLAP_A'], main: white }) && !discord(design, { parts: ['_PIT_A', '_TOPFLAP_A'], main: white, trim: white }) && !discord(design, { parts: ['_PIT_B', '_TOPFLAP_A'] }))
  ok('选下层的部件也认得出上层的冲突', discord(design, { parts: ['_LIGHTS_G8', '_TOPFLAP_A'], main: white, trim: white })?.parts[0][0] === '_PIT_B')
  // 颜色菜单灰掉的，就是真没有的：主色副色成对地和两万艘真抽出来的比，真有的一个都不许灰
  const pairs = new Set(seeds.map(s => hues(design(s).coat).join())), list9 = paint.list, blocked = [...pairs].filter(p => { const [m, t] = p.split(','); return !able(design, { main: [m], trim: [t] }) })
  ok(`颜色：真船上有的 ${pairs.size} 对主色副色都能选`, !blocked.length, blocked.slice(0, 5).join('；'))
  const none8 = [[BLACK, ''], ['#ec6928', list9[3]], ...list9.filter(c => c !== BLACK && c !== '#ec6928').map(c => [c, c])].filter(([m, t]) => able(design, { main: [m], trim: [t] }) || painter(paint, { main: [m], trim: [t] }).rate || pairs.has(m + ',' + t))
  ok('颜色：纯黑、亮橙配副色、主副同色都选不出来', !none8.length, none8.slice(0, 5).join('；'))
  ok('颜色：同色里多选一个就又有了', able(design, { main: list9.slice(0, 2), trim: list9.slice(0, 1) }) && able(design, { main: [BLACK, list9[0]], trim: [''] }))
  ok('颜色：和选好的部件凑不到一起的也认得出', !able(design, { parts: ['_PIT_B', '_TOPFLAP_A'], main: [BLACK] }) && able(design, { parts: ['_PIT_B'], main: [BLACK] }) && able(design, { parts: ['_PIT_B', '_TOPFLAP_A'], main: [list9[0]], trim: [''] }))
  // 预览：不等种子拼出来的船，选的都有，没选的沿用上一张
  const mix = composer(design, real), missed = [], odd9 = []; let was = null; const has = (o, id) => real.seen.has(id) ? o.seen.includes(id) : o.parts.has(id)
  for (const id of every) { was = mix({ parts: [id] }, was); if (!was || !has(was, id)) { missed.push(id); was = null } } ok(`预览：${every.length} 个零件选项单独选，拼出来的船上都有`, !missed.length, missed.join())
  for (let i = 0; i < 40; i++) { const m = mix({ parts: nine9.parts, main: white }, was = mix({}, null)); if (!m || !nine9.parts.every(id => has(m, id)) || !white.includes(m.main) || !chooser(design.tree, id => !real.seen.has(id), new Set(nine9.parts))(p => m.seen.includes(p), p => m.parts.has(p) && !m.seen.includes(p))) odd9.push(i) } ok('预览：百万艘才有一艘的搭配也马上拼得出，颜色也对', !odd9.length, odd9.join())
  const from = mix({ parts: ['_PIT_A', '_TOPFLAP_NULL', '_WINGS_V'] }), next = mix({ parts: ['_PIT_A', '_TOPFLAP_A', '_WINGS_V'] }, from); ok('预览：改一项只变一项', next.parts.has('_TOPFLAP_A') && [...from.parts].filter(id => !next.parts.has(id)).join() === '_TOPFLAP_NULL' && next.main === from.main, [...from.parts].filter(id => !next.parts.has(id)).join())
  ok('预览：上下层互相矛盾的拼不出来', mix({ looks: [look('_WINGSO_OFLIP'), look('_WINGS1_O')] }) === null)
  // 面板上的部件菜单：取出页面里的那几段来跑
  const part = (a, b) => { const i = page.indexOf(a), j = page.indexOf(b, i); if (i < 0 || j < 0) throw Error('页面里找不到 ' + (i < 0 ? a : b)); return page.slice(i, j) }
  const menu = new Function('partTree', 'partEmpty', 'hunt', part('const WINGS=[', 'let partTree=') + part("let folded=''", 'function repick(') + '\nreturn{hunt,slotsOf,crossRows,tidyParts,oldPicks,dropGroup,pick(id,also){let hit;(function walk(L,c){for(const g of L)for(const o of g){const n=g.length>1?[...c,[g,o]]:c;if(o.id===id)hit=n;walk(o.kids,n)}})(partTree,[]);choosePart(hit,also);tidyParts();return this}}')
  const start = h => menu(design.tree, empty, { parts: [], ...h }), now = m => [...m.hunt.parts].sort().join(' '), want9 = (name, m, parts, more = {}) => ok('部件菜单：' + name, now(m) === [...parts].sort().join(' ') && Object.entries(more).every(([k, v]) => JSON.stringify(m.hunt[k]) === JSON.stringify(v)), now(m) + ' ' + JSON.stringify(m.hunt))
  const lone = every.filter(id => { const m = start().pick(id); return !m.hunt.parts.includes(id) || m.slotsOf().some(s => s.now.length > 1) || m.hunt.parts.some(p => !m.slotsOf().some(s => s.now.some(o => o.id === p))) }); ok(`部件菜单：${every.length} 个选项都选得上，上级自动补上，也都看得见`, !lone.length, lone.join())
  want9('同一个位置选了新的，旧的就没了', start().pick('_PIT_A').pick('_PIT_B'), ['_PIT_B']); want9('换上级时，旧上级下面选过的一起清掉', start().pick('_LIGHTS_G8').pick('_PIT_C'), ['_PIT_C']); want9('也算上：同一个位置任意一个都行', start().pick('_PIT_A').pick('_PIT_B', true), ['_PIT_A', '_PIT_B']); want9('也算上的再点一次去掉', start().pick('_PIT_A').pick('_PIT_B', true).pick('_PIT_A', true), ['_PIT_B'])
  const relic = start({ parts: ['_SKIRT_A', '_ENGINEFLAME_1', '_ENGINEFLAME_1B'] }); relic.tidyParts(); want9('旧的选择里别的分支残留的光斑会去掉', relic, ['_SKIRT_A', '_ENGINEFLAME_1'])
  const bare9 = start({ parts: ['_LIGHTS_C1'] }); bare9.tidyParts(); want9('只有下级的旧选择会补上上级', bare9, ['_PIT_B', '_LIGHTS_C1'])
  want9('跨座舱选的灯，选定座舱后挪进那个座舱的菜单', start({ lamp: ['三叉'] }).pick('_PIT_B'), ['_PIT_B', '_LIGHTS_C1'], { lamp: undefined }); want9('座舱 1 没有灯，跨座舱选的灯就去掉', start({ lamp: ['三叉'] }).pick('_PIT_A'), ['_PIT_A'], { lamp: undefined })
  const old = start({ wing: ['竖翼'], tall: ['上翼反折'], low: ['下面是腿'], pit: ['座舱 2'], lamp: ['三叉'], nose: ['带护鼻'], more: ['背部盖板', '侧面尖翼'] }); old.oldPicks(); old.tidyParts(); want9('以前“常用部件”里选的都换得过来', old, ['_WINGS_V', '_WINGSO_OFLIP', '_WINGSU_LEGS', '_PIT_B', '_LIGHTS_C1', '_TOPFLAP_A'], { nose: ['带护鼻'], fin: ['有尖翼'], wing: undefined, more: undefined })
  const none9 = start({ wing: ['没有机翼'] }); none9.oldPicks(); none9.tidyParts(); want9('“没有机翼”留着', none9, [], { wing: ['没有机翼'] }); want9('选了机翼，“没有机翼”就取消', none9.pick('_WINGS_V'), ['_WINGS_V'], { wing: undefined })
  rmSync(dir, { recursive: true })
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
