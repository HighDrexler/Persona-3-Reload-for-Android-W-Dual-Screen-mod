#version 450
// The finished 3D picture enlarged to the screen, in place of Unreal's own filter (r.Upscale.Quality=4: six samples, blurred along the edge, then sharpened). It follows the edges: twelve texels around
// each pixel, weighed by a kernel that is turned and stretched along the direction their brightness changes least in. The method is EASU of AMD's FidelityFX Super Resolution 1 (MIT licence, copyright
// 2021 Advanced Micro Devices, Inc.), here for the green channel alone, which leads the brightness: what it finds beyond the plain sample is added to all three, SHARP times. Where the four texels around a
// pixel are alike there is nothing to find. Same inputs as the game's shader 5199e5f62b777c76. upscale.py makes upscale_spv.h of this file.
layout(constant_id = 0) const float SHARP = 1.4;   // set as the renderer loads it (nvn_vk_draw.inc upscale_load)
layout(set = 1, binding = 0, std140) uniform U { vec4 a, b; };   // a.xy a texel, a.zw the lowest place to read, b.xy the highest
layout(set = 1, binding = 1) uniform sampler2D t;
layout(location = 0) noperspective in vec4 v; layout(location = 0) out vec4 o;

vec2 dir; float len;
void set(float w, float A, float B, float C, float D, float E) {   // the texel C with the ones above, left, right and below
    vec2 d = vec2(D - B, E - A), m = vec2(max(abs(D - C), abs(C - B)), max(abs(E - C), abs(C - A))), q = clamp(abs(d) / max(m, vec2(1e-5)), 0.0, 1.0); dir += d * w; len += dot(q, q) * w;
}
// Half precision does for the kernel: what it weighs are differences from the plain sample, so its rounding is a part of a difference, never of the picture
mediump vec2 X, Y; mediump float lob, clp, sum, all_;
void tap(mediump vec2 at, mediump float c) { mediump vec2 r = X * at.x + Y * at.y; mediump float d = min(dot(r, r), clp), x = 0.4 * d - 1.0, y = lob * d - 1.0, w = (1.5625 * x * x - 0.5625) * y * y; sum += c * w; all_ += w; }

void main() {
    vec2 uv = v.xy, p = uv / a.xy - 0.5, f = floor(p), at = (f + 1.0) * a.xy; p -= f; vec3 c = textureLod(t, clamp(uv, a.zw, b.xy), 0.0).rgb; o = vec4(c, 0.0);
    if (any(lessThan((f - 0.25) * a.xy, a.zw)) || any(greaterThan((f + 2.25) * a.xy, b.xy))) return;   // the picture's outermost texels: beside them lies something else
    vec4 T = textureGather(t, at - vec2(0.0, a.y), 1) - c.g, B = textureGather(t, at + vec2(0.0, a.y), 1) - c.g; float lo = min(min(T.x, T.y), min(B.w, B.z)), hi = max(max(T.x, T.y), max(B.w, B.z));   //    b c
    if (hi - lo < 2.0 / 255.0) return;                                                                                                                                                                      //  e f g h
    vec4 L = textureGather(t, at - vec2(a.x, 0.0), 1) - c.g, R = textureGather(t, at + vec2(a.x, 0.0), 1) - c.g;                                                                                            //  i j k l
    float bb = T.w, cc = T.z, ff = T.x, gg = T.y, jj = B.w, kk = B.z, nn = B.x, oo = B.y, ee = L.w, ii = L.x, hh = R.z, ll = R.y;                                                                           //    n o
    dir = vec2(0.0); len = 0.0; set((1.0 - p.x) * (1.0 - p.y), bb, ee, ff, gg, jj); set(p.x * (1.0 - p.y), cc, ff, gg, hh, kk); set((1.0 - p.x) * p.y, ff, ii, jj, kk, nn); set(p.x * p.y, gg, jj, kk, ll, oo);
    float r = dot(dir, dir); dir = r < 1.0 / 32768.0 ? vec2(1.0, 0.0) : dir * inversesqrt(r); len *= 0.5; len *= len;
    float along = 1.0 + (1.0 / max(abs(dir.x), abs(dir.y)) - 1.0) * len, across = 1.0 - 0.5 * len; X = vec2(dir.x * along, -dir.y * across); Y = vec2(dir.y * along, dir.x * across); lob = 0.5 - 0.29 * len; clp = 1.0 / lob; sum = all_ = 0.0;
    tap(vec2(0, -1) - p, bb); tap(vec2(1, -1) - p, cc); tap(vec2(-1, 0) - p, ee); tap(-p, ff); tap(vec2(1, 0) - p, gg); tap(vec2(2, 0) - p, hh);
    tap(vec2(-1, 1) - p, ii); tap(vec2(0, 1) - p, jj); tap(vec2(1, 1) - p, kk); tap(vec2(2, 1) - p, ll); tap(vec2(0, 2) - p, nn); tap(vec2(1, 2) - p, oo);
    float room = (hi - lo) * 0.05, d = clamp(sum / all_ * SHARP, lo - room, hi + room); o.rgb = clamp(c + d, 0.0, 1.0);   // no brighter or darker than the four around it, but for a little
}
