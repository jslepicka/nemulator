//see shape_vs.hlsl.  a frosted glass panel: what's behind it, blurred (blur_ps.hlsl) and a little more
//saturated, under a tint, in a rounded rectangle.  Local is the position in pixels from the panel's top left
//corner, as in shape_rect_ps.hlsl

Texture2D blurred : register(t0);
SamplerState linear_sampler : register(s0);

cbuffer glass_constants : register(b0)
{
    float2 glass_size; //pixels
    float glass_radius;
    float glass_alpha;
    float4 glass_tint; //alpha is how much of the tint covers the blur
    float2 screen_size; //pixels
    float glass_saturation;
};

struct PS_INPUT
{
    float4 Pos : SV_POSITION;
    float2 Local : TEXCOORD0;
};

float4 main(PS_INPUT input) : SV_Target
{
    float2 half_size = glass_size * 0.5;
    float radius = min(glass_radius, min(half_size.x, half_size.y));
    float2 q = abs(input.Local - half_size) - (half_size - radius);
    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
    float coverage = saturate(0.5 - d);

    float3 c = blurred.Sample(linear_sampler, input.Pos.xy / screen_size).rgb;
    float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
    c = max(lerp(luma.xxx, c, glass_saturation), 0.0);
    c = lerp(c, glass_tint.rgb, glass_tint.a);
    return float4(c, coverage * glass_alpha);
}
