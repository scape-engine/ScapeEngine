// A sky graded by authored colours (SkyGrade, SkyGradeParams), as the
// reference game shades a planet's: the sun's light scattered from a point
// to the viewer, marched in steps through an atmosphere a share of the
// radius deep, coloured by a sky gradient and up to three suns' halos. In
// radii throughout, the centre at the origin. Include after common.sh

uniform vec4 u_atmosphereAir;     // x = depth (share of the radius), y = march steps
uniform vec4 u_atmosphereFade;    // x = fog fade height, y = fog fade length, z = density from 300 km, w = upper start
uniform vec4 u_atmosphereScattering;       // x = horizon, y = density, z = brightness, w = rayleigh
uniform vec4 u_atmosphereSpaceScattering;  // the same from space
uniform vec4 u_atmosphereSky;          // rgb, w = alpha
uniform vec4 u_atmosphereSkyUpper;     // rgb, w = solar mie g
uniform vec4 u_atmosphereSkySolar;     // rgb, w = scale
uniform vec4 u_atmosphereSkyGradient;  // xyz = per channel speed, w = scale
uniform vec4 u_atmosphereHorizon;      // rgb, w = alpha
uniform vec4 u_atmosphereSun;          // rgb, w = mie g
uniform vec4 u_atmosphereSpaceSun;     // rgb, w = mie g
uniform vec4 u_atmosphereSunParams;    // x = strength, y = from space, zw = suns 2 and 3 mie g

// Henyey-Greenstein as the game writes it (Cornette-Shanks)
float MiePhase(float g, float c)
{
    return 1.5 * ((1.0 - g * g) / (g * g + 2.0)) * (c * c + 1.0) /
           pow(max(g * -2.0 * c + (g * g + 1.0), 0.0), 1.5);
}

vec3 RgbToHsv(vec3 c)
{
    vec4 p = c.y < c.z ? vec4(c.z, c.y, -1.0, 0.6666667) : vec4(c.y, c.z, 0.0, -0.33333334);
    vec4 q = c.x < p.x ? vec4(p.xyw, c.x) : vec4(c.x, p.yzx);
    float d = q.x - min(q.w, q.y);
    return vec3(abs(q.z + (q.w - q.y) / (6.0 * d + 1e-10)), d / (q.x + 1e-10), q.x);
}

vec3 HsvToRgb(vec3 c)
{
    vec3 k = clamp(abs(fract(c.xxx + vec3(1.0, 0.6666667, 0.33333334)) * 6.0 - 3.0) - 1.0, 0.0, 1.0);
    return mix(vec3_splat(1.0), k, c.y) * c.z;
}

// erfc-like term of the sun's optical depth through the air (Chapman)
float ChapmanTerm(float x)
{
    float d = abs(x) * 0.27696806 + 1.0;
    float i = 1.0 / d;
    return i * (i * (-0.0958798 + 0.7478556 / d) + 0.34802419) * exp2(-abs(x) * abs(x) * 0.5);
}

// The air's top, in radii
float SkyGradeTop()
{
    return 1.0 + u_atmosphereAir.x;
}

// The graded sky seen from `eye` towards `shell_point` (radii; the air's top
// at SkyGradeTop()), the viewer `altitude` metres over the sphere of
// `radius`, the air's top drawn at `scale` radii (SkyGradeTop() near the
// ground); towards the suns
// L, L2, L3, `suns` of them (at most 3). rgb: its light, a: its alpha
vec4 SkyGradeShade(vec3 eye, vec3 shell_point, float altitude, float radius, float scale,
                   vec3 L, vec3 L2, vec3 L3, float suns)
{
    float horizon = min(u_atmosphereScattering.x, 0.35);
    float top = SkyGradeTop();
    float space = clamp((altitude + radius * (top - scale) - u_atmosphereFade.x) / u_atmosphereFade.y, 0.0, 1.0);
    float density = mix(u_atmosphereScattering.y,
                        mix(u_atmosphereSpaceScattering.y, u_atmosphereFade.z,
                            clamp((altitude - 300000.0) * 1.6666667e-06, 0.0, 1.0)),
                        space);
    float rayleigh = mix(u_atmosphereScattering.w, u_atmosphereSpaceScattering.w, space);
    float g1 = mix(u_atmosphereSun.w, u_atmosphereSpaceSun.w, space);
    float g2 = mix(u_atmosphereSun.w, u_atmosphereSunParams.z, space);
    float g3 = mix(u_atmosphereSun.w, u_atmosphereSunParams.w, space);
    vec3 sun = mix(u_atmosphereSun.rgb, u_atmosphereSpaceSun.rgb, space);

    // From the eye, or where its line leaves the air's top past it
    vec3 start = eye;
    vec3 ray = eye - shell_point;
    float ray_sq = dot(ray, ray);
    vec3 ray_dir = normalize(ray);
    float b = dot(eye, ray_dir);
    float disc = 2.0 * b * 2.0 * b + (dot(eye, eye) - top * top) * -4.0;
    if (disc >= 0.0 && ray_sq != 0.0)
    {
        vec3 hit = eye + ray_dir * (0.5 * (b * -2.0 + sqrt(disc)));
        vec3 to_point = hit - shell_point;
        vec3 to_eye = hit - eye;
        start = max(dot(to_point, to_point), dot(to_eye, to_eye)) > ray_sq ? eye : hit;
    }

    // The light reaching each step from the start to the point, dimmed by
    // the air between
    float light = 0.0;
    if (density != 0.0)
    {
        float steps = max(u_atmosphereAir.y, 1.0);
        vec3 seg = (shell_point - start) / steps;
        float step_len = length(seg) * 0.5;
        float k = 18.033678 / density;
        vec3 x = start;
        float sum = 0.0;
        float acc = 0.0;
        for (int i = 0; i < 64; i++)
        {
            if (float(i) >= steps) break;
            float r = length(x);
            float h = (1.0 - r) * k;
            float add = 0.0;
            if (h > -11.7027)
            {
                float e = exp2(h);
                acc += e;
                float depth = i > 0 ? acc * step_len : acc;
                if (h > depth * 1.442695 - 9.96578)
                {
                    float sun_len = length(L);
                    float along = dot(x, L / sun_len);
                    float perp = sqrt(r * r - along * along);
                    float sun_depth = 0.0;
                    if (perp >= 1e-16)
                    {
                        float q = k * inversesqrt(k * perp);
                        float a1 = along * q;
                        float a2 = (along + sun_len) * q;
                        float s1 = a1 > 0.0 ? 1.0 : -1.0;
                        float s2 = a2 > 0.0 ? 1.0 : -1.0;
                        sun_depth = max(exp2((-18.033678 / density) * perp + k - 0.5) * 2.128934 / (along * q - a2) *
                                            (-s1 * ChapmanTerm(a1) + (s2 * ChapmanTerm(a2) + (s1 - s2))),
                                        0.0);
                    }
                    add = e * exp2(rayleigh * -18.12944 * (sun_depth * sun_len + depth));
                }
            }
            sum += add;
            x += seg;
        }
        light = sum * step_len;
    }
    if (isnan(light)) light = 0.0;

    vec3 seg = shell_point - start;
    float seg_len = length(seg);
    float c = dot(normalize(L), seg) / seg_len;
    float r = mix(u_atmosphereSunParams.x, u_atmosphereSunParams.y, space) * rayleigh * (0.75 * (c * c + 1.0)) * light;
    float bright = r * mix(u_atmosphereScattering.z, u_atmosphereSpaceScattering.z, space);

    vec3 speed = u_atmosphereSkyGradient.xyz;
    vec3 colour = mix(u_atmosphereSkyUpper.rgb, u_atmosphereSky.rgb,
                      clamp(speed * (max(r - u_atmosphereFade.w, 0.0) * u_atmosphereSkyGradient.w), 0.0, 1.0));
    colour = mix(colour, u_atmosphereSkySolar.rgb,
                 clamp(vec3_splat(u_atmosphereSkySolar.w * MiePhase(u_atmosphereSkyUpper.w, c) * light) * speed, 0.0, 1.0));
    vec3 band_from = min(horizon * speed + 0.1, 0.45);
    vec3 band_to = max(-horizon * speed + 0.8, 0.451);
    vec3 band = vec3(smoothstep(band_from.x, band_to.x, bright), smoothstep(band_from.y, band_to.y, bright), smoothstep(band_from.z, band_to.z, bright));
    colour = mix(colour, u_atmosphereHorizon.rgb, clamp(band * speed, 0.0, 1.0));

    // The suns' halos; with more than one, each takes a hue turned from the
    // first's by its share of the circle
    suns = min(suns, 3.0);
    vec3 halo;
    if (suns <= 1.0)
    {
        halo = sun * MiePhase(g1, c) * light;
    }
    else
    {
        vec3 hsv = RgbToHsv(sun * sun * sun);
        halo = HsvToRgb(vec3(fract(hsv.x), hsv.yz)) * 0.9 * MiePhase(g1, c) * light;
        float c2 = dot(normalize(L2), seg) / seg_len;
        halo += HsvToRgb(vec3(fract(hsv.x + 1.0 / suns), hsv.yz)) * 0.7 * MiePhase(g2, c2) * light;
        if (suns > 2.0)
        {
            float c3 = dot(normalize(L3), seg) / seg_len;
            halo += HsvToRgb(vec3(fract(hsv.x + 2.0 / suns), hsv.yz)) * 0.3 * MiePhase(g3, c3) * light;
        }
    }
    colour += clamp(halo, 0.0, 64.0);

    float alpha = mix(mix(u_atmosphereSky.w, u_atmosphereHorizon.w, smoothstep(0.1, 0.55, bright)),
                      smoothstep(0.0, 0.18, r), space);
    return vec4(colour, alpha);
}
