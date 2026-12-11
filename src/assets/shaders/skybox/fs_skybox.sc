$input v_viewDir
#include "../common/common.sh"
#include "../includes/atmosphere.sh"
#include "../includes/sky_grade.sh"

// The sky of a planet-sized atmosphere (Skybox, SkyAtmosphereComponent):
// single Rayleigh and Mie scattering of the sun, ray-marched from the camera
// wherever it is, on the ground or in space; or graded by authored colours
// (sky_grade.sh), or a mix of the two

// --- Uniforms ---
uniform vec4 u_parameters;        // x = sun radius, y = bloom, z = exposure, w = time
uniform vec4 u_skyOutput;         // x = tonemap for display, y = draw sun disk, z = space colour through the air, w = graded share
// Towards the suns the graded sky shows halos of: xyz each, [0].w how many
uniform vec4 u_gradeSuns[3];
// Behind the air (SpaceSkyComponent): (side-on colour, power), (toward the
// sun, star brightness), (away from it, -); colours black without one
uniform vec4 u_spaceSky[3];

// --- Constants ---
#define SAMPLES 32     // along the view ray

// --- Noise Helpers ---
// Generates a pseudo-random number between 0 and 1 based on a 2D position.
float hash(vec2 p) {
    p = frac(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

// 3D value noise, for the galaxy band
float noise3D(vec3 p) {
    vec3 i = floor(p);
    vec3 f = frac(p);
    f = f * f * (3.0 - 2.0 * f); // Hermite smoothing
    float n = i.x + i.y * 57.0 + i.z * 113.0;

    return lerp(lerp(lerp(frac(sin(n + 0.0) * 43758.5453), frac(sin(n + 1.0) * 43758.5453), f.x),
                   lerp(frac(sin(n + 57.0) * 43758.5453), frac(sin(n + 58.0) * 43758.5453), f.x), f.y),
               lerp(lerp(frac(sin(n + 113.0) * 43758.5453), frac(sin(n + 114.0) * 43758.5453), f.x),
                   lerp(frac(sin(n + 170.0) * 43758.5453), frac(sin(n + 171.0) * 43758.5453), f.x), f.y), f.z);
}

float fbm(vec3 p) {
    float f = 0.0;
    float amp = 0.5;
    for(int i = 0; i < 4; i++) {
        f += amp * noise3D(p);
        p *= 2.02; // Shift frequency slightly to avoid artifacts
        amp *= 0.5;
    }
    return f;
}

// The space sky's colour along a view at `facing` (cos) to the sun
vec3 spaceColour(float facing) {
    vec3 base = u_spaceSky[0].rgb;
    vec3 end = facing > 0.0 ? u_spaceSky[1].rgb : u_spaceSky[2].rgb;
    return base + (end - base) * pow(abs(facing), u_spaceSky[0].w);
}

vec3 ACESTonemap(vec3 x) {
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

void main() {
    vec3 viewDir = normalize(v_viewDir);
    vec3 sunDir = normalize(u_sunDirection.xyz);
    vec3 sunLight = u_sunLuminance.rgb;
    vec3 camera = u_atmosphere.xyz;
    float groundRadius = u_atmosphere.w;
    float topRadius = u_atmosphereShape.x;

    // --- 1. The view ray inside the air ---
    // From the camera, or where it enters from space, to where it leaves
    // or meets the ground
    vec2 top = raySphereIntersect(camera, viewDir, topRadius);
    vec2 ground = raySphereIntersect(camera, viewDir, groundRadius);
    bool hitsGround = ground.x > 0.0;
    float start = max(top.x, 0.0);
    float end = hitsGround ? ground.x : top.y;
    float rayLength = max(end - start, 0.0);

    // Phase functions
    float mu = dot(viewDir, sunDir);
    float phaseR = 3.0 / (16.0 * PI) * (1.0 + mu * mu);
    float g = u_scatterParams.x;
    float phaseM = 3.0 / (8.0 * PI) * ((1.0 - g * g) * (1.0 + mu * mu)) / ((2.0 + g * g) * pow(1.0 + g * g - 2.0 * g * mu, 1.5));

    // --- 2. Single scattering along it ---
    vec3 sumR = vec3_splat(0.0);
    vec3 sumM = vec3_splat(0.0);
    vec2 viewDepth = vec2_splat(0.0);
    float stepSize = rayLength / float(SAMPLES);
    // Per pixel offset (interleaved gradient noise): thin haze between
    // samples shows as noise, not as rings
    float jitter = frac(52.9829189 * frac(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    for (int i = 0; i < SAMPLES; ++i) {
        vec3 p = camera + viewDir * (start + stepSize * (float(i) + jitter));
        vec2 d = density(p) * stepSize;
        viewDepth += d;
        vec3 light = sunlightAt(p, sunDir) * extinction(viewDepth);
        sumR += d.x * light;
        sumM += d.y * light;
    }
    vec3 viewTransmittance = extinction(viewDepth);
    vec3 skyColor = (sumR * u_betaR.rgb * phaseR + sumM * u_betaM.rgb * phaseM) * sunLight;

    // Faded to space over the viewer's heights in the space fade band, by
    // x (1 - (1 - x) x) of its share (the reference game's sky hand-over):
    // the air's glow and dimming both go, and so does the ground's cover:
    // from space the planet's own mesh covers its disc, so where the ground
    // sphere reaches past the mesh's edge space shows, not black
    float air = 1.0;
    if (u_scatterParams.w > 0.0) {
        float x = saturate((length(camera) - groundRadius - u_scatterParams.z) / u_scatterParams.w);
        air = 1.0 - x * (1.0 - (1.0 - x) * x);
        skyColor *= air;
        viewTransmittance = mix(vec3_splat(1.0), viewTransmittance, air);
    }
    float behindGround = hitsGround ? air : 0.0;

    // The graded sky, as the reference game's near a planet's ground: from
    // the camera to where the view leaves the air's top (SkyGradeTop()) or
    // meets the ground, fading to space as the scattered sky does
    float graded = u_skyOutput.w;
    vec3 gradedColor = vec3_splat(0.0);
    if (graded > 0.0) {
        vec3 eye = camera / groundRadius;
        vec2 shellHit = raySphereIntersect(eye, viewDir, SkyGradeTop());
        vec2 groundHit = raySphereIntersect(eye, viewDir, 1.0);
        if (shellHit.y > 0.0) {
            vec3 farPoint = eye + viewDir * (groundHit.x > 0.0 ? groundHit.x : shellHit.y);
            vec4 shade = SkyGradeShade(eye, farPoint, length(camera) - groundRadius, groundRadius, SkyGradeTop(),
                                       u_gradeSuns[0].xyz, u_gradeSuns[1].xyz, u_gradeSuns[2].xyz,
                                       u_gradeSuns[0].w);
            gradedColor = shade.rgb * shade.a * air;
        }
        skyColor *= 1.0 - graded;
        gradedColor *= graded;
    }

    // Below the horizon, as UE's: only the air in front of the ground glows
    // (the scene's terrain draws over it); ground albedo is for the light
    // the ground bounces back up
    // TODO: multiple scattering, with that bounce (UE's multiple
    // scattering LUT)

    // --- 3. Star Field Generation ---
    vec2 uv = vec2(atan2(viewDir.z, viewDir.x), asin(viewDir.y));
    vec3 stars = vec3_splat(0.0);
    float skyBrightness = dot(skyColor + gradedColor, vec3_splat(0.33));

    // Only draw stars if sky is dark
    if (skyBrightness < 0.1 && behindGround < 1.0) {
        vec2 starUV = uv * 200.0;
        vec2 id = floor(starUV);
        float n = hash(id);

        if (n > 0.95) { // Threshold for star sparsity
            float size = lerp(0.05, 0.25, hash(id * 99.0));
            float d = length(frac(starUV) - 0.5);
            float star = smoothstep(size, size * 0.5, d);
            // Twinkle effect
            float twinkle = sin(u_parameters.w * 5.0 + n * 100.0) * 0.5 + 0.5;
            stars = vec3_splat(star * 10.0 * twinkle);
        }

        // Milky Way Band
        vec3 galaxyNormal = normalize(vec3(0.5, 0.2, 1.0));
        float bandMask = exp(-abs(dot(viewDir, galaxyNormal)) * 3.5);
        if (bandMask > 0.01) {
             float gNoise = fbm(viewDir * 3.0);
             stars += vec3(0.1, 0.1, 0.15) * bandMask * gNoise;
        }
        stars *= (1.0 - smoothstep(0.0, 0.1, skyBrightness));
        stars *= viewTransmittance * u_spaceSky[1].w * (1.0 - behindGround);  // dimmed through the air
    }

    // Space behind the air, seen through it, or only as the air fades (with
    // no fade band, through it)
    vec3 space = spaceColour(mu) * viewTransmittance * (1.0 - behindGround);
    if (u_skyOutput.z < 0.5 && u_scatterParams.w > 0.0)
        space *= 1.0 - air;

    // --- 4. Sun Disk ---
    // Seen through the air; sky light captures leave it out, the
    // directional light already adds it
    float sunAngularSize = u_parameters.x;
    float sunEdge = smoothstep(sunAngularSize + 0.01, sunAngularSize - 0.005, acos(clamp(mu, -1.0, 1.0)));
    float sunVisible = 1.0 - behindGround;
    vec3 sunRender = sunLight * viewTransmittance * sunEdge * sunVisible * u_skyOutput.y;

    // --- 5. Compositing ---
    vec3 finalComp = skyColor + stars + sunRender;
    finalComp = finalComp * u_parameters.z; // Exposure

    // Sky light captures keep linear HDR radiance; the space sky's colours
    // and the graded sky's are display colours, as the fog's (not exposed or
    // tonemapped)
    if (u_skyOutput.x > 0.5) {
        finalComp = ACESTonemap(finalComp) + space + gradedColor; // HDR -> LDR
        finalComp = toGamma(finalComp);                           // Linear -> sRGB
    } else {
        finalComp += space + gradedColor;
    }

    gl_FragColor = vec4(finalComp, 1.0);
}
