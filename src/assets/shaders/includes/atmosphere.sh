// A planet-sized atmosphere (SkyAtmosphereComponent, Atmosphere::Uniforms):
// its shape and the sun's light through it. Include after common.sh

uniform vec4 u_sunDirection;      // xyz = towards the sun
uniform vec4 u_sunLuminance;      // rgb = the sun's radiance
uniform vec4 u_scatterParams;     // x = Mie anisotropy (g), y = Mie absorption per m, zw = space fade start, length
uniform vec4 u_betaR;             // rgb = Rayleigh scattering per m
uniform vec4 u_betaM;             // rgb = Mie scattering per m
uniform vec4 u_atmosphere;        // xyz = camera from the centre, w = ground radius
uniform vec4 u_atmosphereShape;   // x = top radius, y = Rayleigh, z = Mie scale height

#define PI 3.14159265359
#define SUN_SAMPLES 6  // towards the sun

// Where a ray from r0 along unit rd meets a sphere at the origin: near and
// far distances; (-1, -1) when it misses
vec2 raySphereIntersect(vec3 r0, vec3 rd, float sr) {
    float b = dot(r0, rd);
    float c = dot(r0, r0) - sr * sr;
    float d = b * b - c;
    if (d < 0.0) return vec2_splat(-1.0);
    float root = sqrt(d);
    return vec2(-b - root, -b + root);
}

// Rayleigh (x) and Mie (y) density at a point (from the centre)
vec2 density(vec3 p) {
    float height = max(length(p) - u_atmosphere.w, 0.0);
    return exp(-height / u_atmosphereShape.yz);
}

// Light left after the optical depth (Rayleigh, Mie)
vec3 extinction(vec2 depth) {
    vec3 mie = u_betaM.rgb + vec3_splat(u_scatterParams.y);
    return exp(-(u_betaR.rgb * depth.x + mie * depth.y));
}

// The sun's light through the air to a point (from the centre), the
// planet's shadow aside
vec3 sunTransmittanceAt(vec3 p, vec3 sunDir) {
    float far = raySphereIntersect(p, sunDir, u_atmosphereShape.x).y;
    float stride = max(far, 0.0) / float(SUN_SAMPLES);
    vec2 depth = vec2_splat(0.0);
    for (int i = 0; i < SUN_SAMPLES; ++i)
        depth += density(p + sunDir * (stride * (float(i) + 0.5))) * stride;
    return extinction(depth);
}

// The sun's light reaching a point (from the centre): none behind the
// planet
vec3 sunlightAt(vec3 p, vec3 sunDir) {
    if (raySphereIntersect(p, sunDir, u_atmosphere.w).x > 0.0)
        return vec3_splat(0.0);
    return sunTransmittanceAt(p, sunDir);
}
