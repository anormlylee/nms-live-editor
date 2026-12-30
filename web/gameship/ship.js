// 从游戏原始文件直接画出一艘拦截机：选件、涂装、颜色、模型、贴图全部来自游戏安装目录
import { Bin, Model, descriptor, material, textureList, colours, paint, pick, leaves, mul } from './nms.js'
const get = async p => { const r = await fetch('/game/' + p.replace(/\\/g, '/').toLowerCase()); if (!r.ok) throw Error('读不到 ' + p); return r.arrayBuffer() }
const memo = f => { const m = new Map; return k => m.get(k) || m.set(k, f(k)).get(k) }
const bin = memo(async p => new Bin(await get(p)))
const model = memo(async p => { const b = p.replace(/\.SCENE\.MBIN$/i, ''); return new Model(...await Promise.all([get(p), get(b + '.GEOMETRY.DATA.MBIN.MACOS')])) })
const ROOT = 'MODELS/COMMON/SPACECRAFT/SENTINELSHIP/SENTINELSHIP_PROC'
const guide = p => bin(p.replace(/SCENE\.MBIN$/i, 'DESCRIPTOR.MBIN')).then(descriptor).catch(() => null)

export async function design(seed) {
  const list = descriptor(await bin(ROOT + '.DESCRIPTOR.MBIN')), refs = new Set
  ;(function walk(L) { for (const l of L) for (const o of l) { o.refs.forEach(r => refs.add(r)); o.kids.forEach(walk) } })(list)
  const guides = new Map(await Promise.all([...refs].map(async r => [r, /WINGSB/i.test(r) ? await guide(r) : null])))
  const parts = pick(list, seed, p => guides.get(p))
  const layers = textureList(await bin('TEXTURES/COMMON/ROBOTS/SENTINELPROC.TEXTURE.MBIN'))
  const coat = paint(layers, seed, colours(await bin('METADATA/SIMULATION/SOLARSYSTEM/COLOURS/BASECOLOURPALETTES.MBIN'), seed, 21))
  return { parts, coat }
}
export async function pieces(parts) {
  const out = []
  async function add(scene, M, above) {
    const m = await model(scene)
    for (const l of leaves(m.scene, M, above)) {
      if (!l.parts.every(p => parts.has(p))) continue
      if (l.n.type === 'REFERENCE') { if (l.n.at.SCENEGRAPH) await add(l.n.at.SCENEGRAPH, l.M, l.parts).catch(e => console.warn(String(e))); continue }
      if (/LOD[1-9]$/i.test(l.n.name) || !l.n.at.MATERIAL) continue
      out.push({ name: l.n.name, M: l.M, mesh: m.mesh(l.n), mat: material(await bin(l.n.at.MATERIAL)) })
    }
  }
  await add(ROOT + '.SCENE.MBIN', undefined, []); return out
}

const V = `#version 300 es
layout(location=0) in vec3 p; layout(location=1) in vec3 n; layout(location=2) in vec2 t;
uniform mat4 view, proj; out vec3 eye, no; out vec2 uv;
void main(){ vec4 q = view*vec4(p,1.); eye=q.xyz; no=mat3(view)*n; uv=t; gl_Position=proj*q; }`
const F = `#version 300 es
precision highp float; in vec3 eye, no; in vec2 uv; out vec4 o;
uniform sampler2D c0,c1,c2,m0,m1,m2,n0,n1,n2; uniform int mode, gloss1, gloss2, bump1, bump2; uniform vec4 tint0, tint1, plain; uniform float gain;
vec3 lin(vec3 c){ return pow(c, vec3(2.2)); }
vec3 toHsv(vec3 c){ float v=max(c.r,max(c.g,c.b)), d=v-min(c.r,min(c.g,c.b)), h=0.; if(d>1e-6){ if(v==c.r) h=mod((c.g-c.b)/d,6.); else if(v==c.g) h=(c.b-c.r)/d+2.; else h=(c.r-c.g)/d+4.; } return vec3(h/6., v>0.?d/v:0., v); }
vec3 toRgb(vec3 c){ vec3 k=abs(mod(c.x*6.+vec3(0,4,2),6.)-3.)-1.; return c.z*mix(vec3(1),clamp(k,0.,1.),c.y); }
// 换色：色相跟着目标色走，饱和度不超过目标，明暗只在中间调上挪
uniform vec3 mean0,mean1;
vec3 dye(vec3 c, vec3 mean, vec4 t){ if(t.a<=0.) return c; vec3 h=toHsv(c), a=toHsv(mean), b=toHsv(t.rgb); float k=exp2(-33.219*(h.z-.5)*(h.z-.5))*.4766;
  return clamp(toRgb(vec3(fract(h.x-a.x+b.x), min(h.y,b.y), h.z+k*(b.z-a.z))),0.,1.); }
vec3 bump(vec3 N, vec2 xy){ vec3 px=dFdx(eye), py=dFdy(eye); vec2 ux=dFdx(uv), uy=dFdy(uv); float d=ux.x*uy.y-uy.x*ux.y; if(abs(d)<1e-12) return N;
  vec3 T=(px*uy.y-py*ux.y)*sign(d); T=normalize(T-N*dot(N,T)); vec3 B=cross(N,T); B*=sign(dot(B,(py*ux.x-px*uy.x)*sign(d))); vec2 q=xy*2.-1.; return normalize(T*q.x+B*q.y+N*sqrt(max(0.,1.-dot(q,q)))); }
vec3 sky(vec3 d, float r){ float up=d.y*.5+.5; vec3 c=mix(vec3(.10,.11,.13), vec3(.62,.68,.78), smoothstep(.15,.95,up)); float w=mix(.03,.6,r);
  c+=vec3(1.5,1.45,1.35)*smoothstep(1.-w,1.,dot(d,normalize(vec3(-.45,.7,.55)))); c+=vec3(.35,.45,.6)*smoothstep(1.-w,1.,dot(d,normalize(vec3(.8,.15,.3)))); return c; }
vec3 tone(vec3 c){ c*=.95; return pow(clamp((c*(2.51*c+.03))/(c*(2.43*c+.59)+.14),0.,1.), vec3(1./2.2)); }
void main(){
  if(mode==1){ vec4 t=texture(c0,uv)*plain; o=vec4(t.rgb*gain,t.a); return; }
  if(mode==2){ o=vec4(plain.rgb,1.); return; }
  vec3 N=normalize(no)*(gl_FrontFacing?1.:-1.); vec3 col=lin(plain.rgb); vec2 fin=vec2(.6,0.);
  if(mode==0){
    vec4 a=texture(c0,uv), b=texture(c1,uv), c=texture(c2,uv); if(a.a<.5) discard;
    col=lin(dye(a.rgb, mean0, tint0)); fin=texture(m0,uv).rg; vec2 xy=texture(n0,uv).rg;
    col=mix(col, lin(dye(b.rgb, mean1, tint1)), b.a); if(gloss1==1) fin=mix(fin,texture(m1,uv).rg,b.a); if(bump1==1) xy=mix(xy,texture(n1,uv).rg,b.a);
    col=mix(col, lin(c.rgb), c.a); if(gloss2==1) fin=mix(fin,texture(m2,uv).rg,c.a); if(bump2==1) xy=mix(xy,texture(n2,uv).rg,c.a);
    N=bump(N,xy);
  }
  vec3 E=normalize(-eye), L=normalize(vec3(-.45,.7,.55)), H=normalize(E+L); float r=clamp(fin.x,.06,1.), me=fin.y, nl=max(dot(N,L),0.), nv=max(dot(N,E),.02), a2=pow(r,4.);
  float nh=max(dot(N,H),0.), D=a2/(3.1416*pow(nh*nh*(a2-1.)+1.,2.)), k=(r+1.)*(r+1.)/8., G=1./((nl*(1.-k)+k)*(nv*(1.-k)+k)*4.);
  vec3 f0=mix(vec3(.04),col,me), Fr=f0+(1.-f0)*pow(1.-max(dot(E,H),0.),5.), Fe=f0+(max(vec3(1.-r),f0)-f0)*pow(1.-nv,5.);
  vec3 amb=mix(vec3(.16,.17,.19),vec3(.52,.56,.62),N.y*.5+.5)+vec3(.12)*max(dot(N,normalize(vec3(.8,.15,.3))),0.);
  o=vec4(tone(col*(1.-me)*(amb+nl*1.25) + D*G*Fr*nl*2. + sky(reflect(-E,N),r)*Fe*mix(1.,.55,r)), 1.);
}`
const FORMAT = { DXT1: ['s3tc', 'COMPRESSED_RGBA_S3TC_DXT1_EXT', 8], DXT5: ['s3tc', 'COMPRESSED_RGBA_S3TC_DXT5_EXT', 16], ATI1: ['rgtc', 'COMPRESSED_RED_RGTC1_EXT', 8], ATI2: ['rgtc', 'COMPRESSED_RED_GREEN_RGTC2_EXT', 16], DX10: ['bptc', 'COMPRESSED_RGBA_BPTC_UNORM_EXT', 16] }
export async function show(canvas, seed, look = {}) {
  const t0 = performance.now(), gl = canvas.getContext('webgl2', { antialias: true, preserveDrawingBuffer: true, alpha: false })
  const ext = { s3tc: gl.getExtension('WEBGL_compressed_texture_s3tc'), rgtc: gl.getExtension('EXT_texture_compression_rgtc'), bptc: gl.getExtension('EXT_texture_compression_bptc') }
  const texture = memo(async p => {
    const b = new Bin(await get(p)), [e, f, size] = FORMAT[b.fix(84, 4)], start = b.fix(84, 4) === 'DX10' ? 148 : 128, T = gl.createTexture()
    if (!ext[e]) throw Error('显卡不支持 ' + e); let h = b.i(12), w = b.i(16), at = start; const n = b.i(28) || 1
    gl.bindTexture(gl.TEXTURE_2D, T)
    for (let l = 0; l < n; l++) { const len = Math.ceil(w / 4) * Math.ceil(h / 4) * size; gl.compressedTexImage2D(gl.TEXTURE_2D, l, ext[e][f], w, h, 0, b.u8.subarray(at, at + len)); at += len; w = Math.max(1, w >> 1); h = Math.max(1, h >> 1) }
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAX_LEVEL, n - 1); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR)
    const an = gl.getExtension('EXT_texture_filter_anisotropic'); if (an) gl.texParameterf(gl.TEXTURE_2D, an.TEXTURE_MAX_ANISOTROPY_EXT, 8); return T
  })
  const maybe = p => texture(p).catch(() => null), side = (p, k) => maybe(p.replace(/\.DDS$/, '.' + k + '.DDS'))
  const d = await design(seed), list = await pieces(d.parts), coat = n => d.coat.find(c => c.layer === n)
  // 换色要用贴图的平均色：换算成光强、按不透明程度加权。不能取最后一级缩图，四号涂装那一级是纯黑，会把白色算成米黄（已用真机截图核对）
  const toLight = Array.from({ length: 256 }, (_, i) => (i /= 255) <= .04045 ? i / 12.92 : ((i + .055) / 1.055) ** 2.4)
  const mean = T => {
    const W = 512, H = 128, p = gl.createProgram(), fb = gl.createFramebuffer(), t = gl.createTexture(), px = new Uint8Array(W * H * 4), s = [0, 0, 0, 0]
    for (const [k, code] of [[gl.VERTEX_SHADER, `#version 300 es\nvoid main(){ gl_Position=vec4(vec2(gl_VertexID%2,gl_VertexID/2)*4.-1.,0.,1.); }`], [gl.FRAGMENT_SHADER, `#version 300 es\nprecision highp float; uniform sampler2D c; out vec4 o; void main(){ o=textureLod(c,gl_FragCoord.xy/vec2(${W}.,${H}.),3.); }`]]) { const h = gl.createShader(k); gl.shaderSource(h, code); gl.compileShader(h); gl.attachShader(p, h) }
    gl.linkProgram(p); gl.useProgram(p); gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, t); gl.texStorage2D(gl.TEXTURE_2D, 1, gl.RGBA8, W, H)
    gl.bindFramebuffer(gl.FRAMEBUFFER, fb); gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, t, 0); gl.viewport(0, 0, W, H); gl.disable(gl.BLEND); gl.disable(gl.DEPTH_TEST)
    gl.bindTexture(gl.TEXTURE_2D, T); gl.drawArrays(gl.TRIANGLES, 0, 3); gl.readPixels(0, 0, W, H, gl.RGBA, gl.UNSIGNED_BYTE, px); gl.bindFramebuffer(gl.FRAMEBUFFER, null); gl.deleteFramebuffer(fb); gl.deleteTexture(t); gl.deleteProgram(p)
    for (let i = 0; i < px.length; i += 4) { const a = px[i + 3] / 255; for (let k = 0; k < 3; k++) s[k] += toLight[px[i + k]] * a; s[3] += a }
    return s.slice(0, 3).map(v => { v /= s[3] || 1; return v <= .0031308 ? v * 12.92 : 1.055 * v ** (1 / 2.4) - .055 })
  }
  const layer = async c => ({ c: await texture(c.file), m: await side(c.file, 'MASKS'), n: await side(c.file, 'NORMAL'), tint: c.colour ? [...c.colour.slice(0, 3), 1] : [0, 0, 0, 0] })
  const [A, B, C] = await Promise.all(['BASE', 'OVERLAY', 'FIXED'].map(n => layer(coat(n))))
  const prog = gl.createProgram(); for (const [t, s] of [[gl.VERTEX_SHADER, V], [gl.FRAGMENT_SHADER, F]]) { const h = gl.createShader(t); gl.shaderSource(h, s); gl.compileShader(h); if (!gl.getShaderParameter(h, gl.COMPILE_STATUS)) throw Error(gl.getShaderInfoLog(h)); gl.attachShader(prog, h) }
  for (const l of [A, B]) l.mean = l.tint[3] ? mean(l.c) : [0, 0, 0]
  gl.linkProgram(prog); gl.useProgram(prog); const U = n => gl.getUniformLocation(prog, n)
  ;['c0', 'c1', 'c2', 'm0', 'm1', 'm2', 'n0', 'n1', 'n2'].forEach((n, i) => gl.uniform1i(U(n), i))
  const bind = (i, t) => { gl.activeTexture(gl.TEXTURE0 + i); gl.bindTexture(gl.TEXTURE_2D, t) }
  let tris = 0; const lo = [1e9, 1e9, 1e9], hi = [-1e9, -1e9, -1e9], draws = []
  for (const x of list) {
    const { M, mesh: q, mat } = x, n = q.nv, pos = new Float32Array(n * 8)
    for (let i = 0; i < n; i++) { for (let k = 0; k < 3; k++) { let v = M[k * 4 + 3], w = 0; for (let j = 0; j < 3; j++) { v += M[k * 4 + j] * q.pos[i * 3 + j]; w += M[k * 4 + j] * q.nor[i * 3 + j] } pos[i * 8 + k] = v; pos[i * 8 + 3 + k] = w; lo[k] = Math.min(lo[k], v); hi[k] = Math.max(hi[k], v) } pos[i * 8 + 6] = q.uv[i * 2]; pos[i * 8 + 7] = q.uv[i * 2 + 1] }
    const a = gl.createVertexArray(); gl.bindVertexArray(a); gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer()); gl.bufferData(gl.ARRAY_BUFFER, pos, gl.STATIC_DRAW)
    ;[[0, 3, 0], [1, 3, 12], [2, 2, 24]].forEach(([l, s, o]) => { gl.enableVertexAttribArray(l); gl.vertexAttribPointer(l, s, gl.FLOAT, false, 32, o) })
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, gl.createBuffer()); gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, q.index, gl.STATIC_DRAW)
    const map = mat.maps.gDiffuseMap, hull = /SENTINELPROC/.test(map || ''), colour = mat.num.gMaterialColourVec4 || [1, 1, 1, 1]
    // 2 类是喷射的火舌，停着时不画；18、19、62 类自己发光
    if (mat.kind === 2) continue
    tris += q.index.length / 3
    draws.push({ a, n: q.index.length, type: q.index.BYTES_PER_ELEMENT === 4 ? gl.UNSIGNED_INT : gl.UNSIGNED_SHORT, colour, mode: hull ? 0 : map ? 1 : mat.kind === 18 ? 2 : 3, tex: map && !hull ? await maybe(map) : null, blend: mat.kind === 19 })
  }
  const s = Object.assign({ yaw: 2.6, pitch: .3, zoom: 1 }, look), mid = lo.map((v, i) => (v + hi[i]) / 2), size = Math.hypot(...lo.map((v, i) => hi[i] - v))
  function draw() {
    const w = canvas.width = canvas.clientWidth * devicePixelRatio, h = canvas.height = canvas.clientHeight * devicePixelRatio, D = size * 1.55 / s.zoom, f = 1 / Math.tan(.42 / 2 * 1.6), n = size * .02, z = size * 20
    const c = Math.cos, i = Math.sin, y = s.yaw, p = s.pitch, R = mul([1, 0, 0, 0, 0, c(p), -i(p), 0, 0, i(p), c(p), -D], mul([c(y), 0, i(y), 0, 0, 1, 0, 0, -i(y), 0, c(y), 0], [1, 0, 0, -mid[0], 0, 1, 0, -mid[1], 0, 0, 1, -mid[2]]))
    gl.viewport(0, 0, w, h); gl.clearColor(.055, .06, .075, 1); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT); gl.enable(gl.DEPTH_TEST)
    gl.uniformMatrix4fv(U('view'), true, [...R, 0, 0, 0, 1]); gl.uniformMatrix4fv(U('proj'), false, [f * h / w, 0, 0, 0, 0, f, 0, 0, 0, 0, (z + n) / (n - z), -1, 0, 0, 2 * z * n / (n - z), 0])
    for (const pass of [false, true]) { if (pass) { gl.enable(gl.BLEND); gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA); gl.depthMask(false) }
      for (const x of draws) { if (x.blend !== pass) continue
        gl.uniform1i(U('mode'), x.mode); gl.uniform4fv(U('plain'), x.colour); gl.uniform1f(U('gain'), 1)
        if (x.mode === 0) { [A, B, C].forEach((l, k) => { bind(k, l.c); bind(3 + k, l.m); bind(6 + k, l.n) }); gl.uniform4fv(U('tint0'), A.tint); gl.uniform3fv(U('mean0'), A.mean); gl.uniform3fv(U('mean1'), B.mean); gl.uniform4fv(U('tint1'), B.tint); for (const [k, l] of [[1, B], [2, C]]) { gl.uniform1i(U('gloss' + k), l.m ? 1 : 0); gl.uniform1i(U('bump' + k), l.n ? 1 : 0) } } else if (x.tex) bind(0, x.tex)
        gl.bindVertexArray(x.a); gl.drawElements(gl.TRIANGLES, x.n, x.type, 0) }
      gl.disable(gl.BLEND); gl.depthMask(true) }
  }
  draw(); gl.finish()
  let at = null; canvas.onpointerdown = e => { at = [e.clientX, e.clientY]; canvas.setPointerCapture(e.pointerId) }; canvas.onpointerup = () => at = null
  canvas.onpointermove = e => { if (!at) return; s.yaw += (e.clientX - at[0]) / 150; s.pitch = Math.max(-1.5, Math.min(1.5, s.pitch + (e.clientY - at[1]) / 150)); at = [e.clientX, e.clientY]; draw() }
  canvas.onwheel = e => { e.preventDefault(); s.zoom = Math.max(.3, Math.min(5, s.zoom * Math.exp(-e.deltaY / 500))); draw() }; addEventListener('resize', draw)
  return { d, tris, mean: [A.mean, B.mean], ms: Math.round(performance.now() - t0), draw, s, gl: gl.getError() }
}
