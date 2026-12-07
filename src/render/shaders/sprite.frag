#version 450
in vec2 vUV;
in vec2 vPos;
in float vAlpha;
in vec2 vBase;
out vec4 oColor;
uniform sampler2D uAtlas;
uniform sampler2D uRaw;
uniform float uAtlasScale;
uniform float uClipX;
uniform float uSpriteFx;
uniform vec4 uSteady;

const float DAC[8] = float[8](0.0, 52.0, 87.0, 116.0, 144.0, 172.0, 206.0, 255.0);

int lv(float v) {
    float x = v * 255.0;
    int best = 0;
    for (int i = 1; i < 8; i++)
        if (abs(DAC[i] - x) < abs(DAC[best] - x)) best = i;
    return best;
}
ivec3 levels(vec3 c) { return ivec3(lv(c.r), lv(c.g), lv(c.b)); }
vec3 colour(ivec3 m) { return vec3(DAC[m.r], DAC[m.g], DAC[m.b]) / 255.0; }
float luma(ivec3 m) { return 0.299 * DAC[m.r] + 0.587 * DAC[m.g] + 0.114 * DAC[m.b]; }

ivec3 warm(ivec3 m) {
    int top = max(m.r, max(m.g, m.b));
    if (top < 7) {
        int r = (m.r > 0 || (m.g == 0 && m.b == 0)) ? min(7, m.r + 1) : 0;
        int g = (m.g > 0 || (m.r == 0 && m.b == 0)) ? min(7, m.g + 1) : 0;
        return ivec3(r, g, m.b);
    }
    if (m.r == 7 && m.g == 7) return ivec3(7, 7, min(7, m.b + 1));
    return ivec3(min(7, m.r + 1), min(7, m.g + 1), m.b);
}
ivec3 cool(ivec3 m) {
    if (max(m.r, max(m.g, m.b)) <= 1) return m;
    int b = m.b > max(m.r, m.g) ? max(0, m.b - 1) : m.b;
    return ivec3(max(0, m.r - 1), max(0, m.g - 1), b);
}

bool flashing(vec4 c) { return uSteady.a > 0.5 && c.a > 0.5 && c.a < 0.999; }
vec4 judged(vec4 c) { return flashing(c) ? vec4(uSteady.rgb, 1.0) : c; }

ivec2 G;
ivec2 T0;
ivec2 R;
vec4 me;
vec4 at(int dx, int dy) {
    ivec2 q = R + ivec2(dx, dy);
    ivec2 n = textureSize(uRaw, 0);
    if (q.x < 0 || q.y < 0 || q.x >= n.x || q.y >= n.y) return vec4(0.0);
    return judged(texelFetch(uRaw, q, 0));
}
vec3 ownAt(int dx, int dy) {
    ivec2 q = R + ivec2(dx, dy);
    ivec2 n = textureSize(uRaw, 0);
    if (q.x < 0 || q.y < 0 || q.x >= n.x || q.y >= n.y) return vec3(0.0);
    return texelFetch(uRaw, q, 0).rgb;
}
bool inTile(int dx, int dy) {
    ivec2 q = R + ivec2(dx, dy);
    ivec2 n = textureSize(uRaw, 0);
    return q.x >= 0 && q.y >= 0 && q.x < n.x && q.y < n.y;
}
bool here(vec4 c) { return c.a > 0.5; }
bool same(vec4 a, vec4 b) { return here(a) && here(b) && all(lessThan(abs(a.rgb - b.rgb), vec3(0.01))); }
bool isOutline(vec4 c) { ivec3 m = levels(c.rgb); return here(c) && max(m.r, max(m.g, m.b)) <= 1; }

vec4 pass16(vec4 c) {
    vec3 ca = c.rgb;
    c = judged(c);
    me = c;
    vec4 u = at(0, -1), d = at(0, 1), l = at(-1, 0), r = at(1, 0);
    if (here(u) && here(d) && here(l) && here(r) && same(u, d) && same(u, l) && same(u, r) && !same(u, c) &&
        (isOutline(c) || isOutline(u))) {
        vec4 a1 = at(-1, -1), a2 = at(1, -1), a3 = at(-1, 1), a4 = at(1, 1);
        if (same(a1, c) && same(a2, c) && same(a3, c) && same(a4, c)) {
            ivec3 m1 = levels(ca), m2 = levels(ownAt(0, -1));
            return vec4(colour((m1 + m2 + ivec3(1)) / 2), 1.0);
        }
    }
    if (!isOutline(c)) {
        vec4 n4[4] = vec4[4](u, d, l, r);
        ivec2 o4[4] = ivec2[4](ivec2(0, -1), ivec2(0, 1), ivec2(-1, 0), ivec2(1, 0));
        for (int i = 0; i < 4; i++) {
            vec4 x = n4[i];
            if (!here(x) || isOutline(x) || same(x, c)) continue;
            int k = 0, ol = 0;
            for (int j = 0; j < 4; j++) {
                if (same(n4[j], x)) k++;
                else if (isOutline(n4[j]) || !here(n4[j])) ol++;
            }
            if (k < 2 || k + ol < 3 || abs(luma(levels(x.rgb)) - luma(levels(c.rgb))) > 90.0) continue;
            vec4 a1 = at(-1, -1), a2 = at(1, -1), a3 = at(-1, 1), a4 = at(1, 1);
            if (same(a1, c) || same(a2, c) || same(a3, c) || same(a4, c)) {
                ivec3 m1 = levels(ca), m2 = levels(ownAt(o4[i].x, o4[i].y));
                return vec4(colour((m1 + m2 + ivec3(1)) / 2), 1.0);
            }
        }
    }
    ivec3 m = levels(c.rgb), ma = levels(ca);
    if (isOutline(c)) {
        bool outer = !here(u) || !here(d) || !here(l) || !here(r) || !here(at(-1, -1)) || !here(at(1, -1)) ||
                     !here(at(-1, 1)) || !here(at(1, 1));
        if (outer) return vec4(ca, 1.0);
        {
            ivec2 dirs[4] = ivec2[4](ivec2(0, 1), ivec2(1, 0), ivec2(0, -1), ivec2(-1, 0));
            for (int i = 0; i < 4; i++) {
                ivec2 v = dirs[i];
                vec4 nb = at(v.x, v.y), op = at(-v.x, -v.y), b2 = at(-2 * v.x, -2 * v.y);
                if (!here(nb) || isOutline(nb) || !isOutline(op)) continue;
                if (!isOutline(at(v.y, v.x)) || !isOutline(at(-v.y, -v.x))) continue;
                if (here(b2) && !isOutline(b2)) continue;
                ivec3 mo = levels(ca), mb = levels(ownAt(v.x, v.y));
                ivec3 mix2 = i < 2 ? (mo + mb + ivec3(1)) / 2 : (mo * 2 + mb + ivec3(1)) / 3;
                return vec4(colour(mix2), 1.0);
            }
        }
        {
            vec4 lr[2] = vec4[2](l, u), ot[2] = vec4[2](r, d), e1[2] = vec4[2](u, l), e2[2] = vec4[2](d, r);
            ivec2 lo[2] = ivec2[2](ivec2(-1, 0), ivec2(0, -1));
            for (int i = 0; i < 2; i++) {
                if (!same(lr[i], ot[i]) || isOutline(lr[i]) || !isOutline(e1[i]) || !isOutline(e2[i])) continue;
                ivec3 mf = levels(lr[i].rgb);
                if (luma(mf) >= 200.0) continue;
                ivec3 dk = mf / 2;
                if (max(dk.r, max(dk.g, dk.b)) <= 1) continue;
                return vec4(colour(levels(ownAt(lo[i].x, lo[i].y)) / 2), 1.0);
            }
        }
        return vec4(ca, 1.0);
    }
    vec4 ul = at(-1, -1), ur = at(1, -1), dl = at(-1, 1), dr = at(1, 1);
    bool body = (same(c, r) && same(c, d) && same(c, dr)) || (same(c, l) && same(c, d) && same(c, dl)) ||
                (same(c, r) && same(c, u) && same(c, ur)) || (same(c, l) && same(c, u) && same(c, ul));
    if (luma(m) >= 200.0) {
        if (!body) return vec4(ca, 1.0);
        bool thickV = same(c, u) && same(c, at(0, -2)), thickH = same(c, l) && same(c, at(-2, 0));
        bool downEdge = !same(c, d) && d.a > 0.5 && thickV, rightEdge = !same(c, r) && r.a > 0.5 && thickH;
        if (downEdge || rightEdge) {
            ivec2 dirs[4] = ivec2[4](ivec2(0, -1), ivec2(-1, 0), ivec2(0, 1), ivec2(1, 0));
            bool inside = true;
            for (int i = 0; i < 4 && inside; i++) {
                bool hit = false;
                for (int k = 1; k <= 16; k++) {
                    vec4 q = at(dirs[i].x * k, dirs[i].y * k);
                    if (!here(q)) break;
                    if (!same(q, c)) { hit = true; break; }
                }
                inside = hit;
            }
            if (inside) return vec4(colour(max(ma - ivec3(1), ivec3(0))), 1.0);
        }
        return vec4(ca, 1.0);
    }
    if (!body) return vec4(ca, 1.0);
    if (m == ivec3(7, 5, 0)) {
        int n = 0, wh = 0;
        ivec2 o = T0 - G;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                vec4 q = at(o.x + x, o.y + y);
                if (same(c, q)) n++;
                else if (here(q) && levels(q.rgb) == ivec3(7)) wh++;
            }
        if (n < 28 && wh < 16) return vec4(ca, 1.0);
    }
    if (!same(c, u)) {
        bool rim = !here(u) || isOutline(u);
        bool runL = !inTile(-1, 0) || (same(c, l) && !same(c, ul));
        bool runR = !inTile(1, 0) || (same(c, r) && !same(c, ur));
        if (rim && runL && runR && same(c, d) && same(c, at(0, 2))) return vec4(colour(warm(warm(ma))), 1.0);
        return vec4(colour(warm(ma)), 1.0);
    }
    bool deep = same(c, u) && same(c, at(0, -2));
    if (!same(c, d)) {
        bool corner = isOutline(d) && ((isOutline(l) && inTile(-1, 0)) || (isOutline(r) && inTile(1, 0)));
        if ((deep && same(c, at(0, -3))) || (corner && same(c, u))) return vec4(colour(cool(cool(ma))), 1.0);
        return vec4(colour(cool(ma)), 1.0);
    }
    if (deep && inTile(0, 2) && !same(c, at(0, 2)) && (same(d, at(-1, 1)) || same(d, at(1, 1))))
        return vec4(colour(cool(ma)), 1.0);
    return vec4(ca, 1.0);
}

vec4 checkerFill(vec4 c) {
    me = c;
    bool hole = !here(c);
    if (!hole && !isOutline(c)) return c;
    vec4 n4[4] = vec4[4](at(0, -1), at(0, 1), at(-1, 0), at(1, 0));
    vec4 d4[4] = vec4[4](at(-1, -1), at(1, -1), at(-1, 1), at(1, 1));
    int other = 0, own = 0;
    for (int i = 0; i < 4; i++) {
        if (hole ? (here(n4[i]) && isOutline(n4[i])) : !here(n4[i])) other++;
        if (hole ? !here(d4[i]) : (here(d4[i]) && isOutline(d4[i]))) own++;
    }
    if (other < 4 || own < 3) return c;
    for (int k = 1; k <= 2; k++)
        for (int dy = -k; dy <= k; dy++)
            for (int dx = -k; dx <= k; dx++) {
                vec4 x = at(dx, dy);
                if (here(x) && !isOutline(x)) return vec4(colour(levels(ownAt(dx, dy)) / 2), 1.0);
            }
    return hole ? c : c;
}

void main() {
    if (vPos.x < uClipX) discard;
    vec4 c = texelFetch(uAtlas, ivec2(floor(vUV * uAtlasScale)), 0);
    bool filled = false;
    bool own = vBase.x > 2048.0;
    if (uSpriteFx > 0.5 && !own) {
        G = ivec2(floor(vUV));
        T0 = (G / 8) * 8;
        R = ivec2(floor(vBase + 0.5)) + (G - T0);
        vec4 f = checkerFill(c);
        filled = f != c;
        c = f;
    }
    if (c.a < 0.5) discard;
    if (vAlpha < 0.999) {
        ivec2 p = ivec2(mod(floor(vPos), 4.0));
        int b[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
        if (vAlpha <= (float(b[p.y * 4 + p.x]) + 0.5) / 16.0) discard;
    }
    if (uSpriteFx > 0.5 && !own) {
        if (!filled) c = pass16(c);
    }
    if (flashing(c)) c.a = 1.0;
    if (vAlpha > 1.001) c.rgb = mix(c.rgb, c.rgb * vec3(0.3, 0.65, 1.0) + vec3(0.0, 0.12, 0.3), clamp(vAlpha - 1.0, 0.0, 1.0));
    oColor = c;
}
