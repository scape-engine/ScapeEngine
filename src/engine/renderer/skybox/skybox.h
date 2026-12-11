#ifndef SKYBOX_H
#define SKYBOX_H

#include <bgfx/bgfx.h>
#include <bx/math.h>

#include "engine/memory/resource_manager.h"
#include "engine/renderer/shaders/shader_manager.h"
#include "engine/renderer/skybox/atmosphere.h"

// Display settings of the sky
struct SkyboxParams {
  float sun_angular_radius = 0.0465f;  // radians
  float bloom = 1.0f;
  float exposure = 0.25f;
};

// Draws the sky: the atmosphere and sun of an AtmosphereView (Rayleigh and
// Mie scattering, ray-marched, or graded by its SkyGrade; fs_skybox.sc), the
// stars when it's dark
class Skybox {
public:
  Skybox() = default;

  void Create(ShaderManager* ShaderManager);
  void Destroy();

  // What to draw from where: the atmosphere and sun, and the viewpoint
  // (world space) the sky is seen from, captures included
  void SetView(const AtmosphereView& view, const glm::vec3& viewpoint);
  const AtmosphereView& GetView() const { return view_; }

  void SetParams(const SkyboxParams& params) { params_ = params; }
  // Whether it draws its sun's disk (not when the sun shows its own: a
  // SkyDiskComponent)
  void SetSunDisk(bool sun_disk) { sun_disk_ = sun_disk; }
  const SkyboxParams& GetParams() const { return params_; }

  // Submit a draw for the skybox to the given view.
  // If useInverseViewProj==true: we compute inverse(view/proj) and set
  // u_viewInv/u_projInv accordingly (this matches your main skybox path). If
  // false: we assume the caller passed a "rotation-only" view (e.g.,
  // reflection) and set uniforms directly
  // If capture==true: linear HDR output without the sun disk or depth test,
  // for sky light cubemap faces
  void Submit(bgfx::ViewId viewId, const float* viewMatrix,
              const float* projMatrix, bool useInverseViewProj,
              bool capture = false);

  // Rebuild quad only
  void CreateFullscreenQuad();

private:
  // Geometry for fullscreen quad
  struct ScreenPosVertex {
    float x, y;
    static bgfx::VertexLayout layout;
    static void initLayout() {
      if (!layout.m_stride) {
        layout.begin()
            .add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float)
            .end();
      }
    }
  };

  // Handles
  bgfx::ProgramHandle _skyProgram = BGFX_INVALID_HANDLE;
  bgfx::VertexBufferHandle _skyVbh = BGFX_INVALID_HANDLE;
  bgfx::IndexBufferHandle _skyIbh = BGFX_INVALID_HANDLE;

  // Uniforms
  bgfx::UniformHandle _paramsUniform = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle space_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle grade_suns_uniform_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle _viewInvUniform = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle _projInvUniform = BGFX_INVALID_HANDLE;
  Atmosphere::Uniforms atmosphere_uniforms_;

  SkyboxParams params_;
  bool sun_disk_ = true;
  AtmosphereView view_;
  glm::vec3 viewpoint_ = glm::vec3(0.0f);
};

#endif  // SKYBOX_H
