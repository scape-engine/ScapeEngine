$input v_ndc
#include "../common/common.sh"
#include "../includes/atmosphere.sh"

// A cloud layer round a planet (VolumetricCloudPass), ray-marched through
// tiled noise volumes (Schneider 2015) and lit by the sun through the air
// and the cloud, with multiple scattering octaves (Hillaire 2016), and by
// the air's sky light at each point. Writes the light (with the sky's
// exposure) and what is left of the scene behind (transmittance) at half
// resolution, and how far along the ray the cloud is (for
// fs_volumetric_cloud_temporal)

SAMPLER2D(s_cloudDepth, 0);   // linear view depth, 0 = background
SAMPLER3D(s_cloudShape, 1);
SAMPLER3D(s_cloudDetail, 2);
SAMPLER2D(s_cloudAmbient, 3); // the air's sky light (Atmosphere::IrradianceTable)
SAMPLER2D(s_cloudWeather, 4); // the weather map (WeatherMapComponent), red: cloud

uniform vec4 u_skyLight;      // rgb = colour * intensity, w = 1 if enabled
                              // (scales the air's sky light)
uniform vec4 u_cloudLayer;    // x = bottom, y = top, z = ground radius, w = max distance
uniform vec4 u_cloudShape;    // x = coverage, y = density, z = 1 / shape scale, w = 1 / detail scale
uniform vec4 u_cloudWind;     // xyz = shape offset, w = detail strength
uniform vec4 u_cloudAlbedo;   // rgb = albedo, w = phase blend
uniform vec4 u_cloudAmbient;  // rgb = the sky's light per unit of the sun's, w = 1 if used
uniform vec4 u_cloudPhase;    // x = g, y = g2, z = MS contribution, w = MS occlusion
uniform vec4 u_cloudCamera;   // xyz = camera from the centre, w = exposure
uniform vec4 u_cloudBasis[4]; // right / P00, up / P11, forward (w = MS
                              // eccentricity), detail offset (w = samples)
uniform vec4 u_cloudScreen;   // xy = depth texels per pixel
uniform vec4 u_cloudProfile;  // density over the height: rises x..y, falls z..w
uniform vec4 u_cloudWeather;  // x = the map's weight (0: none), y = map scale, z = texels per metre per pixel
uniform vec4 u_cloudWeatherReads; // xyz = each read's scroll, w = cover term
uniform vec4 u_cloudWeatherShape; // xyz = each read's exponent, w = event cover
uniform vec4 u_cloudTemporal; // x = this frame's jitter offset

#define MAX_SAMPLES 128
#define LIGHT_SAMPLES 6
#define FAR_SAMPLES 4   // through the layer's far side, towards the sun
#define OCTAVES 3

float remap(float value, float low, float high, float newLow, float newHigh) {
    return newLow + (value - low) / (high - low) * (newHigh - newLow);
}

float henyeyGreenstein(float mu, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(1.0 + g2 - 2.0 * g * mu, 1.5));
}

float phase(float mu, float scale) {
    return mix(henyeyGreenstein(mu, u_cloudPhase.x * scale),
               henyeyGreenstein(mu, u_cloudPhase.y * scale), u_cloudAlbedo.w);
}

// Height in the layer, 0 at the bottom, 1 at the top
float layerHeight(vec3 p) {
    return saturate((length(p) - u_cloudLayer.x) / (u_cloudLayer.y - u_cloudLayer.x));
}

// The weather map's cover at p (from the centre), as fs_cloud_shell reads
// its map: equirect round the centre, three scrolled and shaped reads, the
// cover term; its mip by the footprint of a pixel at p's distance
float weatherMapCover(vec3 p) {
    vec3 d = normalize(p);
    float u = atan2(-d.z, d.x) * 0.15915494;
    float v = asin(-d.y) * 0.31830987 + 0.5;
    vec2 uv = vec2(u, v);
    if (u_cloudWeather.y != 1.0) {
        float wrapped = fract(u);
        uv = vec2((0.5 - abs(wrapped - 0.5)) * u_cloudWeather.y, (v - 0.5) * u_cloudWeather.y + 0.5);
    }
    float lod = log2(max(length(p - u_cloudCamera.xyz) * u_cloudWeather.z, 1.0));
    vec4 reads = u_cloudWeatherReads;
    vec4 shape = u_cloudWeatherShape;
    float clouds =
        sin(pow(max(texture2DLod(s_cloudWeather, uv + vec2(reads.x, 0.0), lod).x, 0.0), shape.x) * 0.785398) +
        sin(pow(max(texture2DLod(s_cloudWeather, uv + vec2(reads.y, 0.0), lod).x, 0.0), shape.y) * 0.785398) +
        sin(pow(max(texture2DLod(s_cloudWeather, uv + vec2(reads.z, 0.0), lod).x, 0.0), shape.z) * 0.785398);
    float coverTerm = reads.w * 0.75 + reads.w * 0.3125 * shape.w;
    return smoothstep(0.05, 0.8, saturate(clouds + coverTerm) * (clamp(reads.w, -0.9, 0.0) + 1.0));
}

// Cloud density at p (from the centre), 0..1; the detail erodes the edges
float cloudDensity(vec3 p, bool detailed) {
    float h = layerHeight(p);
    vec4 profile = u_cloudProfile;
    float gradient = saturate((h - profile.x) / max(profile.y - profile.x, 1e-4)) *
                     saturate((profile.w - h) / max(profile.w - profile.z, 1e-4));
    // Weather: where clouds grow, from the shape volume read ~7.7 times
    // coarser (an uneven ratio, so its tiles and the shape's never line up)
    // and skewed off the planet's axes. It also warps the shape lookup, so
    // no two of the shape's repeats line up the same
    // TODO: a weather map texture (UE's), painted or generated
    // TODO: a slight repeating pattern still shows on wide views: refine
    // the weather and warp, or a larger or second shape volume
    vec3 weatherAt = vec3(p.x + 0.31 * p.z, p.y, p.z - 0.27 * p.x);
    vec4 weatherSample = texture3DLod(s_cloudShape,
                                      weatherAt * u_cloudShape.z * 0.13 + u_cloudWind.xyz * 0.13,
                                      0.0);
    float weather = weatherSample.g;
    vec3 warp = (weatherSample.rba - 0.5) * 1.5;  // in shape tiles

    vec4 low = texture3DLod(s_cloudShape, p * u_cloudShape.z + u_cloudWind.xyz + warp, 0.0);
    float fbm = low.g * 0.625 + low.b * 0.25 + low.a * 0.125;
    float base = saturate(remap(low.r, fbm - 1.0, 1.0, 0.0, 1.0)) * gradient;
    float coverage = saturate(u_cloudShape.x * (weather * 2.4 - 0.2));
    if (u_cloudWeather.x > 0.0)
        coverage = mix(coverage, weatherMapCover(p), u_cloudWeather.x);
    float density = saturate(remap(base, 1.0 - coverage, 1.0, 0.0, 1.0));
    if (!detailed || density <= 0.0)
        return density;

    vec3 high = texture3DLod(s_cloudDetail, p * u_cloudShape.w + u_cloudBasis[3].xyz, 0.0).rgb;
    float detail = high.r * 0.625 + high.g * 0.25 + high.b * 0.125;
    // Wispy at the bottom, billowy higher up
    detail = mix(detail, 1.0 - detail, saturate(h * 10.0));
    return saturate(remap(density, detail * u_cloudWind.w, 1.0, 0.0, 1.0));
}

// The sky's light on a level surface at a point (from the air's centre),
// per unit of the sun's: by the sun's height there and the point's in the
// air (none above it)
vec3 skyLightAt(vec3 p, vec3 sunDir) {
    float r = length(p);
    float height = (r - u_atmosphere.w) / (u_atmosphereShape.x - u_atmosphere.w);
    if (height > 1.0)
        return vec3_splat(0.0);
    vec2 uv = vec2(dot(p / r, sunDir) * 0.5 + 0.5, saturate(height));
    return texture2DLod(s_cloudAmbient, uv, 0.0).rgb;
}

// How much of the sun a point (from the centre) sees past the planet: the
// shadow's edge eased over a twilight band, not cut
float planetShadow(vec3 p, vec3 sunDir, float ground) {
    float along = dot(p, sunDir);
    if (along >= 0.0)
        return 1.0;
    return smoothstep(ground * 0.92, ground * 1.02, length(p - along * sunDir));
}

void main() {
    vec3 dir =normalize(u_cloudBasis[2].xyz + v_ndc.x * u_cloudBasis[0].xyz +
                         v_ndc.y * u_cloudBasis[1].xyz);
    vec3 camera = u_cloudCamera.xyz;
    float bottom = u_cloudLayer.x;
    float top = u_cloudLayer.y;

    // --- 1. The view ray through the layer ---
    // From where it enters to where it leaves for good or meets the
    // ground: a ray under the layer's bottom sphere comes back into the
    // layer beyond it (no cut where rays start to miss that sphere); the
    // gap between has no density
    vec2 outer = raySphereIntersect(camera, dir, top);
    vec2 ground = raySphereIntersect(camera, dir, u_cloudLayer.z);
    float radius = length(camera);
    float start = 0.0;
    if (radius > top)
        start = outer.x > 0.0 ? outer.x : outer.y;
    else if (radius < bottom)
        start = raySphereIntersect(camera, dir, bottom).y;
    float end = outer.y;
    if (ground.x > 0.0)
        end = min(end, ground.x);
    float maxDistance = u_cloudLayer.w;
    end = min(end, start + maxDistance);

    // In front of the scene
    float depth = texture2DLod(s_cloudDepth, gl_FragCoord.xy * u_cloudScreen.xy, 0.0).r;
    if (depth > 0.0)
        end = min(end, depth / max(dot(dir, u_cloudBasis[2].xyz), 1e-4));

    if (end <= start) {
        gl_FragData[0] = vec4(0.0, 0.0, 0.0, 1.0);
        gl_FragData[1] = vec4_splat(1.0e6);
        return;
    }

    // --- 2. Light reaching the layer ---
    // The sun through the air and the sky's light, found again along the
    // ray every layer thickness (it crosses day and night on a small planet)
    vec3 sunDir = normalize(u_sunDirection.xyz);
    vec3 sunLight = vec3_splat(0.0);
    vec3 skyLight = vec3_splat(0.0);
    float sunFound = -1.0e9;
    float mu = dot(dir, sunDir);
    float eccentricity = u_cloudBasis[2].w;

    // --- 3. March ---
    // A sample every 16th of the layer's thickness, up to the budget: short
    // rays (looking up or down) take few, long ones the most
    float samples = clamp(ceil((end - start) * 16.0 / (top - bottom)), 8.0,
                          u_cloudBasis[3].w);
    float stride = (end - start) / samples;
    float lightStride = (top - bottom) / float(LIGHT_SAMPLES * 2);
    // Per pixel offset (interleaved gradient noise) breaks up banding, moved
    // on each frame
    float jitter = frac(52.9829189 * frac(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))) +
                        u_cloudTemporal.x);
    vec3 light = vec3_splat(0.0);
    float transmittance = 1.0;
    float cloudDistance = 0.0;  // along the ray, weighted by the light it stops
    for (int i = 0; i < MAX_SAMPLES; ++i) {
        if (float(i) >= samples || transmittance < 0.01)
            break;
        float t = stride * (float(i) + jitter);
        vec3 p = camera + dir * (start + t);
        // Faded over the last quarter of the tracing distance, not cut
        float fade = saturate((maxDistance - t) / (0.25 * maxDistance));
        float extinction = cloudDensity(p, true) * u_cloudShape.y * fade;
        if (extinction <= 0.0)
            continue;

        // Towards the sun, through the cloud
        float opticalDepth = 0.0;
        for (int j = 0; j < LIGHT_SAMPLES; ++j) {
            vec3 q = p + sunDir * (lightStride * (float(j) + 0.5));
            opticalDepth += cloudDensity(q, false) * u_cloudShape.y * lightStride;
        }
        // From the night side the sun's light comes through the layer's day
        // side, across the gap round the planet (the planet's own shadow
        // is planetShadow's)
        vec2 gap = raySphereIntersect(p, sunDir, bottom);
        if (gap.x > 0.0) {
            float far0 = gap.y;
            float far1 = raySphereIntersect(p, sunDir, top).y;
            float farStride = (far1 - far0) / float(FAR_SAMPLES);
            for (int k = 0; k < FAR_SAMPLES; ++k) {
                vec3 q = p + sunDir * (far0 + farStride * (float(k) + 0.5));
                opticalDepth += cloudDensity(q, false) * u_cloudShape.y * farStride;
            }
        }

        // Multiple scattering as fainter, wider, less occluded octaves
        float a = 1.0;
        float b = 1.0;
        float c = 1.0;
        float sun = 0.0;
        for (int o = 0; o < OCTAVES; ++o) {
            sun += a * phase(mu, c) * exp(-b * opticalDepth);
            a *= u_cloudPhase.z;
            b *= u_cloudPhase.w;
            c *= eccentricity;
        }
        if (t - sunFound > top - bottom) {
            vec3 inAir = u_atmosphere.xyz + dir * (start + t);
            sunLight = sunTransmittanceAt(inAir, sunDir) * u_sunLuminance.rgb;
            if (u_cloudAmbient.w > 0.5)
                skyLight = u_cloudAmbient.rgb * u_sunLuminance.rgb;
            else if (u_skyLight.w > 0.5)
                skyLight = skyLightAt(inAir, sunDir) * u_sunLuminance.rgb *
                           u_skyLight.rgb;
            sunFound = t;
        }
        // The planet's shadow; the sky's light, less low in the layer
        float lit = planetShadow(p, sunDir, u_cloudLayer.z);
        float h = layerHeight(p);
        vec3 scattered = u_cloudAlbedo.rgb * extinction *
                         (sunLight * (sun * lit) + skyLight * mix(0.5, 1.0, h));

        // Energy conserving over the step (Hillaire 2015)
        float stepTransmittance = exp(-extinction * stride);
        light += transmittance * scattered * (1.0 - stepTransmittance) / extinction;
        cloudDistance += (start + t) * transmittance * (1.0 - stepTransmittance);
        transmittance *= stepTransmittance;
    }

    float cover = 1.0 - transmittance;
    gl_FragData[0] = vec4(light * u_cloudCamera.w, transmittance);
    gl_FragData[1] = vec4_splat(cover > 1e-3 ? cloudDistance / cover : end);
}
