// 画拦截机：零件、涂装、颜色、模型、贴图全部在用的时候从游戏安装目录里取。缩略图、零件小图、立体查看共用一块显卡画布，模型和贴图只加载一次
import { forger, Bin, HULL, Model, able, composer, designer, discord, hueOf, painter, planner, drawn, get, leaves, material, mul, pose, solid, unit } from './nms.js'
// 记住算过的结果；失败的不记，下次再试
const memo = f => { const m = new Map; return k => { if (!m.has(k)) { const v = f(k); m.set(k, v); v?.catch?.(() => m.delete(k)) } return m.get(k) } }
const bin = memo(async p => new Bin(await get(p)))
const model = memo(async p => { const b = p.replace(/\.SCENE\.MBIN$/i, '.GEOMETRY'); return new Model(...await Promise.all([get(p), get(b + '.DATA.MBIN.MACOS'), get(b + '.MBIN.MACOS')])) })
// 起飞动画的最后一帧就是飞行时的样子，第一帧是停泊
const flight = memo(async () => pose(await bin('MODELS/COMMON/SPACECRAFT/SENTINELSHIP/ANIMS/SENTINELTAKEOFF.ANIM.MBIN'), -1))
const plans = memo(() => designer()), solids = memo(() => solid()), seeded = memo(async seed => (await plans())(BigInt('0x' + seed)))
// 一艘船可以用外观种子说，也可以直接给零件和涂装（预览时还没有种子）
const design = ship => typeof ship === 'string' ? seeded(ship) : ship

export const ready = () => plans()   // 能读到游戏文件就算备好了
// tints 是所有颜色和各自的色系；plan 把条件编成筛法；compose 不等种子直接拼一艘；aim 说种子能不能倒着算、快多少倍；clash 查部件和颜色为什么凑不到一起，able 只说有没有这样的船。整棵零件树；empty 说明哪些选项是空的
export const parts = async () => { const [d, real] = await Promise.all([plans(), solids()]); return { tree: d.tree, empty: id => !real.seen.has(id), tints: (d.paint?.list || []).map(c => [c, hueOf(c)]), plan: rule => ({ look: planner(d, rule), paint: painter(d.paint, rule) }), compose: composer(d, real), clash: rule => discord(d, rule), able: rule => able(d, rule), aim: p => forger(p.look?.code, p.paint?.code) } }
export { hueOf }

// 选中的零件对应哪些网格。only 给了就只留这些零件上的
async function pieces(parts, flying, only) {
  const out = [], act = flying ? await flight() : null
  async function add(path, M, above) {
    const m = await model(path)
    for (const l of leaves(m.scene, M, above, act)) {
      if (!l.parts.every(p => parts.has(p))) continue
      if (l.n.type === 'REFERENCE') { if (l.n.at.SCENEGRAPH) await add(l.n.at.SCENEGRAPH, l.M, l.parts); continue }
      if (!drawn(l.n) || only && !l.parts.some(p => only.includes(p))) continue
      const mat = material(await bin(l.n.at.MATERIAL)); if (mat.kind === 2) continue   // 2 类是喷射的火舌，停着和刚起飞都没有
      out.push({ ...l, m, base: M || unit, mat })
    }
  }
  await add(HULL + '.SCENE.MBIN', undefined, []); return out
}

const BONES = 32, half = h => { const e = h >> 10 & 31, f = h & 1023; return (h & 0x8000 ? -1 : 1) * (e ? 2 ** (e - 15) * (1 + f / 1024) : 2 ** -14 * f / 1024) }
const V = `#version 300 es
layout(location=0) in vec3 p; layout(location=1) in vec4 n; layout(location=2) in vec2 t; layout(location=3) in uvec4 j; layout(location=4) in vec4 w;
uniform mat4 view, proj, bone[${BONES}]; uniform int skinned; out vec3 eye, no; out vec2 uv;
void main(){ mat4 B = skinned==1 ? bone[j.x]*w.x+bone[j.y]*w.y+bone[j.z]*w.z+bone[j.w]*w.w : bone[0];
  vec2 e=n.xy*1023./511.5-1.; vec3 N=vec3(e,1.-abs(e.x)-abs(e.y)); if(N.z<0.) N.xy=(1.-abs(N.yx))*vec2(N.x<0.?-1.:1.,N.y<0.?-1.:1.);
  vec4 q=view*(B*vec4(p,1.)); eye=q.xyz; no=mat3(view)*(mat3(B)*normalize(N)); uv=t; gl_Position=proj*q; }`
const F = `#version 300 es
precision highp float; in vec3 eye, no; in vec2 uv; out vec4 o;
uniform sampler2D c0,c1,c2,m0,m1,m2,n0,n1,n2; uniform int mode, gloss1, gloss2, bump1, bump2; uniform vec4 tint0, tint1, plain;
vec3 lin(vec3 c){ return pow(c, vec3(2.2)); }
vec3 toHsv(vec3 c){ float v=max(c.r,max(c.g,c.b)), d=v-min(c.r,min(c.g,c.b)), h=0.; if(d>1e-6){ if(v==c.r) h=mod((c.g-c.b)/d,6.); else if(v==c.g) h=(c.b-c.r)/d+2.; else h=(c.r-c.g)/d+4.; } return vec3(h/6., v>0.?d/v:0., v); }
vec3 toRgb(vec3 c){ vec3 k=abs(mod(c.x*6.+vec3(0,4,2),6.)-3.)-1.; return c.z*mix(vec3(1),clamp(k,0.,1.),c.y); }
// 换色：色相跟着目标色走，饱和度不超过目标，明暗只在中间调上挪
uniform vec3 mean0,mean1;
vec3 dye(vec3 c, vec3 mean, vec4 t){ if(t.a<=0.) return c; vec3 h=toHsv(c), a=toHsv(mean), b=toHsv(t.rgb); float k=exp2(-33.219*(h.z-.5)*(h.z-.5))*.4766;
  return clamp(toRgb(vec3(fract(h.x-a.x+b.x), min(h.y,b.y), h.z+k*(b.z-a.z))),0.,1.); }
vec3 bump(vec3 N, vec2 xy){ vec3 px=dFdx(eye), py=dFdy(eye); vec2 ux=dFdx(uv), uy=dFdy(uv); float d=ux.x*uy.y-uy.x*ux.y; if(abs(d)<1e-12) return N;
  vec3 T=(px*uy.y-py*ux.y)*sign(d); T=normalize(T-N*dot(N,T)); vec3 B=cross(N,T); B*=sign(dot(B,(py*ux.x-px*uy.x)*sign(d))); vec2 q=xy*2.-1.; return normalize(T*q.x+B*q.y+N*sqrt(max(0.,1.-dot(q,q)))); }
vec3 sky(vec3 d, float r){ float up=d.y*.5+.5; vec3 c=mix(vec3(.015,.016,.02), vec3(.15,.165,.19), smoothstep(.2,.95,up)); float w=mix(.03,.6,r);
  c+=vec3(1.1,1.07,1.)*smoothstep(1.-w,1.,dot(d,normalize(vec3(-.45,.7,.55)))); c+=vec3(.2,.25,.33)*smoothstep(1.-w,1.,dot(d,normalize(vec3(.8,.15,.3)))); return c; }
// 压亮度时保住色相，不然亮的橙色会偏黄
vec3 film(vec3 c){ return clamp((c*(2.51*c+.03))/(c*(2.43*c+.59)+.14),0.,1.); }
vec3 tone(vec3 c){ c*=.8; float m=max(max(c.r,c.g),max(c.b,1e-5)); return pow(mix(film(c), c/m*film(vec3(m)), .75), vec3(1./2.2)); }
void main(){
  if(mode==1){ o=texture(c0,uv)*plain; return; }
  if(mode==2){ o=vec4(plain.rgb,1.); return; }
  vec3 N=normalize(no)*(gl_FrontFacing?1.:-1.); vec3 col=lin(plain.rgb); vec2 fin=vec2(.6,0.);
  if(mode==0){
    vec4 a=texture(c0,uv), b=texture(c1,uv), c=texture(c2,uv);
    col=lin(dye(a.rgb, mean0, tint0)); fin=texture(m0,uv).rg; vec2 xy=texture(n0,uv).rg;
    col=mix(col, lin(dye(b.rgb, mean1, tint1)), b.a); if(gloss1==1) fin=mix(fin,texture(m1,uv).rg,b.a); if(bump1==1) xy=mix(xy,texture(n1,uv).rg,b.a);
    col=mix(col, lin(c.rgb), c.a); if(gloss2==1) fin=mix(fin,texture(m2,uv).rg,c.a); if(bump2==1) xy=mix(xy,texture(n2,uv).rg,c.a);
    N=bump(N,xy);
  }
  vec3 E=normalize(-eye), L=normalize(vec3(-.45,.7,.55)), H=normalize(E+L); float r=clamp(fin.x,.06,1.), me=fin.y, nl=max(dot(N,L),0.), nv=max(dot(N,E),.02), a2=pow(r,4.);
  float nh=max(dot(N,H),0.), D=a2/(3.1416*pow(nh*nh*(a2-1.)+1.,2.)), k=(r+1.)*(r+1.)/8., G=1./((nl*(1.-k)+k)*(nv*(1.-k)+k)*4.);
  vec3 f0=mix(vec3(.04),col,me), Fr=f0+(1.-f0)*pow(1.-max(dot(E,H),0.),5.), Fe=f0+(max(vec3(1.-r),f0)-f0)*pow(1.-nv,5.);
  vec3 amb=mix(vec3(.12,.13,.15),vec3(.40,.42,.46),N.y*.5+.5)+vec3(.12)*max(dot(N,normalize(vec3(.8,.15,.3))),0.);
  o=vec4(tone(col*(1.-me)*(amb+nl*1.45) + D*G*Fr*nl*2. + sky(reflect(-E,N),r)*Fe*mix(1.,.55,r)), 1.);
}`
const FORMAT = { DXT1: ['s3tc', 'COMPRESSED_RGBA_S3TC_DXT1_EXT', 8], DXT5: ['s3tc', 'COMPRESSED_RGBA_S3TC_DXT5_EXT', 16], ATI1: ['rgtc', 'COMPRESSED_RED_RGTC1_EXT', 8], ATI2: ['rgtc', 'COMPRESSED_RED_GREEN_RGTC2_EXT', 16], DX10: ['bptc', 'COMPRESSED_RGBA_BPTC_UNORM_EXT', 16] }
// 显卡太忙或重置时，浏览器会收回画布，上面的模型和贴图全部作废。这时丢掉旧画布，正在看的那几个重新画
let theStage = null; const views = new Set
const stage = () => theStage ||= build().catch(e => { theStage = null; throw e })
const build = async () => {
  const canvas = document.createElement('canvas'), gl = canvas.getContext('webgl2', { antialias: true }); if (!gl) throw Error('浏览器不支持立体画面')
  canvas.addEventListener('webglcontextlost', () => { theStage = null; setTimeout(() => views.forEach(f => f()), 500) })
  const program = (...src) => {
    const p = gl.createProgram()
    src.forEach((s, i) => { const h = gl.createShader(i ? gl.FRAGMENT_SHADER : gl.VERTEX_SHADER); gl.shaderSource(h, s); gl.compileShader(h); if (!gl.getShaderParameter(h, gl.COMPILE_STATUS)) throw Error(gl.getShaderInfoLog(h)); gl.attachShader(p, h) })
    gl.linkProgram(p); return p
  }
  const prog = program(V, F), U = memo(n => gl.getUniformLocation(prog, n)), W = 512, H = 128
  const shrink = program(`#version 300 es
void main(){ gl_Position=vec4(vec2(gl_VertexID%2,gl_VertexID/2)*4.-1.,0.,1.); }`, `#version 300 es
precision highp float; uniform sampler2D c; out vec4 o; void main(){ o=textureLod(c,gl_FragCoord.xy/vec2(${W}.,${H}.),3.); }`)
  const ext = { s3tc: gl.getExtension('WEBGL_compressed_texture_s3tc'), rgtc: gl.getExtension('EXT_texture_compression_rgtc'), bptc: gl.getExtension('EXT_texture_compression_bptc') }, sharp = gl.getExtension('EXT_texture_filter_anisotropic')
  // 游戏的贴图本来就是显卡能直接用的压缩格式，不用转
  const texture = memo(async p => {
    const b = new Bin(await get(p)), kind = b.fix(84, 4), [e, f, size] = FORMAT[kind] || []; if (!ext[e]) throw Error('显卡不支持贴图格式 ' + kind)
    let h = b.i(12), w = b.i(16), at = kind === 'DX10' ? 148 : 128; const n = b.i(28) || 1, T = gl.createTexture(); gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, T)
    for (let l = 0; l < n; l++) { const len = Math.ceil(w / 4) * Math.ceil(h / 4) * size; gl.compressedTexImage2D(gl.TEXTURE_2D, l, ext[e][f], w, h, 0, b.u8.subarray(at, at + len)); at += len; w = Math.max(1, w >> 1); h = Math.max(1, h >> 1) }
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAX_LEVEL, n - 1); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR); if (sharp) gl.texParameterf(gl.TEXTURE_2D, sharp.TEXTURE_MAX_ANISOTROPY_EXT, 8)
    return T
  })
  const maybe = memo(p => texture(p).catch(e => { if (e.none) return null; throw e }))   // 不是每张涂装都带粗糙度和凹凸
  // 换色要用贴图的平均色：换算成光强、按不透明程度加权。不能取最后一级缩图，四号涂装那一级是纯黑，会把白色算成米黄（已用真机截图核对）
  const toLight = Array.from({ length: 256 }, (_, i) => (i /= 255) <= .04045 ? i / 12.92 : ((i + .055) / 1.055) ** 2.4)
  const mean = memo(async p => {
    const T = await texture(p), fb = gl.createFramebuffer(), t = gl.createTexture(), px = new Uint8Array(W * H * 4), s = [0, 0, 0, 0]
    gl.useProgram(shrink); gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, t); gl.texStorage2D(gl.TEXTURE_2D, 1, gl.RGBA8, W, H)
    gl.bindFramebuffer(gl.FRAMEBUFFER, fb); gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, t, 0); gl.viewport(0, 0, W, H); gl.disable(gl.BLEND); gl.disable(gl.DEPTH_TEST); gl.bindVertexArray(null)
    gl.bindTexture(gl.TEXTURE_2D, T); gl.drawArrays(gl.TRIANGLES, 0, 3); gl.readPixels(0, 0, W, H, gl.RGBA, gl.UNSIGNED_BYTE, px); gl.bindFramebuffer(gl.FRAMEBUFFER, null); gl.deleteFramebuffer(fb); gl.deleteTexture(t)
    for (let i = 0; i < px.length; i += 4) { const a = px[i + 3] / 255; for (let k = 0; k < 3; k++) s[k] += toLight[px[i + k]] * a; s[3] += a }
    return s.slice(0, 3).map(v => { v /= s[3] || 1; return v <= .0031308 ? v * 12.92 : 1.055 * v ** (1 / 2.4) - .055 })
  })
  const layer = async c => { const side = k => maybe(c.file.replace(/\.DDS$/i, '.' + k + '.DDS')); return { c: await texture(c.file), m: await side('MASKS'), n: await side('NORMAL'), tint: c.colour ? [...c.colour.slice(0, 3), 1] : [0, 0, 0, 0], mean: c.colour ? await mean(c.file) : [0, 0, 0] } }
  // 网格上传一次，以后换船、换姿态都接着用
  const mesh = memo(n => {
    const q = n.of.mesh(n), a = gl.createVertexArray(), put = (target, data) => { gl.bindBuffer(target, gl.createBuffer()); gl.bufferData(target, data, gl.STATIC_DRAW) }, skinned = q.stride >= 16, at = q.stride - 16   // 有骨骼的：可能有的颜色、四个骨骼编号、四个权重、法线；没有骨骼的只有法线
    gl.bindVertexArray(a); put(gl.ARRAY_BUFFER, q.pos); for (const i of [0, 2]) gl.enableVertexAttribArray(i); gl.vertexAttribPointer(0, 3, gl.HALF_FLOAT, false, 16, 0); gl.vertexAttribPointer(2, 2, gl.HALF_FLOAT, false, 16, 8)
    put(gl.ARRAY_BUFFER, q.rest); gl.enableVertexAttribArray(1); gl.vertexAttribPointer(1, 4, gl.UNSIGNED_INT_2_10_10_10_REV, true, q.stride, q.stride - 4)
    gl.vertexAttribI4ui(3, 0, 0, 0, 0)
    if (skinned) { for (const i of [3, 4]) gl.enableVertexAttribArray(i); gl.vertexAttribIPointer(3, 4, gl.UNSIGNED_BYTE, q.stride, at); gl.vertexAttribPointer(4, 4, gl.HALF_FLOAT, false, q.stride, at + 4) }
    put(gl.ELEMENT_ARRAY_BUFFER, q.index); gl.bindVertexArray(null)
    // 每根骨骼带动的那部分有多大，摆好姿态后才知道整船的范围
    const P = new Uint16Array(q.pos.slice().buffer), boxes = []
    for (let v = 0; v < P.length / 8; v++) { const b = boxes[skinned ? q.rest[v * q.stride + at] : 0] ??= [1e9, 1e9, 1e9, -1e9, -1e9, -1e9]; for (let k = 0; k < 3; k++) { const x = half(P[v * 8 + k]); if (x < b[k]) b[k] = x; if (x > b[k + 3]) b[k + 3] = x } }
    return { a, count: q.count, type: q.wide ? gl.UNSIGNED_INT : gl.UNSIGNED_SHORT, bones: skinned ? q.bones : [], boxes }
  })
  // 备好一艘船（或只有几个零件的灰模）：要画的网格、各自的骨骼位置、涂装、大小
  async function prepare(seed, { flying = false, only = null } = {}) {
    const d = await design(seed), list = await pieces(d.parts, flying, only), coat = n => d.coat.find(c => c.layer === n), lo = [1e9, 1e9, 1e9], hi = [-1e9, -1e9, -1e9], draws = []
    const coats = only ? null : await Promise.all(['BASE', 'OVERLAY', 'FIXED'].map(n => layer(coat(n))))
    const solo = only && !list.some(l => l.mat.kind !== 19), grey = only?.some(n => /_BLACK/.test(n)) ? .2 : only?.some(n => /_WHITE/.test(n)) ? .85 : .6   // 机身光斑只有光，没有实体
    for (const l of list) {
      const map = l.mat.maps.gDiffuseMap, hull = /SENTINELPROC/i.test(map || ''), glow = l.mat.kind === 19
      if (only && glow && !solo) continue
      l.n.of = l.m; const q = mesh(l.n), bone = new Float32Array(16 * Math.max(1, q.bones.length)), put = (i, M) => { for (let r = 0; r < 3; r++) for (let c = 0; c < 4; c++) bone[i * 16 + c * 4 + r] = M[r * 4 + c]; bone[i * 16 + 15] = 1 }
      if (q.bones.length > BONES) throw Error('骨骼太多 ' + l.n.name)
      const at = q.bones.map(b => l.bones[b] ? mul(l.bones[b], l.m.unbind[b]) : l.M); at.length ? at.forEach((M, i) => put(i, M)) : put(0, l.M)
      q.boxes.forEach((box, i) => { for (let c = 0; c < 8; c++) { const M = at[i] || l.M, p = [0, 1, 2].map(k => box[c >> k & 1 ? k + 3 : k]); for (let k = 0; k < 3; k++) { const v = M[k * 4] * p[0] + M[k * 4 + 1] * p[1] + M[k * 4 + 2] * p[2] + M[k * 4 + 3]; lo[k] = Math.min(lo[k], v); hi[k] = Math.max(hi[k], v) } } })
      draws.push({ q, bone, skinned: at.length ? 1 : 0, glow, mode: only && !solo ? 3 : hull ? 0 : map ? 1 : l.mat.kind === 18 ? 2 : 3, colour: only && !solo ? l.mat.kind === 18 ? [.9, .9, .9, 1] : [grey, grey, grey, 1] : l.mat.num.gMaterialColourVec4 || [1, 1, 1, 1], tex: map && !hull && (!only || solo) ? await maybe(map) : null })
    }
    if (!draws.length) throw Error('这艘船没有可画的零件')
    return { draws, coats, mid: lo.map((v, i) => (v + hi[i]) / 2), size: Math.hypot(...lo.map((v, i) => hi[i] - v)), parts: d.parts }
  }
  const bind = (i, t) => { gl.activeTexture(gl.TEXTURE0 + i); gl.bindTexture(gl.TEXTURE_2D, t) }
  // 画到共用画布上，马上抄到 to 里
  function draw(ship, to, { yaw = -.647, pitch = .288, zoom = 1 } = {}) {
    const w = canvas.width = to.width, h = canvas.height = to.height, D = ship.size * 1.55 / zoom, f = 1 / Math.tan(.336), n = ship.size * .02, z = ship.size * 20, c = Math.cos, s = Math.sin, [x, y, k] = ship.mid
    const R = mul([1, 0, 0, 0, 0, c(pitch), -s(pitch), 0, 0, s(pitch), c(pitch), -D], mul([c(yaw), 0, s(yaw), 0, 0, 1, 0, 0, -s(yaw), 0, c(yaw), 0], [1, 0, 0, -x, 0, 1, 0, -y, 0, 0, 1, -k])), fit = Math.min(1, w / h)
    gl.useProgram(prog); ['c0', 'c1', 'c2', 'm0', 'm1', 'm2', 'n0', 'n1', 'n2'].forEach((v, i) => gl.uniform1i(U(v), i))
    gl.viewport(0, 0, w, h); gl.clearColor(0, 0, 0, 0); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT); gl.enable(gl.DEPTH_TEST)
    gl.uniformMatrix4fv(U('view'), true, [...R, 0, 0, 0, 1]); gl.uniformMatrix4fv(U('proj'), false, [f * fit * h / w, 0, 0, 0, 0, f * fit, 0, 0, 0, 0, (z + n) / (n - z), -1, 0, 0, 2 * z * n / (n - z), 0])
    if (ship.coats) { const [A, B] = ship.coats; ship.coats.forEach((l, i) => { bind(i, l.c); bind(3 + i, l.m); bind(6 + i, l.n); if (i) { gl.uniform1i(U('gloss' + i), l.m ? 1 : 0); gl.uniform1i(U('bump' + i), l.n ? 1 : 0) } }); gl.uniform4fv(U('tint0'), A.tint); gl.uniform4fv(U('tint1'), B.tint); gl.uniform3fv(U('mean0'), A.mean); gl.uniform3fv(U('mean1'), B.mean) }
    for (const glow of [false, true]) {
      if (glow) { gl.enable(gl.BLEND); gl.blendFuncSeparate(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA, gl.ONE, gl.ONE_MINUS_SRC_ALPHA); gl.depthMask(false) }
      for (const x of ship.draws) if (x.glow === glow) {
        gl.uniform1i(U('mode'), x.mode); gl.uniform4fv(U('plain'), x.colour); gl.uniform1i(U('skinned'), x.skinned); gl.uniformMatrix4fv(U('bone'), false, x.bone)
        if (x.mode === 1) bind(0, x.tex); else if (ship.coats) bind(0, ship.coats[0].c)
        gl.bindVertexArray(x.q.a); gl.drawElements(gl.TRIANGLES, x.q.count, x.q.type, 0)
      }
      gl.disable(gl.BLEND); gl.depthMask(true)
    }
    gl.bindVertexArray(null); const g = to.getContext('2d'); g.clearRect(0, 0, w, h); g.drawImage(canvas, 0, 0); return gl.getError()
  }
  return { prepare, draw, find: async name => { const [d, real] = await Promise.all([plans(), solids()]); for (let i = 1n; i < 4000n; i++) { const s = i * 0x9E3779B97F4A7C15n & 0xFFFFFFFFFFFFFFFFn; const p = d(s).parts; if ((real.seen.has(name) ? real(p) : p).has(name)) return s.toString(16).padStart(16, '0') } throw Error('没有带 ' + name + ' 的船') } }
}

const shoot = async (ship, look, w, h) => { const c = document.createElement('canvas'); c.width = w; c.height = h; (await stage()).draw(await ship, c, look); const png = c.toDataURL().split(',')[1]; if (!png) throw Error('画不出来'); return URL.createObjectURL(new Blob([Uint8Array.from(atob(png), v => v.charCodeAt(0))], { type: 'image/png' })) }   // 不用 toBlob：页面在后台时浏览器会让它每张拖一秒
// 一艘船的缩略图
export const portrait = async (seed, w = 360, h = 270) => shoot((await stage()).prepare(seed), { zoom: 1.45 }, w, h)
// 只有某类零件的灰色小图：挑一艘带这个零件的船，只画这个零件
export const partIcon = async (names, front = false, side = 120) => { const s = await stage(); return shoot(s.prepare(await s.find(names[0]), { only: names }), front ? { yaw: -.3, pitch: .12, zoom: 1.25 } : { yaw: -.9, pitch: .4, zoom: 1.25 }, side, side) }
// 在 box 里放一个能转、能缩放、能切换停泊和起飞的立体查看；返回的函数用来收掉它
export function mount(box, seed) {
  const canvas = document.createElement('canvas'), bar = document.createElement('div'), note = document.createElement('p'), start = { yaw: -.647, pitch: .288, zoom: 1.15 }, look = { ...start }; let ship = null, flying = false, gone = false, due = 0, turn = 0
  const button = (text, act) => { const b = document.createElement('button'); b.textContent = text; b.onclick = act; bar.append(b); return b }
  const draw = () => { due ||= requestAnimationFrame(async () => { due = 0; if (gone || !ship) return; const r = canvas.getBoundingClientRect(), w = Math.round(r.width * devicePixelRatio), h = Math.round(r.height * devicePixelRatio); if (!w || !h) return; if (canvas.width !== w) canvas.width = w; if (canvas.height !== h) canvas.height = h; (await stage()).draw(ship, canvas, look) }) }
  const load = async () => { const n = ++turn; parked.setAttribute('aria-pressed', !flying); up.setAttribute('aria-pressed', flying); if (!ship) note.textContent = '正在从游戏文件读取模型'; try { const s = await (await stage()).prepare(seed, { flying }); if (gone || n !== turn) return; ship = s; note.textContent = '拖动可以转，滚轮缩放。'; draw() } catch (e) { note.textContent = '画不出来：' + e.message } }
  const parked = button('停泊', () => { flying = false; load() }), up = button('起飞', () => { flying = true; load() }); button('重置视角', () => { Object.assign(look, start); draw() })
  bar.className = 'pose'; canvas.className = 'model'; canvas.tabIndex = 0; canvas.setAttribute('role', 'img'); canvas.setAttribute('aria-label', '拦截机的立体模型，拖动或按方向键可以转，滚轮或加减号缩放')
  const spin = (x, y) => { look.yaw += x; look.pitch = Math.max(-1.5, Math.min(1.5, look.pitch + y)); draw() }, near = k => { look.zoom = Math.max(.4, Math.min(8, look.zoom * k)); draw() }
  let at = null; canvas.onpointerdown = e => { at = [e.clientX, e.clientY]; canvas.setPointerCapture(e.pointerId) }; canvas.onpointerup = canvas.onpointercancel = () => at = null
  canvas.onpointermove = e => { if (at) { spin((e.clientX - at[0]) / 150, (e.clientY - at[1]) / 150); at = [e.clientX, e.clientY] } }
  canvas.addEventListener('wheel', e => { e.preventDefault(); near(Math.exp(-e.deltaY / 500)) }, { passive: false })
  canvas.onkeydown = e => { const k = { ArrowLeft: [-.12, 0], ArrowRight: [.12, 0], ArrowUp: [0, -.12], ArrowDown: [0, .12] }[e.key]; if (k) spin(...k); else if (e.key === '+' || e.key === '=') near(1.15); else if (e.key === '-') near(1 / 1.15); else return; e.preventDefault() }
  const size = new ResizeObserver(draw); size.observe(canvas); views.add(load); box.replaceChildren(canvas, bar, note); load()
  // 换一艘时视角不变，新的读好之前先留着旧的
  return Object.assign(() => { gone = true; size.disconnect(); views.delete(load) }, { show(next) { seed = next; load() } })
}
