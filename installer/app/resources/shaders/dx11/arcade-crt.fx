// Arcade CRT presentation pass. Buffer layout matches DisplayConstantBuffer.
#ifndef CRT_GLOW
#define CRT_GLOW 100
#define CRT_BLEED 100
#define CRT_SCANLINES 100
#define CRT_MASK 100
#define CRT_VIGNETTE 100
#endif
cbuffer Display : register(b0)
{
    float4 source_rect;
    float4 target_rect;
    float2 source_size;
    float2 target_size;
    float2 target_resolution;
    float2 inv_target_resolution;
    float2 source_resolution;
    float2 inv_source_resolution;
};

Texture2D game_image : register(t0);
SamplerState linear_clamp : register(s0);

float3 linear_sample(float2 at, float2 low, float2 high)
{
    float3 rgb = game_image.SampleLevel(linear_clamp, clamp(at, low, high), 0).rgb;
    return rgb * rgb;
}

float4 ps_arcade_crt(float4 position : SV_Position) : SV_Target0
{
    float2 pixel = position.xy - target_rect.xy;
    float2 glass = pixel / target_size * 2.0 - 1.0;
    const float2 curvature = float2(CRT_WARP_X, CRT_WARP_Y) / 1000.0;
    float2 warped = glass * (1.0 + curvature * glass.yx * glass.yx);
    float2 uv = warped * 0.5 + 0.5;

    // Sample the projected image and scatter only light from bright neighbours.
    float2 source_delta = source_rect.zw - source_rect.xy;
    float2 tex = source_rect.xy + uv * source_delta;
    float2 low = source_rect.xy + inv_source_resolution * 0.5;
    float2 high = source_rect.zw - inv_source_resolution * 0.5;
    float2 ray = source_delta / float2(640.0, 448.0);
    float3 core = linear_sample(tex, low, high);
    float3 sides = (linear_sample(tex - float2(ray.x * 1.4, 0), low, high) +
                    linear_sample(tex + float2(ray.x * 1.4, 0), low, high)) * 0.5;
    float3 adjacent = (linear_sample(tex - float2(0, ray.y * 1.8), low, high) +
                       linear_sample(tex + float2(0, ray.y * 1.8), low, high)) * 0.5;
    float3 scatter = sides * 0.55 + adjacent * 0.45;
    float3 halo = max(scatter - 0.08, 0.0) * (0.27 * CRT_GLOW / 100.0);
    float3 picture = lerp(core, sides, 0.12 * CRT_BLEED / 100.0);

    // Broad beam on bright phosphors, narrow scanline gaps in the shadows.
    const float visible_lines = 224.0;
    float luminance = dot(picture, float3(0.2126, 0.7152, 0.0722));
    float line_distance = abs(frac(uv.y * visible_lines) - 0.5);
    float beam_width = lerp(0.22, 0.40, sqrt(saturate(luminance)));
    float beam = exp2(-1.6 * (line_distance / beam_width) * (line_distance / beam_width));
    float scan_strength = smoothstep(1.7, 4.0, target_size.y / visible_lines) * (CRT_SCANLINES / 100.0);
    picture *= lerp(1.0, 0.60 + 0.50 * beam, scan_strength);

    // Stagger the red, green and blue phosphor cells across alternate rows.
    float phase = frac((floor(pixel.x) + fmod(floor(pixel.y * 0.5), 2.0)) / 3.0);
    float3 phosphor = 0.83 + 0.25 *
        (1.0 - saturate(abs(phase - float3(0.0, 0.333333, 0.666667)) * 3.0));
    picture *= lerp(1.0, phosphor, smoothstep(450.0, 900.0, target_size.y) * (CRT_MASK / 100.0));

    // Rounded glass aperture with a pixel-wide falloff, independent of resolution.
    float2 corner = abs(warped) - 0.946;
    float edge = length(max(corner, 0.0)) + min(max(corner.x, corner.y), 0.0) - 0.054;
    float aperture = saturate(0.5 - edge / max(fwidth(edge), 0.0001));
    float vignette = 1.0 - (0.11 * CRT_VIGNETTE / 100.0) * saturate(dot(glass, glass) * 0.55);
    return float4(sqrt(saturate((picture + halo) * vignette)) * aperture, 1.0);
}
