#ifndef ENGINE_SETTINGS_H
#define ENGINE_SETTINGS_H

// Engine-wide settings a project keeps, applied by
// EngineContext::ApplySettings
struct EngineSettings {
  // Main-thread milliseconds a frame gives to making what workers generated
  // (FrameBudget)
  float frame_budget_ms = 2.0f;
  // Anisotropic samplers filter at the GPU's highest level; off, at the
  // lowest, as plain ones
  bool max_anisotropy = true;
  // Compressed textures kept between runs, at most this many megabytes: the
  // longest unused are removed past it (0: no limit)
  int texture_cache_mb = 2048;

  bool operator==(const EngineSettings&) const = default;
};

#endif  // ENGINE_SETTINGS_H
