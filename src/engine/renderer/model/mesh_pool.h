#ifndef MESH_POOL_H
#define MESH_POOL_H

#include <bgfx/bgfx.h>

#include <cstdint>
#include <list>
#include <map>
#include <mutex>
#include <optional>

// Shared vertex and index buffers that meshes of one layout take ranges of,
// so many meshes (streamed terrain regions) don't each use up one of bgfx's
// few buffer handles (BGFX_CONFIG_MAX_VERTEX_BUFFERS / _INDEX_BUFFERS).
// Pages are added as they fill and freed once empty; meshes with the same
// layout and page sizes share them
class MeshPool {
public:
  // How big each page's buffers are: bigger takes fewer handles, smaller
  // wastes less memory in a page's last free space. A mesh bigger than a
  // page gets buffers of its own
  struct Settings {
    uint32_t page_vertices = 1u << 20;
    uint32_t page_indices = 3u << 20;
  };

  struct Page;
  // Where a mesh's data sits
  struct Range {
    Page* page = nullptr;
    uint32_t first_vertex = 0, vertex_count = 0;
    uint32_t first_index = 0, index_count = 0;
  };

  static MeshPool& Instance();

  // nullopt: it doesn't fit a page, or bgfx has no buffer for a new page
  std::optional<Range> Add(const Settings& settings,
                           const bgfx::VertexLayout& layout,
                           const void* vertices, uint32_t vertex_count,
                           const uint32_t* indices, uint32_t index_count);
  void Remove(const Range& range);
  static void Bind(const Range& range);

  size_t PageCount() const;

private:
  MeshPool() = default;

  // Free spans of a buffer, by start; first fit, merged when given back
  struct Spans {
    std::map<uint32_t, uint32_t> free;
    std::optional<uint32_t> Take(uint32_t count);
    void Give(uint32_t start, uint32_t count);
  };

  mutable std::mutex mutex_;
  std::list<Page> pages_;
};

struct MeshPool::Page {
  uint32_t layout_hash;
  Settings settings;
  bgfx::DynamicVertexBufferHandle vbo;
  bgfx::DynamicIndexBufferHandle ibo;
  Spans vertices, indices;
  uint32_t meshes = 0;
};

#endif  // MESH_POOL_H
