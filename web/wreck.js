// 在后台算拦截机的外观：给一批种子，回每艘看得见的零件名、主色、点缀色、抽中了但没有模型的零件名；给 sample 就随便抽那么多艘，用来估算一种样子有多少见。读不到游戏文件时回 lost，内容是原因
import { designer, solid } from './nms.js'
const ready = Promise.all([designer(), solid()])
// 看上去是什么颜色由盖在外面的涂装定：一号是橙的，三号是黑的，二号透出底色，四号有自己的颜色。对照六十多张实际画出的图核对过
export function hues(coat) {
  const rgb = l => l?.colour?.slice(0, 3).map(v => Math.round(v * 255)) || null, base = rgb(coat.find(l => l.layer === 'BASE')), over = coat.find(l => l.layer === 'OVERLAY')
  switch (/OVERLAY\.(\d)/i.exec(over?.file)?.[1]) {
    case '1': return [[236, 105, 40], null]
    case '3': return [[20, 20, 20], base]
    case '4': return [rgb(over) || base, base]
    default: return [base, null]
  }
}
// 正在找的时候每隔一会儿催页面去取结果。页面自己的定时器在后台会被浏览器放慢到几秒甚至一分钟一次，这里的不会
let beat = 0
onmessage = async ({ data }) => {
  if ('beat' in data) { clearInterval(beat); beat = data.beat ? setInterval(() => postMessage({ beat: true }), 300) : 0; return }
  let design, real
  try { [design, real] = await ready } catch (e) { return postMessage({ id: data.id, from: data.from, lost: e.message }) }
  postMessage({ id: data.id, from: data.from, sample: data.sample, looks: (data.seeds || Array.from({ length: data.sample }, (_, i) => (BigInt(i + 1) * 0x9E3779B97F4A7C15n & 0xFFFFFFFFFFFFFFFFn).toString(16))).map(s => { const d = design(BigInt('0x' + s)), r = real(d.parts); return [[...r], ...hues(d.coat), [...d.parts].filter(p => !r.has(p))] }) })
}
