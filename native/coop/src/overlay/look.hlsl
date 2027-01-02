// The Ivalice picture (look.cpp), compiled into look_shaders.inc by tools/gen_overlay_shaders.py.
Texture2D scene : register(t0);
Texture2D light : register(t1);
SamplerState linear_clamp : register(s0);

static const float3 LUMA = float3(0.299, 0.587, 0.114);
static const float3 SHADE = float3(0.96, 1.00, 1.16);
static const float3 SUN = float3(1.13, 1.00, 0.86);
static const float TINT = 0.85;
static const float GREEN_TURN = 9.0;      // degrees
static const float SHARPEN = 0.35;
static const float SHARPEN_FROM = 0.02;
static const float GLOW = 0.6;
static const float GLOW_FROM = 0.45;
static const float GLOW_LINES = 192.0;    // height of the largest glow target

struct ps_in {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

ps_in vs_main(uint id : SV_VertexID)
{
    ps_in o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

float hue_of(float3 c)
{
    const float hi = max(c.r, max(c.g, c.b));
    const float d = hi - min(c.r, min(c.g, c.b));
    const float k = 60.0 / max(d, 1e-5);
    const float h = hi == c.r ? (c.g - c.b) * k : hi == c.g ? 120.0 + (c.b - c.r) * k : 240.0 + (c.r - c.g) * k;
    return h < 0.0 ? h + 360.0 : h;
}

float bell(float x, float centre, float width)
{
    const float t = (x - centre) / width;
    return exp(-t * t);
}

float3 turn_greens(float3 c)
{
    const float hi = max(c.r, max(c.g, c.b));
    const float lo = min(c.r, min(c.g, c.b));
    float h = hue_of(c);
    h += GREEN_TURN * bell(h, 62.0, 24.0);
    const float3 pure = saturate(abs(frac(h / 360.0 + float3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0);
    return lo + (hi - lo) * pure;
}

float3 grade(float3 c)
{
    c = saturate(c);
    c += 0.25 * (c * c * (3.0 - 2.0 * c) - c);
    c = turn_greens(pow(abs(c), 1.0 / 1.08));
    const float l = dot(c, LUMA);
    float3 o = c * (1.0 + TINT * (lerp(SHADE, SUN, smoothstep(0.1, 0.6, l)) - 1.0));
    c = saturate(o * (l / max(dot(o, LUMA), 1e-4)));
    const float s = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    const float grass = bell(hue_of(c), 75.0, 35.0);
    const float m = dot(c, LUMA);
    return saturate(m + (c - m) * (1.0 + 0.12 * (1.0 - 0.6 * grass) * (1.0 - 0.5 * s)));
}

float3 bright(float2 uv, float lod)
{
    const float3 c = grade(scene.SampleLevel(linear_clamp, uv, lod).rgb);
    return c * (2.0 * saturate((dot(c, LUMA) - GLOW_FROM) / (1.0 - GLOW_FROM)));
}

float4 ps_bright(ps_in i) : SV_Target
{
    float w, h, levels;
    scene.GetDimensions(0, w, h, levels);
    const float lod = clamp(log2(h / GLOW_LINES) - 1.0, 0.0, levels - 1.0);
    const float2 q = 0.25 * float2(ddx(i.uv.x), ddy(i.uv.y));
    return float4(0.25 * (bright(i.uv - q, lod) + bright(i.uv + q, lod) + bright(i.uv + float2(q.x, -q.y), lod) +
                          bright(i.uv + float2(-q.x, q.y), lod)), 1.0);
}

float4 ps_copy(ps_in i) : SV_Target
{
    return float4(scene.SampleLevel(linear_clamp, i.uv, 0).rgb, 1.0);
}

float4 blur(float2 uv, float2 texel, float sigma)
{
    float3 sum = 0.0;
    float weight = 0.0;
    [unroll] for (int k = -5; k <= 5; ++k) {
        const float w = exp(-0.5 * k * k / (sigma * sigma));
        sum += w * scene.SampleLevel(linear_clamp, uv + k * texel, 0).rgb;
        weight += w;
    }
    return float4(sum / weight, 1.0);
}

float4 ps_near_x(ps_in i) : SV_Target { return blur(i.uv, float2(ddx(i.uv.x), 0.0), 0.76); }
float4 ps_near_y(ps_in i) : SV_Target { return blur(i.uv, float2(0.0, ddy(i.uv.y)), 0.76); }
float4 ps_mid_x(ps_in i) : SV_Target { return blur(i.uv, float2(ddx(i.uv.x), 0.0), 1.33); }
float4 ps_mid_y(ps_in i) : SV_Target { return blur(i.uv, float2(0.0, ddy(i.uv.y)), 1.33); }
float4 ps_far_x(ps_in i) : SV_Target { return blur(i.uv, float2(ddx(i.uv.x), 0.0), 1.65); }
float4 ps_far_y(ps_in i) : SV_Target { return blur(i.uv, float2(0.0, ddy(i.uv.y)), 1.65); }

// Cubic B-spline in four bilinear taps: the small target shows no blocks at any screen size.
float3 glow_at(float2 uv)
{
    float w, h;
    light.GetDimensions(w, h);
    const float2 size = float2(w, h);
    const float2 p = uv * size - 0.5;
    const float2 f = frac(p);
    const float2 b = floor(p) + 0.5;
    const float2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0;
    const float2 w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
    const float2 w3 = f * f * f / 6.0;
    const float2 g0 = w0 + w1;
    const float2 g1 = 1.0 - g0;
    const float2 a = (b - 1.0 + w1 / g0) / size;
    const float2 c = (b + 1.0 + w3 / g1) / size;
    return g0.y * (g0.x * light.SampleLevel(linear_clamp, a, 0).rgb + g1.x * light.SampleLevel(linear_clamp, float2(c.x, a.y), 0).rgb) +
           g1.y * (g0.x * light.SampleLevel(linear_clamp, float2(a.x, c.y), 0).rgb + g1.x * light.SampleLevel(linear_clamp, c, 0).rgb);
}

float4 ps_look(ps_in i) : SV_Target
{
    const float2 t = float2(ddx(i.uv.x), ddy(i.uv.y));
    const float3 c = scene.SampleLevel(linear_clamp, i.uv, 0).rgb;
    float3 soft = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            const float w = (x == 0 ? 0.4026 : 0.2987) * (y == 0 ? 0.4026 : 0.2987);
            soft += w * scene.SampleLevel(linear_clamp, i.uv + 1.1825 * float2(x, y) * t, 0).rgb;
        }
    }
    const float3 d = c - soft;
    float3 o = grade(c + sign(d) * max(abs(d) - SHARPEN_FROM, 0.0) * (SHARPEN / (1.0 - SHARPEN_FROM)));
    o = 1.0 - (1.0 - o) * (1.0 - saturate(glow_at(i.uv) * (GLOW / 3.0)));
    o = pow(abs(o), 1.0 / 1.05);
    const float noise = frac(52.9829189 * frac(dot(i.pos.xy, float2(0.06711056, 0.00583715)))) - 0.5;
    return float4(o + noise / 255.0, 1.0);
}
