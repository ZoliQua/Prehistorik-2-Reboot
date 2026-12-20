// WebGL presenter: uploads the native-resolution RGBA frame and draws it to the
// canvas through one of several upscaling filters.
//   xbr     - edge-directed xBR level 2 style (default, "HD" look)
//   xbr-crt - xBR plus soft scanlines
//   sharp   - sharp bilinear (crisp pixels, no shimmering at non-integer scales)
//   nearest - raw pixels
'use strict';

const VERT = `
attribute vec2 aPos;
varying vec2 vUV;
void main() {
  vUV = vec2(aPos.x * 0.5 + 0.5, 0.5 - aPos.y * 0.5);
  gl_Position = vec4(aPos, 0.0, 1.0);
}`;

const FRAG_HEAD = `
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
uniform sampler2D uTex;
uniform vec2 uTexSize;   // source size in pixels
uniform vec2 uOutSize;   // destination size in pixels
varying vec2 vUV;
vec3 T(vec2 p) { return texture2D(uTex, (p + 0.5) / uTexSize).rgb; }
`;

const FRAG_NEAREST = FRAG_HEAD + `
void main() { gl_FragColor = vec4(T(floor(vUV * uTexSize)), 1.0); }`;

// Sharp bilinear: nearest inside texels, linear only across the texel edges.
const FRAG_SHARP = FRAG_HEAD + `
void main() {
  vec2 scale = max(floor(uOutSize / uTexSize), vec2(1.0));
  vec2 t = vUV * uTexSize;
  vec2 i = floor(t - 0.5) + 0.5;
  vec2 f = t - 0.5 - floor(t - 0.5);
  vec2 region = 0.5 - 0.5 / scale;
  vec2 fx = clamp((f - region) / (1.0 - 2.0 * region), 0.0, 1.0);
  vec3 a = mix(T(i - 0.5), T(i + vec2(0.5, -0.5)), fx.x);
  vec3 b = mix(T(i + vec2(-0.5, 0.5)), T(i + 0.5), fx.x);
  gl_FragColor = vec4(mix(a, b, fx.y), 1.0);
}`;

// xBR level 2 (after Hyllian's algorithm), free-scale, with anti-aliased edges.
// Neighbourhood of the source pixel E:
//        A1 B1 C1
//     A0  A  B  C  C4
//     D0  D  E  F  F4
//     G0  G  H  I  I4
//        G5 H5 I5
// Each of the four corners is evaluated by rotating the neighbourhood.
const FRAG_XBR = FRAG_HEAD + `
uniform float uScanlines;
const vec3 YUV = vec3(0.299, 0.587, 0.114);
float lum(vec3 c) { return dot(c, YUV); }
float df(vec3 a, vec3 b) {
  vec3 d = abs(a - b);
  // weighted YUV distance
  float y = abs(dot(a - b, vec3(0.299, 0.587, 0.114)));
  float u = abs(dot(a - b, vec3(-0.169, -0.331, 0.5)));
  float v = abs(dot(a - b, vec3(0.5, -0.419, -0.081)));
  return 48.0 * y + 7.0 * u + 6.0 * v;
}
bool eq(vec3 a, vec3 b) { return df(a, b) < 0.6; }

// returns blend amount for the corner pointing to I (bottom-right in the
// rotated frame) and sets px to the colour to blend in.
float corner(vec3 E, vec3 A, vec3 B, vec3 C, vec3 D, vec3 F, vec3 G, vec3 H, vec3 I,
             vec3 C4, vec3 F4, vec3 I4, vec3 G5, vec3 H5, vec3 I5, vec3 D0, vec3 G0, vec3 C1,
             vec2 fp, float aa, out vec3 px) {
  px = E;
  if (eq(E, F) || eq(E, H)) return 0.0;
  // xBR interpolation restriction (keeps detail like eyes and text intact)
  bool restr = (!eq(F, B) && !eq(F, C)) || (!eq(H, D) && !eq(H, G)) ||
               (eq(E, I) && ((!eq(F, F4) && !eq(F, I4)) || (!eq(H, H5) && !eq(H, I5)))) ||
               eq(E, G) || eq(E, C);
  if (!restr) return 0.0;
  float wd1 = df(E, C) + df(E, G) + df(I, H5) + df(I, F4) + 4.0 * df(H, F);
  float wd2 = df(H, D) + df(H, I5) + df(F, I4) + df(F, B) + 4.0 * df(E, I);
  if (wd1 >= wd2) return 0.0;
  px = (df(E, F) <= df(E, H)) ? F : H;
  // level 2: shallow / steep edges
  bool shallow = (2.0 * df(F, G) <= df(H, C)) && !eq(E, G) && !eq(D, G);
  bool steep   = (2.0 * df(H, C) <= df(F, G)) && !eq(E, C) && !eq(B, C);
  float a = smoothstep(1.5 - aa, 1.5 + aa, fp.x + fp.y);
  if (shallow) a = max(a, smoothstep(1.0 - aa, 1.0 + aa, fp.y + 0.5 * fp.x));
  if (steep)   a = max(a, smoothstep(1.0 - aa, 1.0 + aa, fp.x + 0.5 * fp.y));
  return a;
}

void main() {
  vec2 t = vUV * uTexSize;
  vec2 p = floor(t);
  vec2 fp = t - p;
  // anti-aliasing width in source-pixel units
  float aa = clamp(0.5 * uTexSize.x / uOutSize.x, 0.04, 0.5);

  vec3 A1 = T(p + vec2(-1.,-2.)), B1 = T(p + vec2(0.,-2.)), C1 = T(p + vec2(1.,-2.));
  vec3 A0 = T(p + vec2(-2.,-1.)), A = T(p + vec2(-1.,-1.)), B = T(p + vec2(0.,-1.)), C = T(p + vec2(1.,-1.)), C4 = T(p + vec2(2.,-1.));
  vec3 D0 = T(p + vec2(-2., 0.)), D = T(p + vec2(-1., 0.)), E = T(p),                F = T(p + vec2(1., 0.)), F4 = T(p + vec2(2., 0.));
  vec3 G0 = T(p + vec2(-2., 1.)), G = T(p + vec2(-1., 1.)), H = T(p + vec2(0., 1.)), I = T(p + vec2(1., 1.)), I4 = T(p + vec2(2., 1.));
  vec3 G5 = T(p + vec2(-1., 2.)), H5 = T(p + vec2(0., 2.)), I5 = T(p + vec2(1., 2.));

  vec3 col = E;
  vec3 px; float a;
  // bottom-right (towards I)
  a = corner(E, A, B, C, D, F, G, H, I, C4, F4, I4, G5, H5, I5, D0, G0, C1, fp, aa, px);
  col = mix(col, px, a);
  // bottom-left (towards G): mirror x
  a = corner(E, C, B, A, F, D, I, H, G, A0, D0, G0, I5, H5, G5, F4, I4, A1, vec2(1.0 - fp.x, fp.y), aa, px);
  col = mix(col, px, a);
  // top-right (towards C): mirror y
  a = corner(E, G, H, I, D, F, A, B, C, I4, F4, C4, A1, B1, C1, D0, A0, I5, vec2(fp.x, 1.0 - fp.y), aa, px);
  col = mix(col, px, a);
  // top-left (towards A): mirror both
  a = corner(E, I, H, G, F, D, C, B, A, G0, D0, A0, C1, B1, A1, F4, C4, G5, vec2(1.0 - fp.x, 1.0 - fp.y), aa, px);
  col = mix(col, px, a);

  if (uScanlines > 0.0) {
    float s = sin(fract(t.y) * 3.14159265);
    col *= mix(1.0, 0.72 + 0.28 * s, uScanlines);
    col *= 1.0 + 0.08 * uScanlines;
  }
  gl_FragColor = vec4(col, 1.0);
}`;

class Pre2Renderer {
  constructor(canvas) {
    this.canvas = canvas;
    const gl = canvas.getContext('webgl', { antialias: false, alpha: false, preserveDrawingBuffer: false });
    if (!gl) throw new Error('WebGL not available');
    this.gl = gl;
    this.texW = 320; this.texH = 200;
    this.filter = 'xbr';
    this.programs = {
      nearest: this._program(FRAG_NEAREST),
      sharp: this._program(FRAG_SHARP),
      xbr: this._program(FRAG_XBR),
    };
    const buf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, buf);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]), gl.STATIC_DRAW);
    this.tex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, this.tex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, this.texW, this.texH, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
    this.pending = null;
    this.raf = 0;
  }

  _program(frag) {
    const gl = this.gl;
    const sh = (type, src) => {
      const s = gl.createShader(type);
      gl.shaderSource(s, src);
      gl.compileShader(s);
      if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(s));
      return s;
    };
    const p = gl.createProgram();
    gl.attachShader(p, sh(gl.VERTEX_SHADER, VERT));
    gl.attachShader(p, sh(gl.FRAGMENT_SHADER, frag));
    gl.bindAttribLocation(p, 0, 'aPos');
    gl.linkProgram(p);
    if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(p));
    return {
      p,
      uTex: gl.getUniformLocation(p, 'uTex'),
      uTexSize: gl.getUniformLocation(p, 'uTexSize'),
      uOutSize: gl.getUniformLocation(p, 'uOutSize'),
      uScanlines: gl.getUniformLocation(p, 'uScanlines'),
    };
  }

  setFilter(name) { this.filter = name; this.draw(); }

  // Called from C with a view of the wasm heap; copy now, draw on next frame.
  upload(pixels, w, h) {
    const gl = this.gl;
    gl.bindTexture(gl.TEXTURE_2D, this.tex);
    if (w !== this.texW || h !== this.texH) {
      this.texW = w; this.texH = h;
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, w, h, 0, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
    } else {
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, w, h, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
    }
    if (!this.raf) this.raf = requestAnimationFrame(() => { this.raf = 0; this.draw(); });
  }

  resize() {
    const dpr = window.devicePixelRatio || 1;
    const r = this.canvas.getBoundingClientRect();
    const w = Math.max(1, Math.round(r.width * dpr));
    const h = Math.max(1, Math.round(r.height * dpr));
    if (this.canvas.width !== w || this.canvas.height !== h) {
      this.canvas.width = w; this.canvas.height = h;
    }
    this.draw();
  }

  draw() {
    const gl = this.gl;
    const crt = this.filter === 'xbr-crt';
    const prog = this.programs[crt ? 'xbr' : this.filter] || this.programs.xbr;
    gl.viewport(0, 0, this.canvas.width, this.canvas.height);
    gl.useProgram(prog.p);
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D, this.tex);
    gl.uniform1i(prog.uTex, 0);
    gl.uniform2f(prog.uTexSize, this.texW, this.texH);
    gl.uniform2f(prog.uOutSize, this.canvas.width, this.canvas.height);
    if (prog.uScanlines) gl.uniform1f(prog.uScanlines, crt ? 1.0 : 0.0);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);
    gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
  }
}

window.Pre2Renderer = Pre2Renderer;
