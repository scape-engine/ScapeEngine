// The sky light's diffuse light (its projected SH, SkyLight). Include after
// sky_light.sh

SAMPLER2D(s_skySH, 5);

// Diffuse sky radiance for a normal, from the projected SH
vec3 SkyIrradiance(vec3 normal)
{
    vec3 irradiance = vec3_splat(0.0);
    for (int i = 0; i < 9; ++i)
    {
        vec2 uv = vec2((float(i) + 0.5) / 9.0, 0.5);
        vec3 coefficient = texture2DLod(s_skySH, uv, 0.0).rgb;
        irradiance += coefficient * ShCosineLobe(i) * ShBasis(i, normal);
    }
    return max(irradiance, vec3_splat(0.0));
}
