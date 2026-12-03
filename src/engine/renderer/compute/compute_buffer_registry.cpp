#include "compute_buffer_registry.h"

#include "engine/core/logger.h"

namespace {
const bgfx::VertexLayout& Vec4Layout() {
  static bgfx::VertexLayout layout = [] {
    bgfx::VertexLayout l;
    l.begin()
        .add(bgfx::Attrib::TexCoord0, 4, bgfx::AttribType::Float)
        .end();
    return l;
  }();
  return layout;
}

// Invalid when bgfx is out of buffer handles (said once: it's retried every
// frame)
bgfx::DynamicVertexBufferHandle MakeBuffer(uint32_t vec4_count) {
  bgfx::DynamicVertexBufferHandle handle = bgfx::createDynamicVertexBuffer(
      vec4_count, Vec4Layout(),
      BGFX_BUFFER_COMPUTE_READ | BGFX_BUFFER_COMPUTE_FORMAT_32X4 |
          BGFX_BUFFER_COMPUTE_TYPE_FLOAT);
  static bool warned = false;
  if (!bgfx::isValid(handle) && !warned) {
    warned = true;
    Logger::getInstance().Log(LogLevel::Error,
                              "ComputeBufferRegistry: buffer creation failed "
                              "(bgfx out of vertex buffers?)");
  }
  return handle;
}
}  // namespace

ComputeBufferRegistry& ComputeBufferRegistry::Instance() {
  static ComputeBufferRegistry instance;
  return instance;
}

ComputeBufferId ComputeBufferRegistry::Create(uint32_t vec4_count) {
  vec4_count = vec4_count > 0 ? vec4_count : 1;
  bgfx::DynamicVertexBufferHandle handle = MakeBuffer(vec4_count);
  if (!bgfx::isValid(handle))
    return INVALID_COMPUTE_BUFFER;

  std::scoped_lock lock(mutex_);
  const ComputeBufferId id = next_id_++;
  buffers_[id] = {handle, vec4_count};
  return id;
}

void ComputeBufferRegistry::Update(ComputeBufferId id,
                                   const std::vector<glm::vec4>& data) {
  if (data.empty())
    return;
  std::scoped_lock lock(mutex_);
  auto it = buffers_.find(id);
  if (it == buffers_.end())
    return;
  Buffer& buffer = it->second;
  // Grown here rather than by BGFX_BUFFER_ALLOW_RESIZE: bgfx's resize keeps
  // a failed handle allocation as index 0xffff and its renderer then crashes
  if (data.size() > buffer.vec4_count) {
    const auto count = static_cast<uint32_t>(data.size());
    bgfx::DynamicVertexBufferHandle grown = MakeBuffer(count);
    if (!bgfx::isValid(grown))
      return;
    bgfx::destroy(buffer.handle);
    buffer = {grown, count};
  }
  bgfx::update(buffer.handle, 0,
               bgfx::copy(data.data(),
                          uint32_t(data.size() * sizeof(glm::vec4))));
}

void ComputeBufferRegistry::Release(ComputeBufferId id) {
  std::scoped_lock lock(mutex_);
  if (auto it = buffers_.find(id); it != buffers_.end()) {
    bgfx::destroy(it->second.handle);
    buffers_.erase(it);
  }
}

bgfx::DynamicVertexBufferHandle ComputeBufferRegistry::Get(
    ComputeBufferId id) const {
  std::scoped_lock lock(mutex_);
  if (auto it = buffers_.find(id); it != buffers_.end())
    return it->second.handle;
  bgfx::DynamicVertexBufferHandle invalid = BGFX_INVALID_HANDLE;
  return invalid;
}

void ComputeBufferRegistry::Clear() {
  std::scoped_lock lock(mutex_);
  for (auto& [id, buffer] : buffers_)
    bgfx::destroy(buffer.handle);
  buffers_.clear();
  next_id_ = 1;
}
