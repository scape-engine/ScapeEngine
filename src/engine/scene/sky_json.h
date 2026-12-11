#ifndef SKY_JSON_H
#define SKY_JSON_H

#include <nlohmann/json.hpp>

#include "engine/ecs/components/cloud_weather_component.h"
#include "engine/ecs/components/fog_weather_component.h"
#include "engine/ecs/components/height_fog_component.h"
#include "engine/ecs/components/sky_atmosphere_component.h"
#include "engine/ecs/components/sky_weather_component.h"
#include "engine/ecs/components/space_sky_component.h"
#include "engine/ecs/components/volumetric_cloud_component.h"
#include "engine/scene/glm_json.h"

// JSON of a sky's components, for scenes and generator settings alike
NLOHMANN_JSON_SERIALIZE_ENUM(
    AtmosphereTransformMode,
    {{AtmosphereTransformMode::PlanetTopAtComponentTransform, "planet_top"},
     {AtmosphereTransformMode::PlanetCenterAtComponentTransform,
      "planet_center"}})
NLOHMANN_JSON_SERIALIZE_ENUM(SunLighting,
                             {{SunLighting::Position, "position"},
                              {SunLighting::Direction, "direction"}})
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    SkyGrade, air_depth, march_steps, fog_fade_height, fog_fade_length,
    scattering, space_scattering, space_far_density, sky_colour,
    sky_upper_colour, sky_upper_start, sky_solar_colour, sky_gradient_speed,
    horizon_colour, sun_colour, space_sun_colour, sun_strength,
    space_sun_strength, space_sun2_g, space_sun3_g)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    SkyAtmosphereComponent, enabled_, transform_mode_, ground_radius_,
    atmosphere_height_, space_fade_start_, space_fade_length_, space_through_air_, graded_, grade_, ground_albedo_, rayleigh_scattering_,
    rayleigh_scattering_scale_, rayleigh_scale_height_, mie_scattering_,
    mie_scattering_scale_, mie_absorption_scale_, mie_anisotropy_,
    mie_scale_height_, sun_index_, sun_tint_, sun_lighting_, all_suns_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    VolumetricCloudComponent, enabled_, layer_bottom_altitude_, layer_height_,
    height_profile_, planet_radius_, coverage_, density_, shape_scale_, detail_scale_,
    detail_strength_, wind_, albedo_, fixed_ambient_, ambient_colour_,
    ambient_tinted_,
    phase_g_, phase_g2_, phase_blend_,
    multi_scattering_contribution_, multi_scattering_occlusion_,
    multi_scattering_eccentricity_, tracing_max_distance_,
    view_sample_count_scale_, fade_altitude_, fade_length_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DirectionalGradient, base_,
                                                toward_, away_, power_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SpaceSkyComponent, enabled_,
                                                gradient_, intensity_, stars_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SkyWeatherComponent::KindGrade,
                                                kind_, grade_)
// Its link is written by what saves it (SceneSerializer: by index or maker)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SkyWeatherComponent, enabled_,
                                                grades_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SunDarkeningComponent,
                                                enabled_, distance_, extent_,
                                                extent_scale_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FogSunlight, enabled_,
                                                thickness_, extinction_,
                                                multiplier_, strength_)
NLOHMANN_JSON_SERIALIZE_ENUM(FogBlend, {{FogBlend::Over, "Over"},
                                        {FogBlend::Replace, "Replace"}})
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    FogLayer, enabled_, blend_, density_, per_radius_, max_opacity_,
    ground_max_opacity_, min_height_, fade_start_, fade_length_,
    far_density_, far_start_, far_length_, gradient_, low_gradient_,
    colour_start_, colour_length_, near_colour_, near_distance_,
    nearest_colour_, nearest_distance_, sunlight_, follow_replace_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    HeightFogComponent, enabled_, space_, over_planets_, fog_sky_, colour_, density_, max_opacity_, far_colour_,
    far_density_, far_max_, sky_mip_, height_colour_, height_density_, height_offset_,
    height_band_, height_max_, height_fade_out_, sea_level_,
    height_cap_start_, height_cap_length_, height_cap_power_, shell_scale_,
    ground_reach_, planet_radius_, layers_)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FogGrade, colour_, density_,
                                                max_opacity_, height_colour_,
                                                height_density_, height_max_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FogWeatherComponent::KindGrade,
                                                kind_, grade_)
// Its link is written by what saves it (SceneSerializer: by index or maker)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FogWeatherComponent, enabled_,
                                                grades_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CloudGrade, coverage_,
                                                density_, detail_strength_,
                                                albedo_)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    CloudWeatherComponent::KindGrade, kind_, grade_)
// Its link is written by what saves it (SceneSerializer: by index or maker)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CloudWeatherComponent,
                                                enabled_, grades_)

#endif  // SKY_JSON_H
