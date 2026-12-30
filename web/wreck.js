// 在后台算拦截机的外观：给一批种子，回每艘的零件名、主色、点缀色。算法和零件库来自 web/ships/，没有时回 lost
const ready = (async () => {
  importScripts('/ships/systemShips/detail/seed.js')
  const r = await fetch('/ships/systemShips/detail/robot.json')
  if (!r.ok) throw Error('lost')
  const text = await r.text(), { groups, atlas } = JSON.parse(text), names = {}
  for (const [parts, mesh] of groups) { names[mesh] ??= new Set(); for (const p of parts) names[mesh].add(p) }
  return { text, names, paths: atlas.paths }
})()
// 看上去是什么颜色由盖在外面的涂装定：一号是橙的，三号是黑的，二号透出底色，四号有自己的颜色。对照六十多张实际画出的图核对过
function paint(plan, paths) {
  const layers = plan.materials.find(m => m.layers.some(l => l.name === 'OVERLAY'))?.layers || []
  const base = layers.find(l => l.name === 'BASE')?.colour?.slice(0, 3) || null, coat = layers.find(l => l.name === 'OVERLAY')
  switch (/OVERLAY\.(\d)/.exec(paths[coat?.image])?.[1]) {
    case '1': return [[236, 105, 40], null]
    case '3': return [[20, 20, 20], base]
    case '4': return [coat.colour?.slice(0, 3) || base, base]
    default: return [base, null]
  }
}
onmessage = async ({ data }) => {
  let lib
  try { lib = await ready } catch { return postMessage({ id: data.id, from: data.from, lost: true }) }
  const looks = data.seeds.map(seed => {
    try {
      const plan = JSON.parse(self.selectShipDetail(lib.text, seed)), parts = new Set()
      for (const g of plan.groups) for (const p of lib.names[g] || []) parts.add(p)
      return [[...parts], ...paint(plan, lib.paths)]
    } catch { return [[], null, null] }
  })
  postMessage({ id: data.id, from: data.from, looks })
}
