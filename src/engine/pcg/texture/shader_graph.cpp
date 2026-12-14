#include "shader_graph.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <cmath>
#include <unordered_set>

#include "engine/math/curve.h"
#include "engine/pcg/graph/node_types.h"

namespace PCG::ShaderGraph {
namespace {

using Id = NodeTypeID;
using PortType = NodeType::PortType;

// The helpers the nodes call, after fs_lit.sc's includes (bgfx's shader
// language: GLSL with HLSL's names mapped by bgfx_shader.sh). Each as the
// node's CPU code in nodes/texture.h and the math nodes
constexpr const char* kHelpers = R"(float graphLuminance(vec4 c)
{
    return dot(c.rgb, vec3(0.2126, 0.7152, 0.0722));
}

float graphSmoothstep(float x, float e0, float e1)
{
    float s = clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return s * s * (3.0 - 2.0 * s);
}

vec3 graphToHsv(vec3 c)
{
    float high = max(c.r, max(c.g, c.b));
    float range = high - min(c.r, min(c.g, c.b));
    float h = 0.0;
    if (range > 0.0)
    {
        if (high == c.r) h = mod((c.g - c.b) / range, 6.0);
        else if (high == c.g) h = (c.b - c.r) / range + 2.0;
        else h = (c.r - c.g) / range + 4.0;
        h /= 6.0;
    }
    return vec3(h, high > 0.0 ? range / max(high, 1e-30) : 0.0, high);
}

vec3 graphFromHsv(vec3 hsv)
{
    float h = (hsv.x - floor(hsv.x)) * 6.0;
    float c = hsv.z * hsv.y;
    float x = c * (1.0 - abs(mod(h, 2.0) - 1.0));
    vec3 rgb = vec3(c, 0.0, x);
    if (h < 1.0) rgb = vec3(c, x, 0.0);
    else if (h < 2.0) rgb = vec3(x, c, 0.0);
    else if (h < 3.0) rgb = vec3(0.0, c, x);
    else if (h < 4.0) rgb = vec3(0.0, x, c);
    else if (h < 5.0) rgb = vec3(x, 0.0, c);
    return rgb + (hsv.z - c);
}

vec4 graphHsv(vec4 c, float hue, float saturation, float value, float fac)
{
    vec3 hsv = graphToHsv(c.rgb);
    hsv.x += hue - 0.5;
    hsv.y = clamp(hsv.y * saturation, 0.0, 1.0);
    hsv.z *= value;
    return vec4(mix(c.rgb, graphFromHsv(hsv), fac), c.a);
}

vec2 graphUvTransform(float x, float y, float sx, float sy, float turn,
                      float ox, float oy)
{
    float t = radians(turn);
    float px = (x - 0.5) * sx;
    float py = (y - 0.5) * sy;
    float c = cos(t);
    float n = sin(t);
    return vec2(px * c - py * n + 0.5 + ox, px * n + py * c + 0.5 + oy);
}

float graphCheckerOdd(float x, float y, float scale)
{
    int cell = int(floor(x * scale)) + int(floor(y * scale));
    return (cell & 1) != 0 ? 1.0 : 0.0;
}

float graphHash(int x, int y)
{
    uint h = uint(x) * 374761393u + uint(y) * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return float((h ^ (h >> 16u)) & 16777215u) / 16777215.0;
}

vec2 graphBrick(float x, float y, float scale, float aspect, float mortar,
                float offset)
{
    aspect = max(aspect, 0.001);
    float py = y * scale;
    float row = floor(py);
    float px = x * scale / aspect + row * offset;
    float column = floor(px);
    float fx = (px - column) * aspect;
    float fy = py - row;
    float edge = min(min(fx, aspect - fx), min(fy, 1.0 - fy));
    return vec2(edge < mortar ? 0.0 : 1.0, graphHash(int(column), int(row)));
}

float graphGradient(float x, float y, int kind)
{
    float dx = x - 0.5;
    float dy = y - 0.5;
    float f = x;
    if (kind == 1) f = x * x;
    else if (kind == 2) f = (x + y) * 0.5;
    else if (kind == 3) f = atan2(dy, dx) / 6.28318530718 + 0.5;
    else if (kind == 4) f = max(0.0, 1.0 - 2.0 * sqrt(dx * dx + dy * dy));
    return clamp(f, 0.0, 1.0);
}

float graphWave(float x, float y, float scale, float distortion, int kind,
                int profile)
{
    float n = x;
    if (kind == 1) n = sqrt((x - 0.5) * (x - 0.5) + (y - 0.5) * (y - 0.5)) * 2.0;
    n = n * scale + distortion * sin((x + y) * 17.0) * 0.25;
    float f = n - floor(n);
    if (profile == 1) return f;
    if (profile == 2) return 1.0 - abs(2.0 * f - 1.0);
    return 0.5 - 0.5 * cos(6.28318530718 * n);
}

// A tangent space normal map's colour to world space, as fs_lit.sc's
// SurfaceNormal (the bitangent points down the image, green up)
vec3 graphNormal(vec3 N, vec3 T, vec3 B, vec4 map)
{
    if (dot(T, T) < 1e-8 || dot(B, B) < 1e-8) return N;
    vec3 t = map.xyz * 2.0 - 1.0;
    return normalize(normalize(T) * t.x - normalize(B) * t.y + N * t.z);
}

// FastNoise2's 2D generators at their defaults (Generators/*.inl, scalar
// path; ints wrap as its do): primes, hash and gradients from Utils.inl
#define GRAPH_PRIME_X -141048377
#define GRAPH_PRIME_Y 1812335753
#define GRAPH_HASH_A -1210014219

int graphFnHash(int seed, int x, int y)
{
    int h = (seed ^ x ^ y) * GRAPH_HASH_A;
    return (h >> 15) ^ h;
}

float graphFnGradient(int h, float x, float y)
{
    if ((h & 1) != 0) x = -x;
    if ((h & 2) != 0) y = -y;
    return (h & 4) != 0 ? 2.414213562373095 * y + x : 2.414213562373095 * x + y;
}

float graphFnSimplex(int seed, float x, float y)
{
    float skew = 0.36602540378443865 * (x + y);
    float xs = x + skew;
    float ys = y + skew;
    float xb = floor(xs);
    float yb = floor(ys);
    float dxs = xs - xb;
    float dys = ys - yb;
    int xp = int(xb) * GRAPH_PRIME_X;
    int yp = int(yb) * GRAPH_PRIME_Y;
    bool xFirst = dxs >= dys;
    float unskew = -0.21132486540518713 * (dxs + dys);
    float dx0 = dxs + unskew;
    float dy0 = dys + unskew;
    float dx1 = (xFirst ? dx0 : dx0 + 1.0) - 0.7886751345948129;
    float dy1 = (xFirst ? dy0 + 1.0 : dy0) - 0.7886751345948129;
    float dx2 = dx0 - 0.5773502691896257;
    float dy2 = dy0 - 0.5773502691896257;
    float f0 = 0.5 - dx0 * dx0 - dy0 * dy0;
    float f1 = 0.5 - dx1 * dx1 - dy1 * dy1;
    float f2 = f0 + unskew * -3.154700538379252 - 2.0 / 3.0;
    f0 = max(f0, 0.0); f0 *= f0; f0 *= f0;
    f1 = max(f1, 0.0); f1 *= f1; f1 *= f1;
    f2 = max(f2, 0.0); f2 *= f2; f2 *= f2;
    float g0 = graphFnGradient(graphFnHash(seed, xp, yp), dx0, dy0);
    float g1 = graphFnGradient(
        graphFnHash(seed, xFirst ? xp + GRAPH_PRIME_X : xp,
                    xFirst ? yp : yp + GRAPH_PRIME_Y), dx1, dy1);
    float g2 = graphFnGradient(
        graphFnHash(seed, xp + GRAPH_PRIME_X, yp + GRAPH_PRIME_Y), dx2, dy2);
    return (g0 * f0 + g1 * f1 + g2 * f2) / 0.0261208079755306243896484375;
}

float graphFnPerlin(int seed, float x, float y)
{
    float xb = floor(x);
    float yb = floor(y);
    int x0 = int(xb) * GRAPH_PRIME_X;
    int y0 = int(yb) * GRAPH_PRIME_Y;
    int x1 = x0 + GRAPH_PRIME_X;
    int y1 = y0 + GRAPH_PRIME_Y;
    float xf0 = x - xb;
    float yf0 = y - yb;
    float xf1 = xf0 - 1.0;
    float yf1 = yf0 - 1.0;
    float xs = xf0 * xf0 * xf0 * (xf0 * (xf0 * 6.0 - 15.0) + 10.0);
    float ys = yf0 * yf0 * yf0 * (yf0 * (yf0 * 6.0 - 15.0) + 10.0);
    float value = mix(
        mix(graphFnGradient(graphFnHash(seed, x0, y0), xf0, yf0),
            graphFnGradient(graphFnHash(seed, x1, y0), xf1, yf0), xs),
        mix(graphFnGradient(graphFnHash(seed, x0, y1), xf0, yf1),
            graphFnGradient(graphFnHash(seed, x1, y1), xf1, yf1), xs), ys);
    return value / 1.726796627044677734375;
}

float graphFnValueAt(int seed, int x, int y)
{
    int h = seed ^ x ^ y;
    h *= h * GRAPH_HASH_A;
    return float(h);
}

float graphFnValue(int seed, float x, float y)
{
    float xb = floor(x);
    float yb = floor(y);
    int x0 = int(xb) * GRAPH_PRIME_X;
    int y0 = int(yb) * GRAPH_PRIME_Y;
    int x1 = x0 + GRAPH_PRIME_X;
    int y1 = y0 + GRAPH_PRIME_Y;
    float xs = x - xb;
    float ys = y - yb;
    xs = xs * xs * (3.0 - 2.0 * xs);
    ys = ys * ys * (3.0 - 2.0 * ys);
    return mix(mix(graphFnValueAt(seed, x0, y0), graphFnValueAt(seed, x1, y0), xs),
               mix(graphFnValueAt(seed, x0, y1), graphFnValueAt(seed, x1, y1), xs),
               ys) / 2147483648.0;
}

// CellularDistance: distance 0 Euclidean squared, 1 Euclidean, 2 Manhattan,
// 3 Hybrid; kind as the node's returns (Nearest, Second, Sum, Difference,
// Product, Ratio)
float graphFnCellular(int seed, float x, float y, int distance, int kind,
                      float jitter)
{
    float reach = 0.437016 * jitter;
    // Rounded to the nearest, as FS::Convert
    int xc = int(floor(x + 0.5)) - 1;
    int ycBase = int(floor(y + 0.5)) - 1;
    float xcf = float(xc);
    float ycfBase = float(ycBase);
    xc *= GRAPH_PRIME_X;
    ycBase *= GRAPH_PRIME_Y;
    float d0 = 1e30;
    float d1 = 1e30;
    for (int i = 0; i < 3; ++i)
    {
        float xOffset = xcf - x;
        float ycf = ycfBase;
        int yc = ycBase;
        for (int j = 0; j < 3; ++j)
        {
            int h = (seed ^ xc ^ yc) * GRAPH_HASH_A;
            float xd = float(h & 2047) - 1023.5;
            float yd = float((h >> 21) & 2047) - 1023.5;
            float scale = reach * inversesqrt(xd * xd + yd * yd);
            xd = xd * scale + xOffset;
            yd = yd * scale + (ycf - y);
            float d = distance == 2 ? abs(xd) + abs(yd)
                    : distance == 3 ? xd * xd + abs(xd) + yd * yd + abs(yd)
                    : xd * xd + yd * yd;
            d1 = max(min(d1, d), d0);
            d0 = min(d0, d);
            ycf += 1.0;
            yc += GRAPH_PRIME_Y;
        }
        xcf += 1.0;
        xc += GRAPH_PRIME_X;
    }
    if (distance == 1) { d0 = sqrt(d0); d1 = sqrt(d1); }
    float most = 2.0650149842560004;  // (1 + kJitter2D)^2
    if (kind == 1) return d1 * 2.0 / most - 1.0;
    if (kind == 2) return (d0 + d1) / most - 1.0;
    if (kind == 3) return abs(d1 - d0) * 2.0 / most - 1.0;
    if (kind == 4) return d0 * d1 * 2.0 / (most * most) - 1.0;
    if (kind == 5) return d0 / d1 * 2.0 / most - 1.0;
    return d0 * 2.0 / most - 1.0;
}

// Ridge::Blend
float graphRidge(float v, float sharpness)
{
    return sharpness < 0.0 ? (1.0 - abs(v)) * -sharpness + v * (1.0 + sharpness)
                           : v * (1.0 - sharpness) + abs(v) * sharpness;
}

// Math::CurveSampler's span between (ax, ay) and (bx, by), its tangents
float graphHermite(float x, float ax, float ay, float bx, float by, float ta,
                   float tb)
{
    float h = bx - ax;
    float t = (x - ax) / h;
    float t2 = t * t;
    float t3 = t2 * t;
    return (2.0 * t3 - 3.0 * t2 + 1.0) * ay + (t3 - 2.0 * t2 + t) * h * ta +
           (-2.0 * t3 + 3.0 * t2) * by + (t3 - t2) * h * tb;
}

// Math::SuperRadius (pow's base kept above 0: HLSL's pow(0, 0) is NaN)
float graphSuperRadius(float angle, float m, float n1, float n2, float n3,
                       float a, float b)
{
    float t = m * angle * 0.25;
    float c = max(abs(cos(t) / a), 1e-30);
    float s = max(abs(sin(t) / b), 1e-30);
    float r = pow(max(pow(c, n2) + pow(s, n3), 1e-30), -1.0 / n1);
    return min(r, 1e4);
}

// Super Shape's distance and mask round (cx, cy), turned by `turn` radians
vec2 graphSuperShape(float x, float y, float cx, float cy, float radius,
                     float softness, float turn, float m, float n1, float n2,
                     float n3, float a, float b)
{
    float dx = x - cx;
    float dy = y - cy;
    float c = cos(turn);
    float s = sin(turn);
    float px = c * dx + s * dy;
    float py = -s * dx + c * dy;
    float d = length(vec2(px, py)) -
              radius * graphSuperRadius(atan2(py, px), m, n1, n2, n3, a, b);
    float mask = d <= 0.0 ? 1.0 : 0.0;
    if (softness > 0.0)
    {
        float k = clamp((d + softness) / (2.0 * softness), 0.0, 1.0);
        mask = 1.0 - k * k * (3.0 - 2.0 * k);
    }
    return vec2(d, mask);
}

// Math::SuperDistance in 3D: lon* the longitude curve's six, lat* the
// latitude's
vec3 graphSuperPoint(float lon, float lat, vec3 lonA, vec3 lonB, vec3 latA,
                     vec3 latB)
{
    float r1 = graphSuperRadius(lon, lonA.x, lonA.y, lonA.z, lonB.x, lonB.y, lonB.z);
    float r2 = graphSuperRadius(lat, latA.x, latA.y, latA.z, latB.x, latB.y, latB.z);
    return vec3(r1 * cos(lon) * r2 * cos(lat), r2 * sin(lat),
                r1 * sin(lon) * r2 * cos(lat));
}

float graphSuperShape3D(vec3 p, float radius, vec3 lonA, vec3 lonB, vec3 latA,
                        vec3 latB)
{
    float len = length(p);
    if (len < 1e-6)
        return -radius * length(graphSuperPoint(0.0, 0.0, lonA, lonB, latA, latB));
    float lon = atan2(p.z, p.x);
    float r1 = graphSuperRadius(lon, lonA.x, lonA.y, lonA.z, lonB.x, lonB.y, lonB.z);
    float lat = atan2(p.y * r1, length(p.xz));
    return len - radius * length(graphSuperPoint(lon, lat, lonA, lonB, latA, latB));
}

// Normal From Height: the height's slope over the UV from the screen's
// derivatives (Blender's Bump), as the baked node's packed normal
vec4 graphNormalFromHeight(float h, vec2 uv, float strength, float green)
{
    vec2 du = dFdx(uv);
    vec2 dv = dFdy(uv);
    float hx = dFdx(h);
    float hy = dFdy(h);
    float det = du.x * dv.y - du.y * dv.x;
    vec2 g = abs(det) > 1e-12
        ? vec2(hx * dv.y - du.y * hy, du.x * hy - hx * dv.x) / det
        : vec2(0.0, 0.0);
    vec3 n = normalize(vec3(-g.x * strength, green * g.y * strength, 1.0));
    return vec4(n * 0.5 + 0.5, 1.0);
}
)";

// OpenSimplex2S's 2D noise with its derivatives (value, dx, dy), reading
// a seed's table (OpenSimplex2S::Table2D: r perm, gb permGrad2) on sampler
// $S; $K names the copy. And Uber FBM (operators/fbm.cpp, its defaults
// past the node's params) over it
constexpr const char* kSimplex = R"(vec3 graphSimplexPoint$K(int xsb, int ysb, float xi, float yi, int xsv, int ysv)
{
    float ssv = float(xsv + ysv) * -0.211324865405187;
    float dx = xi - float(xsv) - ssv;
    float dy = yi - float(ysv) - ssv;
    float attn = 2.0 / 3.0 - dx * dx - dy * dy;
    if (attn <= 0.0) return vec3_splat(0.0);
    int p = int(texelFetch($S, ivec2((xsb + xsv) & 2047, 0), 0).r);
    vec2 g = texelFetch($S, ivec2(p ^ ((ysb + ysv) & 2047), 0), 0).gb;
    float gd = g.x * dx + g.y * dy;
    float attn2 = attn * attn;
    float attn4 = attn2 * attn2;
    return vec3(attn4 * gd, attn4 * g - 8.0 * attn2 * attn * vec2(dx, dy) * gd);
}

vec3 graphSimplex$K(float x, float y)
{
    float s = 0.366025403784439 * (x + y);
    float xs = x + s;
    float ys = y + s;
    int xsb = int(floor(xs));
    int ysb = int(floor(ys));
    float xsi = xs - float(xsb);
    float ysi = ys - float(ysb);
    int a = int(xsi + ysi);
    int b = int(xsi - ysi / 2.0 + 1.0 - float(a) / 2.0);
    int c = int(ysi - xsi / 2.0 + 1.0 - float(a) / 2.0);
    float ssi = (xsi + ysi) * -0.211324865405187;
    float xi = xsi + ssi;
    float yi = ysi + ssi;
    vec3 r = graphSimplexPoint$K(xsb, ysb, xi, yi, 0, 0) +
             graphSimplexPoint$K(xsb, ysb, xi, yi, 1, 1);
    if (a == 0)
        r += graphSimplexPoint$K(xsb, ysb, xi, yi, b != 0 ? 1 : -1, 0) +
             graphSimplexPoint$K(xsb, ysb, xi, yi, 0, c != 0 ? 1 : -1);
    else
        r += graphSimplexPoint$K(xsb, ysb, xi, yi, b != 0 ? 2 : 0, 1) +
             graphSimplexPoint$K(xsb, ysb, xi, yi, 1, c != 0 ? 2 : 0);
    return r;
}

vec3 graphUber$K(float x, float y, int octaves, float lacunarity, float gain,
                 float sharpness, float slopeErosion, float ridgeErosion,
                 float altitudeErosion, float perturb)
{
    // The second warp, strength 0.3
    float qx = graphSimplex$K(x, y).x;
    float qy = graphSimplex$K(x + 5.2, y + 1.3).x;
    float rx = graphSimplex$K(x + 4.0 * qx + 1.7, y + 4.0 * qy + 9.2).x;
    float ry = graphSimplex$K(x + 4.0 * qx + 8.3, y + 4.0 * qy + 2.8).x;
    vec2 base = vec2(x, y) + vec2(rx, ry) * (0.3 * 0.2);

    vec3 result = vec3_splat(0.0);
    float frequency = 1.0;
    float amplitude = 1.0;
    vec2 offset = vec2_splat(0.0);
    vec2 slopeSum = vec2_splat(0.0);
    vec2 ridgeAccum = vec2_splat(0.0);
    for (int i = 0; i < 12; ++i)
    {
        if (i >= octaves) break;
        vec3 n = graphSimplex$K((base.x + offset.x) * frequency,
                                (base.y + offset.y) * frequency);
        vec2 deriv = n.yz * frequency;
        float value = graphRidge(n.x, sharpness);
        ridgeAccum += deriv * ridgeErosion * 0.02;
        if (ridgeErosion > 0.0 && i > 0)
            value = mix(value, 1.0 - abs(value), clamp(length(ridgeAccum), 0.0, 1.0));
        if (perturb > 0.0 && i < 3)
            offset = clamp(offset + deriv * (perturb * 0.05 / (1.0 + float(i) * 0.5)),
                           -2.0, 2.0);
        slopeSum += deriv * slopeErosion * 0.02 / (1.0 + float(i) * 0.3);
        float attenuation = 1.0;
        if (slopeErosion > 0.0)
            attenuation = 1.0 / (1.0 + clamp(length(slopeSum), 0.0, 10.0) * 0.1);
        float weight = i == 0 ? 0.8 : i == 1 ? 1.0 : i == 2 ? 1.3 : i == 3 ? 1.0
                     : i == 4 ? 0.7 : i == 5 ? 0.5 : i == 6 ? 0.3 : i == 7 ? 0.15
                     : 1.0;
        result.x += amplitude * weight * value * attenuation;
        result.yz += deriv * amplitude * weight;
        float factor = 1.0;
        if (altitudeErosion > 0.0)
        {
            float h = clamp(result.x * 0.5 + 0.5, 0.0, 1.0);
            factor = 1.0 - altitudeErosion + h * h * (3.0 - 2.0 * h) * altitudeErosion;
        }
        amplitude *= gain * factor;
        frequency *= lacunarity;
    }
    return result;
}

)";

std::string F(float v) {
  if (!std::isfinite(v))
    v = 0.0f;
  char buffer[32];
  const auto end = std::to_chars(buffer, buffer + sizeof(buffer), v).ptr;
  std::string s(buffer, end);
  if (s.find_first_of(".e") == std::string::npos)
    s += ".0";
  return s;
}

std::string V4(const glm::vec4& c) {
  return "vec4(" + F(c.r) + ", " + F(c.g) + ", " + F(c.b) + ", " + F(c.a) +
         ")";
}

std::string Var(uint32_t node, uint32_t port) {
  return "n" + std::to_string(node) + "_" + std::to_string(port);
}

// A blend mode (TextureNodes::Blend) of colours a and b's rgb
std::string Blend(int mode, const std::string& a, const std::string& b) {
  const std::string A = "(" + a + ").rgb", B = "(" + b + ").rgb";
  switch (mode) {
    case 1: return A + " * " + B;
    case 2: return A + " + " + B;
    case 3: return A + " - " + B;
    case 4: return "1.0 - (1.0 - " + A + ") * (1.0 - " + B + ")";
    case 5:
      return "mix(2.0 * " + A + " * " + B + ", 1.0 - 2.0 * (1.0 - " + A +
             ") * (1.0 - " + B + "), step(vec3_splat(0.5), " + A + "))";
    case 6: return "min(" + A + ", " + B + ")";
    case 7: return "max(" + A + ", " + B + ")";
    case 8: return "abs(" + A + " - " + B + ")";
    default: return B;
  }
}

class Writer {
public:
  Writer(const ProgramGraph& graph, Code& code)
      : graph_(graph), types_(NodeTypeDB::Instance()), code_(code) {}

  // Input `i`'s value as its port's type: linked (its node written first,
  // converted where the types differ) or its own
  std::string In(const ProgramGraph::Node& node, size_t i) {
    const NodeType& type = types_.Get(node.type_id);
    const PortType want = type.inputs[i].type;
    const ProgramGraph::Port& port = node.inputs[i];
    if (port.connections.empty()) {
      // Coordinates left unlinked are the surface's UV
      if (type.inputs[i].position == NodeType::Port::Position::X)
        return "v_texcoord0.x";
      if (type.inputs[i].position == NodeType::Port::Position::Y)
        return "v_texcoord0.y";
      if (want == PortType::Colour)
        return V4(InputColour(node, type, i));
      return F(i < node.default_inputs.size() ? node.default_inputs[i]
                                              : type.inputs[i].default_value);
    }
    const ProgramGraph::PortLocation src = port.connections[0];
    if (!Write(src.node_id))
      return "0.0";
    const NodeType& src_type = types_.Get(graph_.GetNode(src.node_id).type_id);
    const PortType have = src.port_index < src_type.outputs.size()
                              ? src_type.outputs[src.port_index].type
                              : PortType::Float;
    const std::string v = Var(src.node_id, src.port_index);
    if (want == have)
      return v;
    if (want == PortType::Colour)
      return "vec4(" + v + ", " + v + ", " + v + ", 1.0)";
    return "graphLuminance(" + v + ")";
  }

  bool Failed() const { return !error_.empty(); }
  const std::string& Error() const { return error_; }
  const std::string& Body() const { return body_; }
  const std::string& Functions() const { return functions_; }

private:
  void Line(uint32_t node, uint32_t port, PortType type,
            const std::string& expr) {
    body_ += std::string("    ") +
             (type == PortType::Colour ? "vec4 " : "float ") +
             Var(node, port) + " = " + expr + ";\n";
  }

  int EnumIndex(const ProgramGraph::Node& node, uint32_t param) const {
    const auto& items = types_.Get(node.type_id).params[param].enum_items;
    const auto* value = std::get_if<std::string>(&node.params.at(param));
    const auto it =
        value ? std::find(items.begin(), items.end(), *value) : items.end();
    return it == items.end() ? 0 : static_cast<int>(it - items.begin());
  }

  // The uniform slot of an exposed input, one per name and kind
  int Slot(const std::string& name, bool colour, const glm::vec4& value) {
    for (size_t k = 0; k < code_.inputs.size(); ++k)
      if (code_.inputs[k].name == name && code_.inputs[k].colour == colour)
        return static_cast<int>(k);
    code_.inputs.push_back({name, colour, value});
    return static_cast<int>(code_.inputs.size()) - 1;
  }

  // The stage reading `sampler`, shared by nodes reading the same way
  int Stage(const Sampler& sampler) {
    for (size_t k = 0; k < code_.samplers.size(); ++k) {
      const Sampler& s = code_.samplers[k];
      if (s.file == sampler.file && s.repeat == sampler.repeat &&
          s.linear == sampler.linear && s.srgb == sampler.srgb &&
          s.table == sampler.table && s.seed == sampler.seed)
        return static_cast<int>(k);
    }
    if (code_.samplers.size() == kMaxSamplers)
      return -1;
    code_.samplers.push_back(sampler);
    return static_cast<int>(code_.samplers.size()) - 1;
  }

  // Colour Ramp's gradient as a function of t (Math::Evaluate: below the
  // first stop its colour, between two blended or held, past the last its)
  std::string Ramp(uint32_t id, Math::Gradient gradient) {
    std::stable_sort(gradient.stops.begin(), gradient.stops.end(),
                     [](const auto& a, const auto& b) { return a.at < b.at; });
    const std::string name = "graphRamp" + std::to_string(id);
    std::string f = "vec4 " + name + "(float t)\n{\n";
    const auto& stops = gradient.stops;
    if (stops.empty()) {
      f += "    return vec4_splat(0.0);\n}\n\n";
    } else {
      f += "    if (t < " + F(stops[0].at) + ") return " + V4(stops[0].colour) +
           ";\n";
      for (size_t i = 0; i + 1 < stops.size(); ++i) {
        if (stops[i].at == stops[i + 1].at)
          continue;
        std::string value = V4(stops[i].colour);
        if (gradient.interpolation != Math::Gradient::Interpolation::Constant) {
          std::string fac = "(t - " + F(stops[i].at) + ") / " +
                            F(stops[i + 1].at - stops[i].at);
          if (gradient.interpolation == Math::Gradient::Interpolation::Ease)
            fac = "graphSmoothstep(t, " + F(stops[i].at) + ", " +
                  F(stops[i + 1].at) + ")";
          value = "mix(" + value + ", " + V4(stops[i + 1].colour) + ", " +
                  fac + ")";
        }
        f += "    if (t < " + F(stops[i + 1].at) + ") return " + value + ";\n";
      }
      f += "    return " + V4(stops.back().colour) + ";\n}\n\n";
    }
    functions_ += f;
    return name;
  }

  // The OpenSimplex2S functions for `seed` (kSimplex), their suffix; empty
  // when no sampler is left for its table
  std::string Simplex(int seed) {
    Sampler table;
    table.table = true;
    table.seed = seed;
    table.repeat = table.linear = table.srgb = false;
    const int stage = Stage(table);
    if (stage < 0)
      return {};
    const std::string k = std::to_string(stage);
    if (simplex_.insert(stage).second) {
      std::string f = kSimplex;
      for (const auto& [token, value] :
           {std::pair<std::string, std::string>{"$K", k}, {"$S", "s_graph" + k}})
        for (size_t at = f.find(token); at != std::string::npos;
             at = f.find(token, at + value.size()))
          f.replace(at, token.size(), value);
      functions_ += f;
    }
    return k;
  }

  // Curve's sampler as a function of x (Math::CurveSampler::Sample: level
  // past its ends, a cubic Hermite in the span holding x)
  std::string Curve(uint32_t id, const Math::CurveSampler& sampler) {
    const auto& p = sampler.Points();
    const auto& t = sampler.Tangents();
    const std::string name = "graphCurve" + std::to_string(id);
    std::string f = "float " + name + "(float x)\n{\n    if (x <= " +
                    F(p.front().x) + ") return " + F(p.front().y) + ";\n";
    for (size_t i = 0; i + 1 < p.size(); ++i)
      if (p[i + 1].x > p[i].x)
        f += "    if (x < " + F(p[i + 1].x) + ") return graphHermite(x, " +
             F(p[i].x) + ", " + F(p[i].y) + ", " + F(p[i + 1].x) + ", " +
             F(p[i + 1].y) + ", " + F(t[i]) + ", " + F(t[i + 1]) + ");\n";
    f += "    return " + F(p.back().y) + ";\n}\n\n";
    functions_ += f;
    return name;
  }

  bool Fail(const ProgramGraph::Node& node, const std::string& why) {
    if (error_.empty())
      error_ = types_.Get(node.type_id).name + ": " + why;
    return false;
  }

 public:
  // The node and what it reads, once each
  bool Write(uint32_t id) {
    if (done_.contains(id))
      return true;
    if (Failed())
      return false;
    const ProgramGraph::Node& node = graph_.GetNode(id);
    if (!visiting_.insert(id).second)
      return Fail(node, "it reads itself");
    const NodeType& type = types_.Get(node.type_id);
    std::vector<std::string> in;
    for (size_t i = 0; i < node.inputs.size() && i < type.inputs.size(); ++i)
      in.push_back(In(node, i));
    if (Failed())
      return false;
    const auto param = [&](uint32_t i) -> const ParamValue& {
      return node.params.at(i);
    };
    const PortType FL = PortType::Float, CO = PortType::Colour;
    const auto line = [&](uint32_t port, PortType t, const std::string& e) {
      Line(id, port, t, e);
    };
    const auto call = [](const char* f, const std::vector<std::string>& args) {
      std::string s = std::string(f) + "(";
      for (size_t i = 0; i < args.size(); ++i)
        s += (i ? ", " : "") + args[i];
      return s + ")";
    };

    switch (static_cast<Id>(node.type_id)) {
      case Id::InputX: line(0, FL, "v_texcoord0.x"); break;
      case Id::InputY: line(0, FL, "v_texcoord0.y"); break;
      case Id::Constant: line(0, FL, F(std::get<float>(param(0)))); break;
      case Id::ValueInput:
        line(0, FL,
             "u_graphInput" +
                 std::to_string(Slot(std::get<std::string>(param(0)), false,
                                     glm::vec4(std::get<float>(param(1))))) +
                 ".x");
        break;
      case Id::ColourInput:
        line(0, CO,
             "u_graphInput" +
                 std::to_string(Slot(std::get<std::string>(param(0)), true,
                                     std::get<glm::vec4>(param(1)))));
        break;

      case Id::Add: line(0, FL, "(" + in[0] + " + " + in[1] + ")"); break;
      case Id::Subtract: line(0, FL, "(" + in[0] + " - " + in[1] + ")"); break;
      case Id::Multiply: line(0, FL, "(" + in[0] + " * " + in[1] + ")"); break;
      case Id::Divide:
        // An unlinked b folded here: compilers refuse a constant 1 / 0
        if (node.inputs[1].connections.empty())
          line(0, FL,
               std::stof(in[1]) == 0.0f ? "0.0"
                                        : "(" + in[0] + " / " + in[1] + ")");
        else
          line(0, FL, "(" + in[1] + " == 0.0 ? 0.0 : " + in[0] + " / " +
                          in[1] + ")");
        break;
      case Id::Sin: line(0, FL, call("sin", {in[0]})); break;
      case Id::Floor: line(0, FL, call("floor", {in[0]})); break;
      case Id::Abs: line(0, FL, call("abs", {in[0]})); break;
      case Id::Fract: line(0, FL, call("fract", {in[0]})); break;
      case Id::Sqrt: line(0, FL, "sqrt(max(" + in[0] + ", 0.0))"); break;
      case Id::Wrap:
        line(0, FL, "(" + in[0] + " - " + in[1] + " * floor(" + in[0] + " / " +
                        in[1] + "))");
        break;
      case Id::Min: line(0, FL, call("min", {in[0], in[1]})); break;
      case Id::Max: line(0, FL, call("max", {in[0], in[1]})); break;
      case Id::Power: line(0, FL, call("pow", {in[0], in[1]})); break;
      case Id::PowerInt: {
        const int power = std::get<int>(param(0));
        if (power < 0)
          return Fail(node, "Power cannot be negative");
        std::string e = "1.0";
        for (int i = 0; i < power; ++i)
          e += " * " + in[0];
        line(0, FL, "(" + e + ")");
        break;
      }
      case Id::Stepify:
        line(0, FL, "(" + in[1] + " == 0.0 ? " + in[0] + " : floor(" + in[0] +
                        " / " + in[1] + " + 0.5) * " + in[1] + ")");
        break;
      case Id::Clamp:
        line(0, FL, "min(max(" + in[0] + ", " + in[1] + "), " + in[2] + ")");
        break;
      case Id::ClampConstant:
        line(0, FL,
             "min(max(" + in[0] + ", " + F(std::get<float>(param(0))) + "), " +
                 F(std::get<float>(param(1))) + ")");
        break;
      case Id::Mix:
        line(0, FL, "(" + in[0] + " + (" + in[1] + " - " + in[0] + ") * " +
                        in[2] + ")");
        break;
      case Id::Remap: {
        const float min0 = std::get<float>(param(0)),
                    max0 = std::get<float>(param(1)),
                    min1 = std::get<float>(param(2)),
                    max1 = std::get<float>(param(3));
        if (min0 == max0)
          return Fail(node, "min0 and max0 can't be equal");
        const float a = (max1 - min1) / (max0 - min0);
        line(0, FL, "(" + F(a) + " * " + in[0] + " + " + F(min1 - a * min0) +
                        ")");
        break;
      }
      case Id::Smoothstep: {
        const float e0 = std::get<float>(param(0)),
                    e1 = std::get<float>(param(1));
        if (e0 == e1)
          return Fail(node, "edge0 and edge1 can't be equal");
        line(0, FL, call("graphSmoothstep", {in[0], F(e0), F(e1)}));
        break;
      }

      case Id::RGB: line(0, CO, V4(std::get<glm::vec4>(param(0)))); break;
      case Id::SeparateColour:
        for (uint32_t c = 0; c < 4; ++c)
          line(c, FL, "(" + in[0] + ")." + "rgba"[c]);
        break;
      case Id::CombineColour:
        line(0, CO, call("vec4", {in[0], in[1], in[2], in[3]}));
        break;
      case Id::ColourToValue:
        line(0, FL, call("graphLuminance", {in[0]}));
        break;
      case Id::ColourRamp:
        line(0, CO,
             call(Ramp(id, std::get<Math::Gradient>(param(0))).c_str(),
                  {in[0]}));
        break;
      case Id::MixColour: {
        std::string rgb = "mix((" + in[1] + ").rgb, " +
                          Blend(EnumIndex(node, 0), in[1], in[2]) + ", " +
                          in[0] + ")";
        if (std::get<bool>(param(1)))
          rgb = "clamp(" + rgb + ", 0.0, 1.0)";
        line(0, CO, "vec4(" + rgb + ", mix((" + in[1] + ").a, (" + in[2] +
                        ").a, " + in[0] + "))");
        break;
      }
      case Id::HSV:
        line(0, CO, call("graphHsv", {in[0], in[1], in[2], in[3], in[4]}));
        break;
      case Id::InvertColour:
        line(0, CO, "vec4(mix((" + in[1] + ").rgb, 1.0 - (" + in[1] +
                        ").rgb, " + in[0] + "), (" + in[1] + ").a)");
        break;
      case Id::UVTransform: {
        const std::string uv = "n" + std::to_string(id) + "_uv";
        body_ += "    vec2 " + uv + " = " + call("graphUvTransform", in) +
                 ";\n";
        line(0, FL, uv + ".x");
        line(1, FL, uv + ".y");
        break;
      }
      case Id::Checker: {
        const std::string odd = "n" + std::to_string(id) + "_odd";
        body_ += "    float " + odd + " = " +
                 call("graphCheckerOdd", {in[0], in[1], in[2]}) + ";\n";
        line(0, CO, "(" + odd + " > 0.5 ? " + in[4] + " : " + in[3] + ")");
        line(1, FL, "(1.0 - " + odd + ")");
        break;
      }
      case Id::Brick: {
        const std::string brick = "n" + std::to_string(id) + "_brick";
        body_ += "    vec2 " + brick + " = " + call("graphBrick", in) + ";\n";
        line(0, FL, brick + ".x");
        line(1, FL, brick + ".y");
        break;
      }
      case Id::GradientTexture:
        line(0, FL,
             call("graphGradient",
                  {in[0], in[1], std::to_string(EnumIndex(node, 0))}));
        break;
      case Id::Wave:
        line(0, FL,
             call("graphWave", {in[0], in[1], in[2], in[3],
                                std::to_string(EnumIndex(node, 0)),
                                std::to_string(EnumIndex(node, 1))}));
        break;
      case Id::ImageSample: {
        Sampler sampler;
        sampler.file = std::get<std::string>(param(0));
        if (sampler.file.empty())
          return Fail(node, "it has no image");
        sampler.repeat = EnumIndex(node, 1) == 0;
        sampler.linear = EnumIndex(node, 2) == 0;
        sampler.srgb = EnumIndex(node, 3) == 0;
        const int stage = Stage(sampler);
        if (stage < 0)
          return Fail(node, "a shader reads " + std::to_string(kMaxSamplers) +
                                " images at most");
        line(0, CO,
             "texture2D(s_graph" + std::to_string(stage) + ", vec2(" + in[0] +
                 ", " + in[1] + "))");
        line(1, FL, Var(id, 0) + ".a");
        break;
      }

      // FastNoise2's: the node's frequency, then the generator's own (0.01)
      case Id::FN2_Simplex2D:
      case Id::FN2_Perlin2D:
      case Id::FN2_Value2D:
      case Id::FN2_Cellular2D: {
        const std::string seed = std::to_string(std::get<int>(param(0)));
        const std::string f = F(std::get<float>(param(1)));
        const std::string x = "(" + in[0] + " * " + f + ") * 0.01",
                          y = "(" + in[1] + " * " + f + ") * 0.01";
        const Id kind = static_cast<Id>(node.type_id);
        if (kind == Id::FN2_Cellular2D)
          line(0, FL,
               call("graphFnCellular",
                    {seed, x, y, std::to_string(EnumIndex(node, 2)),
                     std::to_string(EnumIndex(node, 3)),
                     F(std::get<float>(param(4)))}));
        else
          line(0, FL,
               call(kind == Id::FN2_Simplex2D  ? "graphFnSimplex"
                    : kind == Id::FN2_Perlin2D ? "graphFnPerlin"
                                               : "graphFnValue",
                    {seed, x, y}));
        break;
      }
      // OpenSimplex2S's, from its seed's table
      case Id::OpenSimplex2:
      case Id::OpenSimplex2_Deriv:
      case Id::DomainWarp:
      case Id::UberFBM: {
        const Id kind = static_cast<Id>(node.type_id);
        const std::string k = Simplex(std::get<int>(param(0)));
        if (k.empty())
          return Fail(node, "a shader reads " + std::to_string(kMaxSamplers) +
                                " images and noise seeds at most");
        const std::string f =
            F(std::get<float>(param(kind == Id::UberFBM ? 2 : 1)));
        const std::string x = "(" + in[0] + " * " + f + ")",
                          y = "(" + in[1] + " * " + f + ")";
        const std::string n = "n" + std::to_string(id) + "_n";
        if (kind == Id::DomainWarp) {
          const std::string a = F(std::get<float>(param(2)));
          line(0, FL, "(" + in[0] + " + " + a + " * graphSimplex" + k + "(" +
                          x + ", " + y + ").x)");
          line(1, FL, "(" + in[1] + " + " + a + " * graphSimplex" + k + "(" +
                          x + " + 5.2, " + y + " + 1.3).x)");
          break;
        }
        if (kind == Id::UberFBM)
          body_ += "    vec3 " + n + " = graphUber" + k + "(" + x + ", " + y +
                   ", " + std::to_string(std::get<int>(param(1))) + ", " +
                   F(std::get<float>(param(3))) + ", " +
                   F(std::get<float>(param(4))) + ", " +
                   F(std::get<float>(param(5))) + ", " +
                   F(std::get<float>(param(6))) + ", " +
                   F(std::get<float>(param(7))) + ", " +
                   F(std::get<float>(param(8))) + ", " +
                   F(std::get<float>(param(9))) + ");\n";
        else
          body_ += "    vec3 " + n + " = graphSimplex" + k + "(" + x + ", " +
                   y + ");\n";
        line(0, FL, n + ".x");
        if (kind != Id::OpenSimplex2) {
          line(1, FL, n + ".y");
          line(2, FL, n + ".z");
        }
        break;
      }

      case Id::Ridge:
        line(0, FL, call("graphRidge", {in[0], F(std::get<float>(param(0)))}));
        break;
      case Id::Terrace: {
        const float step = std::get<float>(param(0));
        if (step <= 0.0f)
          return Fail(node, "step must be above 0");
        const std::string fl = "n" + std::to_string(id) + "_floor",
                          t = "n" + std::to_string(id) + "_t";
        body_ += "    float " + fl + " = floor(" + in[0] + " / " + F(step) +
                 ") * " + F(step) + ";\n";
        body_ += "    float " + t + " = (" + in[0] + " - " + fl + ") / " +
                 F(step) + ";\n";
        line(0, FL, "(" + fl + " + " + F(step * std::get<float>(param(1))) +
                        " * " + t + " * " + t + " * (3.0 - 2.0 * " + t + "))");
        break;
      }
      case Id::Plateau: {
        const float h = std::get<float>(param(0)), s = std::get<float>(param(1));
        if (s < 0.0f)
          return Fail(node, "smoothness can't be negative");
        if (s == 0.0f) {
          line(0, FL, "min(" + in[0] + ", " + F(h) + ")");
          break;
        }
        const std::string t = "n" + std::to_string(id) + "_t";
        body_ += "    float " + t + " = clamp((" + in[0] + " - " + F(h - s) +
                 ") / " + F(2.0f * s) + ", 0.0, 1.0);\n";
        line(0, FL, "(" + in[0] + " >= " + F(h + s) + " ? " + F(h) + " : " +
                        in[0] + " + (" + F(h) + " - " + in[0] + ") * " + t +
                        " * " + t + " * (3.0 - 2.0 * " + t + "))");
        break;
      }

      case Id::SlopeErosion:
        line(0, FL, "(" + in[0] + " / (1.0 + length(vec2(" + in[1] + ", " +
                        in[2] + ")) * " + F(std::get<float>(param(0))) + "))");
        break;
      case Id::RidgeErosion: {
        const std::string t = "n" + std::to_string(id) + "_t";
        body_ += "    float " + t + " = min(length(vec2(" + in[1] + ", " +
                 in[2] + ")) * " + F(std::get<float>(param(0))) + ", 1.0);\n";
        line(0, FL, "(" + in[0] + " + ((1.0 - abs(" + in[0] + ")) - " + in[0] +
                        ") * " + t + ")");
        break;
      }
      case Id::AltitudeErosion: {
        const float strength = std::get<float>(param(0)),
                    lo = std::get<float>(param(1)),
                    hi = std::get<float>(param(2));
        if (lo == hi)
          return Fail(node, "min and max can't be equal");
        const std::string s = "n" + std::to_string(id) + "_s";
        body_ += "    float " + s + " = clamp((" + in[0] + " - " + F(lo) +
                 ") / " + F(hi - lo) + ", 0.0, 1.0);\n";
        line(0, FL, "(" + in[0] + " + " + in[1] + " * (" + F(1.0f - strength) +
                        " + " + s + " * " + s + " * (3.0 - 2.0 * " + s +
                        ") * " + F(strength) + "))");
        break;
      }

      case Id::Curve: {
        const auto* curve = std::get_if<Math::Curve>(&param(0));
        if (!curve || curve->points.empty())
          return Fail(node, "The curve has no points");
        line(0, FL, call(Curve(id, Math::CurveSampler(*curve)).c_str(),
                         {in[0]}));
        break;
      }

      case Id::SuperShape: {
        const auto f = [&](uint32_t i) { return F(std::get<float>(param(i))); };
        const std::string v = "n" + std::to_string(id) + "_shape";
        body_ += "    vec2 " + v + " = " +
                 call("graphSuperShape",
                      {in[0], in[1], in[2], in[3], in[4], in[5],
                       F(std::get<float>(param(6)) * 6.283185307179586f),
                       f(0), f(1), f(2), f(3), f(4), f(5)}) +
                 ";\n";
        line(0, FL, v + ".x");
        line(1, FL, v + ".y");
        break;
      }
      case Id::SuperShape3D: {
        const auto f = [&](uint32_t i) { return F(std::get<float>(param(i))); };
        const auto v3 = [&](uint32_t i) {
          return "vec3(" + f(i) + ", " + f(i + 1) + ", " + f(i + 2) + ")";
        };
        line(0, FL,
             call("graphSuperShape3D",
                  {"vec3(" + in[0] + ", " + in[1] + ", " + in[2] + ")", in[3],
                   v3(0), v3(3), v3(6), v3(9)}));
        break;
      }

      case Id::NormalFromHeight:
        line(0, CO,
             call("graphNormalFromHeight",
                  {in[0], "vec2(v_texcoord0.x, v_texcoord0.y)",
                   F(std::get<float>(param(0))),
                   EnumIndex(node, 2) == 0 ? "1.0" : "-1.0"}));
        break;

      default:
        return Fail(node, "it can't run in a shader; bake it into a .texture "
                          "and read that with Image Texture");
    }
    visiting_.erase(id);
    done_.insert(id);
    return true;
  }

private:
  const ProgramGraph& graph_;
  const NodeTypeDB& types_;
  Code& code_;
  std::string body_;
  std::string functions_;
  std::string error_;
  std::unordered_set<uint32_t> done_;
  std::unordered_set<uint32_t> visiting_;
  std::unordered_set<int> simplex_;  // stages whose functions are written
};

}  // namespace

bool Generate(const ProgramGraph& graph, Code& out, std::string& error) {
  out = {};
  const ProgramGraph::Node* output = nullptr;
  int outputs = 0;
  graph.ForEachNode([&](const ProgramGraph::Node& node) {
    if (node.type_id == static_cast<uint32_t>(Id::MaterialOutput)) {
      ++outputs;
      if (!output || node.id < output->id)
        output = &node;
    }
  });
  if (outputs != 1) {
    error = outputs ? "The graph has more than one Material Output"
                    : "The graph has no Material Output";
    return false;
  }

  Writer writer(graph, out);
  // base colour, metallic, roughness, normal, emission, alpha, occlusion
  std::vector<std::string> in;
  for (size_t i = 0; i < 7; ++i)
    in.push_back(writer.In(*output, i));
  if (writer.Failed()) {
    error = writer.Error();
    out = {};
    return false;
  }
  const bool normal = !output->inputs[3].connections.empty();

  std::string s =
      "$input v_worldPos, v_normal, v_texcoord0, v_tangent, v_bitangent, "
      "v_fade\n\n"
      "#include \"../common/common.sh\"\n"
      "#include \"../includes/lit.sh\"\n"
      "#include \"../includes/dither.sh\"\n\n"
      "// Made from a shader graph (PCG::ShaderGraph): materials/fs_lit.sc's\n"
      "// model, its inputs from the graph's Material Output\n\n"
      "uniform vec4 u_materialParams;  // z = alpha cutoff (0: none), "
      "w = 1: unlit\n"
      "uniform vec4 u_emissive;        // w = 1: double-sided\n";
  for (size_t k = 0; k < out.inputs.size(); ++k)
    s += "uniform vec4 u_graphInput" + std::to_string(k) + ";\n";
  for (size_t k = 0; k < out.samplers.size(); ++k)
    s += "SAMPLER2D(s_graph" + std::to_string(k) + ", " + std::to_string(k) +
         ");\n";
  s += "\n";
  s += kHelpers;
  s += "\n";
  s += writer.Functions();
  s += "void main()\n{\n"
       "    DitherDiscard(v_fade, gl_FragCoord.xy);\n"
       "    vec3 V = normalize(u_viewPos.xyz - v_worldPos);\n"
       "    // A double-sided surface seen from behind is lit as its back\n"
       "    vec3 N = normalize(v_normal);\n"
       "    if (u_emissive.w > 0.5 && dot(N, V) < 0.0) N = -N;\n\n";
  s += writer.Body();
  s += "\n    vec4 baseColor = vec4((" + in[0] + ").rgb, " + in[5] + ");\n"
       "    if (baseColor.a < u_materialParams.z) discard;\n";
  if (normal)
    s += "    N = graphNormal(N, v_tangent, v_bitangent, " + in[3] + ");\n";
  s += "    float metallic = clamp(" + in[1] + ", 0.0, 1.0);\n"
       "    float roughness = clamp(" + in[2] + ", 0.04, 1.0);\n"
       "    float occlusion = clamp(" + in[6] + ", 0.0, 1.0);\n\n"
       "    vec3 result = u_materialParams.w > 0.5\n"
       "        ? baseColor.rgb\n"
       "        : LitSurface(N, V, v_worldPos, gl_FragCoord.xy, "
       "baseColor.rgb,\n"
       "                     metallic, roughness, occlusion);\n"
       "    result += (" + in[4] + ").rgb;\n\n"
       "    // Output with gamma correction; the draw's blend state reads the "
       "alpha\n"
       "    gl_FragColor = vec4(toGamma(result), baseColor.a);\n}\n";
  out.fragment = std::move(s);

  // The depth passes' cut-outs: the alpha alone, its nodes written again
  // (their uniforms and samplers as the surface's: the same material binds
  // them)
  Writer depth(graph, out);
  const std::string alpha = depth.In(*output, 5);
  std::string declarations =
      "#include \"../common/common.sh\"\n"
      "#include \"../includes/dither.sh\"\n\n"
      "// Made from a shader graph (PCG::ShaderGraph): cut out where its "
      "alpha\n// is under the cutoff, for a masked material\n\n"
      "uniform vec4 u_materialParams;  // z = alpha cutoff\n";
  for (size_t k = 0; k < out.inputs.size(); ++k)
    declarations += "uniform vec4 u_graphInput" + std::to_string(k) + ";\n";
  for (size_t k = 0; k < out.samplers.size(); ++k)
    declarations += "SAMPLER2D(s_graph" + std::to_string(k) + ", " +
                    std::to_string(k) + ");\n";
  declarations += "\n" + std::string(kHelpers) + "\n" + depth.Functions();
  const std::string cut = "    DitherDiscard(v_fade, gl_FragCoord.xy);\n" +
                          depth.Body() + "    if (" + alpha +
                          " < u_materialParams.z) discard;\n";
  out.pre_pass =
      "$input v_viewNormal, v_viewDepth, v_fade, v_texcoord0\n\n" +
      declarations + "void main()\n{\n" + cut +
      "    gl_FragData[0] = vec4(normalize(v_viewNormal), 1.0);\n"
      "    gl_FragData[1] = vec4(v_viewDepth, 0.0, 0.0, 1.0);\n}\n";
  out.shadow = "$input v_depth, v_fade, v_texcoord0\n\n" + declarations +
               "void main()\n{\n" + cut + "}\n";
  return true;
}

namespace {

constexpr char kBase64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Encode(const std::vector<uint8_t>& bytes) {
  std::string out;
  out.reserve((bytes.size() + 2) / 3 * 4);
  for (size_t i = 0; i < bytes.size(); i += 3) {
    uint32_t v = bytes[i] << 16;
    if (i + 1 < bytes.size())
      v |= bytes[i + 1] << 8;
    if (i + 2 < bytes.size())
      v |= bytes[i + 2];
    out += kBase64[(v >> 18) & 63];
    out += kBase64[(v >> 12) & 63];
    out += i + 1 < bytes.size() ? kBase64[(v >> 6) & 63] : '=';
    out += i + 2 < bytes.size() ? kBase64[v & 63] : '=';
  }
  return out;
}

bool Decode(const std::string& text, std::vector<uint8_t>& out) {
  out.clear();
  uint32_t v = 0;
  int bits = 0;
  for (const char c : text) {
    if (c == '=')
      break;
    const char* at = std::strchr(kBase64, c);
    if (!at || !c)
      return false;
    v = (v << 6) | static_cast<uint32_t>(at - kBase64);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<uint8_t>((v >> bits) & 0xff));
    }
  }
  return true;
}

}  // namespace

nlohmann::json Write(const Asset& asset) {
  nlohmann::json shaders = nlohmann::json::object();
  for (const auto& [folder, bytes] : asset.shaders)
    shaders[folder] = Encode(bytes);
  return {{"version", 1}, {"graph", asset.graph}, {"shaders", shaders}};
}

bool Read(const nlohmann::json& in, Asset& asset) {
  asset = {};
  if (!in.is_object() || !in.contains("graph"))
    return false;
  asset.graph = in["graph"];
  if (const auto it = in.find("shaders"); it != in.end() && it->is_object())
    for (const auto& [folder, text] : it->items())
      if (text.is_string() &&
          !Decode(text.get<std::string>(), asset.shaders[folder]))
        return false;
  return true;
}

}  // namespace PCG::ShaderGraph
