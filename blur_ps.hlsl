//see shape_vs.hlsl.  the passes that blur what's behind a glass panel, each drawn as one quad over its whole
//target, with Local from 0 to 1 across it.  The screen is shrunk to an eighth in two steps, then blurred at
//that size, which keeps the blur the same in design pixels at any window size

Texture2D source : register(t0);
SamplerState linear_sampler : register(s0);

cbuffer blur_constants : register(b0)
{
    float2 texel; //one texel of the source
    float2 direction; //(1, 0) to blur across, (0, 1) down
    float mode; //0 shrinks to a quarter, 1 to a half, 2 blurs
};

struct PS_INPUT
{
    float4 Pos : SV_POSITION;
    float2 Local : TEXCOORD0;
};

float4 main(PS_INPUT input) : SV_Target
{
    float2 uv = input.Local;
    if (mode < 0.5)
    {
        //each bilinear sample averages 2x2 texels, so four of them cover the 4x4 that become one
        return 0.25 * (source.Sample(linear_sampler, uv + texel * float2(-1.0, -1.0)) +
                       source.Sample(linear_sampler, uv + texel * float2(1.0, -1.0)) +
                       source.Sample(linear_sampler, uv + texel * float2(-1.0, 1.0)) +
                       source.Sample(linear_sampler, uv + texel * float2(1.0, 1.0)));
    }
    if (mode < 1.5)
        return source.Sample(linear_sampler, uv);
    //a 9 tap gaussian in five bilinear samples
    float2 step = direction * texel;
    float3 c = source.Sample(linear_sampler, uv).rgb * 0.2270270270;
    c += (source.Sample(linear_sampler, uv + step * 1.3846153846).rgb +
          source.Sample(linear_sampler, uv - step * 1.3846153846).rgb) * 0.3162162162;
    c += (source.Sample(linear_sampler, uv + step * 3.2307692308).rgb +
          source.Sample(linear_sampler, uv - step * 3.2307692308).rgb) * 0.0702702703;
    return float4(c, 1.0);
}
