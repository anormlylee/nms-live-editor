// 用真实游戏文件核对飞船外观的算法。标准答案与“无人深空助手”的结果逐项相同，恢复-ψ 那艘还与真机画面核对过
// 用法：node test/ship.mjs http://127.0.0.1:端口   每行以 + 或 - 开头，表示通过或失败
import { Bin, HULL, Model, designer, drawn, leaves, material, pose, solid } from '../web/nms.js'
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
// 面板上“全部零件”的筛选：直接取面板里的那几段代码来试。单独选中每一项，筛出来的应当正是抽中了它的船
{
  const page = await (await fetch(process.argv[2] + '/')).text(), names = page.slice(page.indexOf('const PART={}'), page.indexOf('let partTree=')), rule = page.match(/^const (partFits|wantsNone)=.*$/mg).join('\n')
  const { PART, partFits, hunt } = new Function('partEmpty', names + '\nconst hunt={parts:[]}\n' + rule + '\nreturn{PART,partFits,hunt}')(id => !real.seen.has(id)), ships = [], odd = [], plain = []; let count = 0
  for (let i = 1n; i <= 3000n; i++) { const all = design(i * 0x9E3779B97F4A7C15n).parts, p = real(all); ships.push({ all, parts: [...p], bare: [...all].filter(x => !p.has(x)) }) }
  ;(function walk(groups, above) {
    for (const g of groups) for (const o of g) {
      if (g.length > 1) {
        count++; if (PART[g[0].id]?.[1].length !== g.length) plain.push(o.id); hunt.parts = [...above, o.id]
        const want = ships.filter(s => real.seen.has(o.id) ? s.parts.includes(o.id) : s.all.has(o.id)), got = ships.filter(s => partFits(s, design.tree)); if (!want.length || got.length !== want.length || got.some((s, i) => s !== want[i])) odd.push(`${o.id} ${got.length}/${want.length}`)
      }
      walk(o.kids, g.length > 1 ? [...above, o.id] : above)
    }
  })(design.tree, [])
  ok(`${count} 个零件选项都筛得对`, count >= 268 && !odd.length, odd.join()); ok('零件选项都有中文名', !plain.length, plain.join())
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
process.exitCode = bad ? 1 : 0
