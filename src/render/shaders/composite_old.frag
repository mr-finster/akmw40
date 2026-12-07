#version 450
in vec2 vUV;
out vec4 oColor;
uniform sampler2D uCanvas;
uniform sampler2D uSprites;
uniform sampler2D uCanvasHi;
uniform float uHiScale;
uniform sampler2D uBackdrop;
uniform int uBdN;
uniform vec4 uBdLayer[20];
uniform vec4 uBdDrift[20];
uniform float uTime;
uniform vec4 uPhase;
uniform vec4 uWaterTint;
uniform vec4 uTint;
uniform vec4 uTintB;
uniform float uTintMix;
uniform vec4 uGradeMul;
uniform vec4 uGradeAdd;
uniform float uMegaDrive;
uniform float uField;
uniform vec4 uBolt;
uniform float uWaterY;
uniform int uWx;
uniform float uWxDensity;
uniform vec3 uWxA;
uniform vec3 uWxB;
uniform vec4 uBdMove[20];
uniform vec2 uBdCam;
uniform float uBdVertical;
uniform vec4 uView;
uniform vec2 uOrigin;
uniform vec2 uCanvasSize;
uniform float uLag;
#define CANVAS_H 224
uniform vec4 uLineDx[CANVAS_H / 4];
uniform float uDy;
uniform vec3 uFill;
uniform int uFx;
uniform float uStrength;
uniform float uShadowOld;
uniform vec4 uSprCells[9];
uniform float uEye;
uniform vec2 uPx;
uniform sampler2D uSky;
uniform float uSkyOn;
uniform vec4 uLight[2];
uniform vec4 uLightStep[2];
uniform vec4 uLightTile[2];
uniform float uVignette;

const float CONTENT = 128.0, HIGH = 64.0, FAR = 32.0, NOCAST = 4.0, FILL = 2.0, ALT = 1.0;
bool has(float a, float bit) { return mod(floor(a / bit), 2.0) == 1.0; }

vec2 gCanvasShift = vec2(0.0);
float lineDx(vec2 p) {
    int r = int(clamp(floor(p.y + uOrigin.y), 0.0, uCanvasSize.y - 1.0));
    return uLineDx[r / 4][r - 4 * (r / 4)];
}
vec2 canvasPos(vec2 p) {
    return p + uLag * vec2(lineDx(p), uDy) + uOrigin + gCanvasShift;
}
vec4 canvasAt(vec2 p) {
    ivec2 t = ivec2(floor(canvasPos(p)));
    if (t.x < 0 || t.y < 0 || float(t.x) >= uCanvasSize.x || float(t.y) >= uCanvasSize.y) return vec4(0.0);
    return texelFetch(uCanvas, t, 0);
}
vec4 hiAt(vec2 p) {
    ivec2 t = ivec2(floor(canvasPos(p) * uHiScale));
    ivec2 n = ivec2(uCanvasSize * uHiScale);
    t = clamp(t, ivec2(0), n - 1);
    return texelFetch(uCanvasHi, t, 0);
}
vec3 colourAt(vec2 p) { return hiAt(p).rgb; }
bool cutHi(vec4 h) { return uHiScale > 1.5 && h.a < 0.5; }
vec4 spriteAt(vec2 p) { return texture(uSprites, (p - uView.xy) / uView.zw); }
float alphaBits(vec4 c) { return floor(c.a * 255.0 + 0.5); }
float depthOf(float a) {
    if (!has(a, CONTENT)) return 1.0;
    if (has(a, FAR) || has(a, FILL)) return 1.0;
    if (has(a, HIGH)) return -0.3;
    return 0.0;
}
float notFar(vec2 p) {
    float a = alphaBits(canvasAt(p));
    return has(a, CONTENT) && !has(a, FAR) && (!has(a, NOCAST) || has(a, 8.0)) && !has(a, FILL) && !cutHi(hiAt(p)) ? 1.0 : 0.0;
}
bool sprNear(vec2 q) {
    vec2 c = clamp(floor(clamp(q - uView.xy, vec2(0.0), uView.zw) / 16.0), vec2(0.0), vec2(42.0, 11.0));
    int i = int(c.y) * 3 + int(c.x) / 16;
    int bits = int(uSprCells[i / 4][i - 4 * (i / 4)]);
    return ((bits >> (int(c.x) - 16 * (int(c.x) / 16))) & 1) != 0;
}
float casts(vec2 p) {
    int a = int(alphaBits(canvasAt(p)));
    if ((a & 0xA2) != 0x80 || (a & 0x0C) == 0x04) return 0.0;
    return uHiScale > 1.5 && hiAt(p).a < 0.5 ? 0.0 : 1.0;
}

vec3 mdLevel(vec3 v) {
    vec3 x = clamp(v * 255.0, 0.0, 255.0);
    vec3 l = 52.0 * vec3(greaterThan(x, vec3(26.0))) + 35.0 * vec3(greaterThan(x, vec3(69.5))) +
             29.0 * vec3(greaterThan(x, vec3(101.5))) + 28.0 * vec3(greaterThan(x, vec3(130.0))) +
             28.0 * vec3(greaterThan(x, vec3(158.0))) + 34.0 * vec3(greaterThan(x, vec3(189.0))) +
             49.0 * vec3(greaterThan(x, vec3(230.5)));
    return l / 255.0;
}

vec3 mdIndex(vec3 v) {
    vec3 x = clamp(v * 255.0, 0.0, 255.0);
    return vec3(greaterThan(x, vec3(26.0))) + vec3(greaterThan(x, vec3(69.5))) + vec3(greaterThan(x, vec3(101.5))) +
           vec3(greaterThan(x, vec3(130.0))) + vec3(greaterThan(x, vec3(158.0))) + vec3(greaterThan(x, vec3(189.0))) +
           vec3(greaterThan(x, vec3(230.5)));
}
float mdOf(float i) {
    float L[8] = float[8](0.0, 52.0, 87.0, 116.0, 144.0, 172.0, 206.0, 255.0);
    return L[int(clamp(i, 0.0, 7.0))] / 255.0;
}
vec3 mdFrom(vec3 i) { return vec3(mdOf(i.x), mdOf(i.y), mdOf(i.z)); }

float wrap(float x, float n) {
    float r = mod(x, n);
    if (r >= n) r -= n;
    if (r < 0.0) r += n;
    return r;
}

bool seaRow(vec4 L, vec4 M, float row, out vec3 t0, out vec3 t1) {
    t0 = t1 = vec3(0.0);
    if (mod(floor(M.z / 2048.0), 2.0) != 1.0) return false;
    t0 = texelFetch(uBackdrop, ivec2(0, int(L.x + row)), 0).rgb;
    t1 = texelFetch(uBackdrop, ivec2(1, int(L.x + row)), 0).rgb;
    return t0 != t1;
}
vec3 seaPick(vec2 p, float row, vec3 t0, vec3 t1) {
    return mod(floor(p.x) + floor(p.y) + row, 2.0) == 0.0 ? t0 : t1;
}
vec3 waterAt(vec2 p, float own) {
    for (int j = 0; j < 20; j++) {
        if (j >= uBdN) break;
        vec4 L = uBdLayer[j], M = uBdMove[j];
        if (M.w == 0.0 || M.w == own || mod(M.z, 2.0) != 1.0) continue;
        float y = clamp(floor(p.y - L.w - clamp(uBdCam.y * M.y, -24.0, 24.0)), 0.0, L.z - 1.0);
        float x = wrap(floor(p.x + uBdCam.x * M.x), L.y);
        vec3 t0, t1;
        if (seaRow(L, M, y, t0, t1)) return seaPick(p, y, t0, t1);
        return texelFetch(uBackdrop, ivec2(int(x), int(L.x + y)), 0).rgb;
    }
    return vec3(-1.0);
}

float layerRow(float y, vec4 L, vec4 M) {
    if (mod(M.z, 2.0) == 1.0) y = clamp(y, 0.0, L.z - 1.0);
    if (mod(floor(M.z / 2.0), 2.0) == 1.0) y = wrap(y, L.z);
    if (mod(floor(M.z / 4.0), 2.0) == 1.0 && y >= L.z) y = L.z - 1.0;
    return y < 0.0 || y >= L.z ? -1.0 : y;
}
float gPxH = 0.0;
vec3 gBdL, gBdR;
float gBdW = 0.0;
bool gBdBlend = false;
bool gOnSky = false;
vec3 gS0, gS1;
bool skyHole(vec3 c, vec4 M) {
    return gOnSky && gS0 != gS1 && mod(floor(M.z / 1024.0), 2.0) == 1.0 && (c == gS0 || c == gS1);
}
vec3 backdropAt(vec2 p, vec3 under, bool alt, bool wet) {
    vec3 col = under;
    vec3 colR = under;
    float w = 0.0;
    gOnSky = false;
    for (int i = 0; i < 20; i++) {
        if (i >= uBdN) break;
        vec4 L = uBdLayer[i], M = uBdMove[i], D = uBdDrift[i];
        if (p.y < uBdVertical && mod(floor(M.z / 8.0), 2.0) == 1.0) continue;
        if (M.w == 1.0 && wet) continue;
        if (M.w == 2.0 && !wet) continue;
        if (M.w == 3.0 && alt) continue;
        if (M.w == 4.0 && !alt) continue;
        float vy = uBdCam.y * M.y;
        if (mod(floor(M.z / 2.0), 2.0) == 0.0) vy = clamp(vy, -24.0, 24.0);
        float yc = p.y - L.w - vy - D.y;
        if (mod(floor(M.z / 256.0), 2.0) == 1.0 && uWaterY < 4096.0) yc -= max(0.0, uWaterY + 56.0 - L.w);
        float y = floor(yc);
        float sway = mod(floor(M.z / 16.0), 2.0) == 1.0 ? floor(1.5 * sin(y * 0.35 + uPhase.x) + 0.5) : 0.0;
        float xc = p.x + uBdCam.x * M.x - D.x + sway;
        float x = floor(xc);
        if (mod(M.z, 2.0) == 1.0) y = clamp(y, 0.0, L.z - 1.0);
        if (mod(floor(M.z / 2.0), 2.0) == 1.0) y = wrap(y, L.z);
        if (mod(floor(M.z / 4.0), 2.0) == 1.0 && y >= L.z) y = L.z - 1.0;
        if (float(i) == uBolt.w) {
            float bx = wrap(x - uBolt.x, L.y), by = y - uBolt.y;
            if (bx < 4.0 && by >= 0.0 && by < uBolt.z) {
                float sy = mod(by, 8.0);
                bool on = sy < 6.0 ? bx == 3.0 - floor(sy / 2.0) : (sy == 6.0 ? (bx == 1.0 || bx == 2.0) : bx >= 2.0);
                if (on) { col = colR = vec3(1.0, 1.0, 0.0); gOnSky = false; continue; }
            }
        }
        if (y < 0.0 || y >= L.z) continue;
        vec3 h0, h1;
        bool held = seaRow(L, M, y, h0, h1);
        float hw = 0.5 * uPhase.y;
        if (!held && D.z > 0.5 && hw > 0.0 && uPhase.w > 0.5 && floor(xc - hw) != floor(xc + hw) &&
            mod(floor(M.z / 32.0), 2.0) == 0.0 && mod(floor(M.z / 512.0), 2.0) == 0.0) {
            float xr = floor(xc + hw);
            float wr = (xc + hw - xr) / (2.0 * hw);
            vec4 cl = texelFetch(uBackdrop, ivec2(int(wrap(xr - 1.0, L.y)), int(L.x + y)), 0);
            vec4 cr = texelFetch(uBackdrop, ivec2(int(wrap(xr, L.y)), int(L.x + y)), 0);
            if (cl.a > 0.5 && skyHole(cl.rgb, M)) cl.a = 0.0;
            if (cr.a > 0.5 && skyHole(cr.rgb, M)) cr.a = 0.0;
            if (w > 0.0) { col = mix(col, colR, w); colR = col; }
            if (cl.a > 0.5) col = cl.rgb;
            if (cr.a > 0.5) colR = cr.rgb;
            if (cl.a > 0.5 || cr.a > 0.5) gOnSky = false;
            w = wr;
            continue;
        }
        float hv = 0.5 * gPxH;
        if (!held && D.w > 0.5 && hv > 0.0 && uPhase.w > 0.5 && floor(yc - hv) != floor(yc + hv) &&
            mod(floor(M.z / 16.0), 2.0) == 0.0 && mod(floor(M.z / 32.0), 2.0) == 0.0 && mod(floor(M.z / 512.0), 2.0) == 0.0) {
            float yb = floor(yc + hv);
            float wb = (yc + hv - yb) / (2.0 * hv);
            float ra = layerRow(yb - 1.0, L, M), rb = layerRow(yb, L, M);
            int xi = int(wrap(x, L.y));
            vec4 ca = ra >= 0.0 ? texelFetch(uBackdrop, ivec2(xi, int(L.x + ra)), 0) : vec4(0.0);
            vec4 cb = rb >= 0.0 ? texelFetch(uBackdrop, ivec2(xi, int(L.x + rb)), 0) : vec4(0.0);
            if (ca.a > 0.5 && skyHole(ca.rgb, M)) ca.a = 0.0;
            if (cb.a > 0.5 && skyHole(cb.rgb, M)) cb.a = 0.0;
            if (w > 0.0) { col = mix(col, colR, w); colR = col; }
            if (ca.a > 0.5) col = ca.rgb;
            if (cb.a > 0.5) colR = cb.rgb;
            if (ca.a > 0.5 || cb.a > 0.5) gOnSky = false;
            w = wb;
            continue;
        }
        x = wrap(x, L.y);
        vec4 c = texelFetch(uBackdrop, ivec2(int(x), int(L.x + y)), 0);
        if (held) c.rgb = seaPick(p, y, h0, h1);
        if (c.a > 0.5 && skyHole(c.rgb, M)) continue;
        if (c.a > 0.5) {
            if (mod(floor(M.z / 512.0), 2.0) == 1.0) {
                vec3 wa = waterAt(p, M.w);
                col = colR = wa.x >= 0.0 ? wa : c.rgb;
            } else if (mod(floor(M.z / 32.0), 2.0) == 1.0) {
                float k = 0.4 + 0.3 * dot(c.rgb, vec3(0.5, 0.4, 0.1)) / 0.6;
                col = mdLevel(col * k);
                colR = mdLevel(colR * k);
            } else {
                col = colR = c.rgb;
            }
            gOnSky = mod(M.z, 2.0) == 1.0 && M.x == 0.0 && M.y == 0.0 && D.z < 0.5 && w == 0.0 && mod(floor(M.z / 32.0), 2.0) == 0.0 &&
                     mod(floor(M.z / 512.0), 2.0) == 0.0;
            if (gOnSky) {
                gS0 = c.rgb;
                gS1 = texelFetch(uBackdrop, ivec2(int(wrap(x + 1.0, L.y)), int(L.x + y)), 0).rgb;
            }
        }
    }
    gBdBlend = w > 0.0 && col != colR;
    gBdL = col, gBdR = colR, gBdW = w;
    return gBdBlend ? mix(col, colR, w) : col;
}

vec3 timeOfDay(vec3 c) {
    if (uGradeMul.a < 0.5) return c;
    vec3 g = clamp(c * uGradeMul.rgb + uGradeAdd.rgb, 0.0, 1.0);
    return mdLevel(g);
}

vec3 megaDrive(vec3 col, vec2 p, bool backdrop, bool sprite) {
    if (!backdrop) gBdBlend = false;
    if (uMegaDrive < 0.5) return col;
    if (backdrop) {
        if (gBdBlend && col == mix(gBdL, gBdR, gBdW)) return mix(timeOfDay(mdLevel(gBdL)), timeOfDay(mdLevel(gBdR)), gBdW);
        gBdBlend = false;
        return timeOfDay(mdLevel(col));
    }
    bool tinted = min(col.r, min(col.g, col.b)) < 0.92;
    vec3 a = tinted ? mix(col, uTint.rgb, uTint.a) : col;
    a = mdLevel(a);
    if (uTintMix > 0.0) {
        vec3 b = tinted ? mix(col, uTintB.rgb, uTintB.a) : col;
        b = mdLevel(b);
        ivec2 q = ivec2(mod(floor(p), 4.0));
        int bm[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
        if ((float(bm[q.y * 4 + q.x]) + 0.5) / 16.0 < uTintMix) a = b;
    }
    return sprite ? a : timeOfDay(a);
}

vec3 lightUp(vec3 c, vec2 p, bool far) {
    if (uMegaDrive < 0.5) return c;
    vec3 lv = vec3(0.0);
    vec2 a = floor(p * uHiScale);
    vec2 g = (a + 0.5) / uHiScale;
    bool odd = mod(a.x + a.y, 2.0) == 1.0;
    for (int i = 0; i < 2; i++) {
        vec4 L = uLight[i], S = uLightStep[i];
        if (L.z <= 0.0 || S.a <= 0.0 || (!far && uLightTile[i].x <= 0.0)) continue;
        float q = length((g - L.xy) / L.zw);
        if (q >= 1.0) continue;
        float kc = (1.0 - q) * 4.0;
        float k = floor(kc) + 1.0;
        if (far && fract(kc) < 0.5 && odd) k -= 1.0;
        k = max(0.0, k - (4.0 - S.a));
        if (!far) k = floor(k * uLightTile[i].x);
        lv += k * S.rgb;
    }
    lv = floor(lv + 0.25);
    if (lv == vec3(0.0)) return c;
    gBdBlend = false;
    return mdFrom(min(mdIndex(c) + lv, vec3(7.0)));
}

float mdDither(float v, float thr) {
    float L[8] = float[8](0.0, 52.0, 87.0, 116.0, 144.0, 172.0, 206.0, 255.0);
    float x = clamp(v * 255.0, 0.0, 255.0);
    float lo = 0.0, hi = 0.0;
    for (int i = 0; i < 7; i++)
        if (x >= L[i]) { lo = L[i]; hi = L[i + 1]; }
    if (x >= 255.0) return 1.0;
    return ((x - lo) / (hi - lo) > thr ? hi : lo) / 255.0;
}
vec3 vignette(vec3 c, vec2 p) {
    if (uVignette <= 0.0 || uMegaDrive < 0.5) return c;
    float wl = -uView.x, wr = uView.x + uView.z - 256.0;
    float t = p.x < 0.0 ? (wl > 0.0 ? -p.x / wl : 0.0) : p.x >= 256.0 ? (wr > 0.0 ? (p.x - 256.0) / wr : 0.0) : 0.0;
    if (t <= 0.0) return c;
    vec2 b = mod(floor(p * uHiScale), 2.0);
    float thr = b.x == 0.0 ? (b.y == 0.0 ? 0.125 : 0.625) : (b.y == 0.0 ? 0.875 : 0.375);
    vec3 v = c * (1.0 - uVignette * min(t, 1.0));
    gBdBlend = false;
    return vec3(mdDither(v.r, thr), mdDither(v.g, thr), mdDither(v.b, thr));
}

float hash1(float a, float b) { return fract(sin(a * 127.1 + b * 311.7) * 43758.5453); }

vec4 weather(vec2 p) {
    if (uWx == 0) return vec4(0.0);
    if (uWx == 2 && p.y < uWaterY) return vec4(0.0);
    vec2 q = vec2(p.x + uBdCam.x * 0.8, p.y);
    if (uWx == 4) {
        float y = p.y + floor(1.5 * sin(q.x * 0.11 + uTime * 0.05) + 0.5);
        if (y < 120.0) return vec4(0.0);
        ivec2 c = ivec2(floor(p));
        bool odd = ((c.x + c.y) & 1) == 1;
        if (y < 124.0) return odd ? vec4(uWxA, 1.0) : vec4(0.0);
        if (y < 148.0) return vec4(uWxA, 1.0);
        if (y < 152.0) return vec4(odd ? uWxB : uWxA, 1.0);
        return vec4(uWxB, 1.0);
    }
    float col = floor(q.x / 24.0);
    float h1 = hash1(col, 1.0), h2 = hash1(col, 2.0), h3 = hash1(col, 3.0);
    if (h1 > uWxDensity) return vec4(0.0);
    float period = 230.0;
    float speed = (uWx == 3 ? 0.25 : 0.45) * (0.7 + 0.6 * h3);
    float dir = uWx == 3 ? 1.0 : -1.0;
    float py = mod(p.y + 24.0 - (h2 * period + dir * uTime * speed), period);
    float sway = floor((uWx == 3 ? 4.0 : 2.0) * sin(uTime * 0.04 + h1 * 40.0 + py * 0.05) + 0.5);
    float px = q.x - (col * 24.0 + 4.0 + floor(h3 * 14.0) + sway);
    ivec2 c = ivec2(floor(px), floor(py));
    if (uWx == 1) {
        if (c.x < 0 || c.y < 0 || c.x > 1 || c.y > 1) return vec4(0.0);
        if (p.y < 40.0 + 40.0 * h2) return vec4(0.0);
        return vec4(mod(floor(uTime / 6.0 + h1 * 10.0), 2.0) == 0.0 ? uWxA : uWxB, 1.0);
    }
    if (uWx == 2) {
        if (c.x < 0 || c.y < 0 || c.x > 3 || c.y > 3) return vec4(0.0);
        bool corner = (c.x == 0 || c.x == 3) && (c.y == 0 || c.y == 3);
        bool inside = c.x > 0 && c.x < 3 && c.y > 0 && c.y < 3;
        if (corner) return vec4(0.0);
        if (c.x == 1 && c.y == 1) return vec4(uWxB, 1.0);
        if (inside) return vec4(0.0);
        return vec4(uWxA, 1.0);
    }
    bool tip = mod(floor(uTime / 20.0 + h1 * 7.0), 2.0) == 0.0;
    if (c.y == 0 && c.x >= (tip ? 1 : 0) && c.x <= (tip ? 2 : 1)) return vec4(uWxB, 1.0);
    if (c.y == 1 && c.x >= 0 && c.x <= 2) return vec4(uWxA, 1.0);
    return vec4(0.0);
}

float skyDistance(vec2 p) {
    if (uSkyOn < 0.5) return 99.0;
    if (uFill.b > max(uFill.r, uFill.g) + 0.15) return 99.0;
    if (dot(uFill, vec3(0.3, 0.59, 0.11)) > 0.35) return 99.0;
    ivec2 t = clamp(ivec2(floor(canvasPos(p))), ivec2(0), ivec2(uCanvasSize) - 1);
    return floor(texelFetch(uSky, t, 0).r * 255.0 + 0.5);
}

vec3 shade(vec2 p, float eye) {
    gBdBlend = false;
    float wave = 0.0;
    if (p.y >= uWaterY + 8.0) wave = floor(1.5 * sin(floor(p.y) * 0.35 + uPhase.x) + 0.5);
    float k = 2.5 * uStrength * eye;
    vec4 c = canvasAt(p);
    float a = alphaBits(c);
    vec2 at = p;
    if (eye != 0.0) {
        float d = depthOf(a);
        if (d != 0.0) {
            vec4 c2 = canvasAt(p - vec2(k * d, 0.0));
            float a2 = alphaBits(c2);
            if (depthOf(a2) == d) { c = c2; a = a2; at = p - vec2(k * d, 0.0); }
        }
    }
    if (wave != 0.0 && (has(a, FILL) || has(a, FAR))) {
        vec2 bp = at + vec2(wave, 0.0);
        float ab = alphaBits(canvasAt(bp));
        if (has(ab, FILL) || has(ab, FAR)) { at = bp; c = canvasAt(bp); a = ab; }
    }
    vec4 hi = hiAt(at);
    if (has(a, CONTENT) && cutHi(hi)) a = 0.0;
    vec3 col = has(a, CONTENT) ? hi.rgb : uFill;
    bool poolWater = has(a, CONTENT) && has(a, FAR) && has(a, FILL);
    if (uBdN > 0 && (!has(a, CONTENT) || has(a, FAR)) && !(poolWater && !has(a, ALT))) {
        bool alt = has(a, CONTENT) && has(a, ALT);
        bool wet = p.y >= uWaterY;
        if (wet && p.y < uWaterY + 8.0 && has(a, CONTENT) && has(a, FAR) && !alt) wet = false;
        col = backdropAt(p - vec2(k * 0.5 - wave, 0.0), col, alt, wet);
        if (!alt && uMegaDrive > 0.5) {
            float sd = skyDistance(p);
            if (sd < 99.0) {
                float t = clamp((sd - 4.0) / 18.0, 0.0, 1.0);
                vec2 b = mod(floor(p), 2.0);
                float thr = b.x == 0.0 ? (b.y == 0.0 ? 0.125 : 0.625) : (b.y == 0.0 ? 0.875 : 0.375);
                if (t < thr) col = uFill;
            }
        }
        vec4 w = weather(p - vec2(k * 0.3, 0.0));
        if (w.a > 0.5) col = w.rgb;
        if (has(a, CONTENT) && has(a, FAR) && has(a, NOCAST) && has(a, 8.0)) col = mix(col, colourAt(at), 0.42);

    }
    vec2 sp = p + vec2(k * 0.6, 0.0);
    vec4 s = spriteAt(sp);
    bool spriteShown = s.a > 0.5 && !(has(a, HIGH));
    if (!spriteShown && uWaterTint.a > 0.0 && p.y >= uWaterY - 2.0 && (!has(a, CONTENT) || has(a, FAR) || has(a, FILL)))
        col = mix(col, uWaterTint.rgb, uWaterTint.a);
    if (spriteShown) { col = s.rgb; gBdBlend = false; }
    bool behind = !spriteShown && (!has(a, CONTENT) || has(a, FAR) || has(a, FILL));
    bool item = !spriteShown && has(a, CONTENT) && !has(a, FAR) && !has(a, FILL) && has(a, NOCAST) && has(a, 8.0);
    if (!spriteShown && has(a, CONTENT) && !has(a, FAR) && !has(a, FILL) && has(a, NOCAST) && has(a, ALT)) return col;
    if (!behind && !spriteShown && !item && uMegaDrive > 0.5 && min(col.r, min(col.g, col.b)) < 0.92) col *= uField;
    if (item && max(col.r, max(col.g, col.b)) < 0.02) return col;
    if (spriteShown && max(col.r, max(col.g, col.b)) < 0.02) return col;
    if (uFx == 0) {
        vec3 md = megaDrive(col, p, behind, spriteShown || item);
        return spriteShown || item ? md : vignette(lightUp(md, p, behind), p);
    }

    if (!spriteShown && (!has(a, CONTENT) || has(a, FAR) || has(a, FILL)) && !poolWater) {
        vec2 L = vec2(3.0, 3.0) * uStrength;
        float caster;
        if (uShadowOld > 0.5) {
            caster = max(notFar(p - L), step(0.5, spriteAt(sp - L).a));
            for (int k = 1; k <= 2; k++) {
                float above = step(0.5, spriteAt(sp - vec2(0.0, float(k))).a);
                float below = max(notFar(p + vec2(0.0, 1.0)), notFar(p + vec2(0.0, 2.0)));
                caster = max(caster, above * below);
            }
        } else {
            caster = casts(p - L);
            if (caster < 0.5 && sprNear(sp)) {
                caster = step(0.5, spriteAt(sp - L).a);
                if (caster < 0.5 && max(spriteAt(sp - vec2(0.0, 1.0)).a, spriteAt(sp - vec2(0.0, 2.0)).a) >= 0.5)
                    caster = max(casts(p + vec2(0.0, 1.0)), casts(p + vec2(0.0, 2.0)));
            }
        }
        col *= 1.0 - 0.36 * caster;
    }
    vec3 md = megaDrive(col, p, behind, spriteShown || item);
    return spriteShown || item ? md : vignette(lightUp(md, p, behind), p);
}

bool sameCanvas(vec2 p, vec2 a, vec2 b) {
    gCanvasShift = a;
    vec4 ca = canvasAt(p);
    vec4 ha = hiAt(p);
    gCanvasShift = b;
    vec4 cb = canvasAt(p);
    vec4 hb = hiAt(p);
    gCanvasShift = vec2(0.0);
    return ca == cb && ha == hb;
}

void main() {
    vec2 p = uView.xy + vUV * uView.zw;
    float pxh = abs(dFdy(p.y));
    gPxH = pxh;
    if (uFx == 2) {
        vec3 l = shade(p, -1.0), r = shade(p, 1.0);
        oColor = vec4(dot(l, vec3(0.299, 0.587, 0.114)), r.g, r.b, 1.0);
        return;
    }
    float hw = 0.5 * uPhase.y;
    float x0 = 0.0, x1 = 0.0, wx = 0.0, y0 = 0.0, y1 = 0.0, wy = 0.0;
    if (uPhase.z > 0.5 && hw > 0.0) {
        float h = uHiScale;
        vec2 cc = canvasPos(p);
        if (lineDx(p) != 0.0) {
            float fr = floor((cc.x + hw) * h);
            if (floor((cc.x - hw) * h) != fr) {
                float e = fr / h;
                wx = (cc.x + hw - e) / (2.0 * hw);
                x0 = 0.5 * (cc.x - hw + e) - cc.x;
                x1 = 0.5 * (e + cc.x + hw) - cc.x;
            }
        }
        float hv = 0.5 * pxh;
        if (uDy != 0.0 && hv > 0.0) {
            float fr = floor((cc.y + hv) * h);
            if (floor((cc.y - hv) * h) != fr) {
                float e = fr / h;
                wy = (cc.y + hv - e) / (2.0 * hv);
                y0 = 0.5 * (cc.y - hv + e) - cc.y;
                y1 = 0.5 * (e + cc.y + hv) - cc.y;
            }
        }
        if (wx > 0.0 && sameCanvas(p, vec2(x0, 0.0), vec2(x1, 0.0))) wx = 0.0;
        if (wy > 0.0 && sameCanvas(p, vec2(0.0, y0), vec2(0.0, y1))) wy = 0.0;
    }
    int nx = wx > 0.0 ? 2 : 1, n = nx * (wy > 0.0 ? 2 : 1);
    vec3 c = vec3(0.0);
    for (int k = 0; k < n; k++) {
        int i = k - nx * (k / nx), j = k / nx;
        float w = (nx == 2 ? (i == 0 ? 1.0 - wx : wx) : 1.0) * (n > nx ? (j == 0 ? 1.0 - wy : wy) : 1.0);
        gCanvasShift = vec2(i == 0 ? x0 : x1, j == 0 ? y0 : y1);
        vec3 ci = shade(p, uEye);
        if (uMegaDrive > 0.5 && !gBdBlend) ci = mdLevel(ci);
        c += w * ci;
    }
    oColor = vec4(c, 1.0);
}
