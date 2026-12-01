#ifndef LIGHT_H
#define LIGHT_H

#include <bgfx/bgfx.h>
#include <bx/math.h>
#include <glm/glm.hpp>

namespace Light {

void Create();
void Destroy();

// Set light data at specific array index
void SetDirectionalLight(int index, const glm::vec3& direction,
                         const glm::vec3& ambient, const glm::vec3& diffuse,
                         const glm::vec3& specular);

void SetPointLight(int index, const glm::vec3& position,
                   const glm::vec3& ambient, const glm::vec3& diffuse,
                   const glm::vec3& specular, float constant, float linear,
                   float quadratic);

void SetSpotLight(int index, const glm::vec3& position,
                  const glm::vec3& direction, const glm::vec3& ambient,
                  const glm::vec3& diffuse, const glm::vec3& specular,
                  float innerCutoff, float outerCutoff, float constant,
                  float linear, float quadratic);

// `toward` (towards a light, normalised) held within `clamp` degrees of
// `up` (normalised): up turned toward it by its angle from up, mirrored past
// 90 and at most `clamp`, faded back to `toward` from `fade_start` over
// `fade_length` of `height`. Unchanged at 180 or more
glm::vec3 Held(const glm::vec3& toward, const glm::vec3& up, float height,
               float clamp, float fade_start, float fade_length);

// Set counts (ambient comes from the sky light, see sky_light.h); clears
// the atmosphere light
void SetLightCounts(int dirCount, int pointCount, int spotCount);

// The directional light lit through the atmosphere per pixel (the sky's
// sun, lit.sh), with the atmosphere's uniforms set (Atmosphere::Uniforms);
// -1: none
void SetAtmosphereLight(int index);

void ApplyUniforms();

// Getters
bgfx::UniformHandle GetSunDirectionUniform();
bgfx::UniformHandle GetSunLuminanceUniform();
bgfx::UniformHandle GetColorsUniform();
bgfx::UniformHandle GetCountsUniform();
}  // namespace Light

#endif  // LIGHT_H
