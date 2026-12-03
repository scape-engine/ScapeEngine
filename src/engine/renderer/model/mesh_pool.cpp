#include "mesh_pool.h"

#include "engine/core/logger.h"

MeshPool& MeshPool::Instance() {
  static MeshPool pool;
  return pool;
}

std::optional<uint32_t> MeshPool::Spans::Take(uint32_t count) {
  for (auto it = free.begin(); it != free.end(); ++it) {
    if (it->second < count)
      continue;
    const uint32_t start = it->first;
    const uint32_t left = it->second - count;
    free.erase(it);
    if (left > 0)
      free.emplace(start + count, left);
    return start;
  }
  return std::nullopt;
}

void MeshPool::Spans::Give(uint32_t start, uint32_t count) {
  auto next = free.lower_bound(start);
  if (next != free.end() && start + count == next->first) {
    count += next->second;
    next = free.erase(next);
  }
  if (next != free.begin()) {
    auto before = std::prev(next);
    if (before->first + before->second == start) {
      before->second += count;
      return;
    }
  }
  free.emplace(start, count);
}

std::optional<MeshPool::Range> MeshPool::Add(
    const Settings& settings, const bgfx::VertexLayout& layout,
    const void* vertices, uint32_t vertex_count, const uint32_t* indices,
    uint32_t index_count) {
  if (vertex_count == 0 || index_count == 0 ||
      vertex_count > settings.page_vertices ||
      index_count > settings.page_indices)
    return std::nullopt;

  std::scoped_lock lock(mutex_);
  const auto take = [&](Page& page) -> std::optional<Range> {
    if (page.layout_hash != layout.m_hash ||
        page.settings.page_vertices != settings.page_vertices ||
        page.settings.page_indices != settings.page_indices)
      return std::nullopt;
    const std::optional<uint32_t> first_vertex =
        page.vertices.Take(vertex_count);
    if (!first_vertex)
      return std::nullopt;
    const std::optional<uint32_t> first_index = page.indices.Take(index_count);
    if (!first_index) {
      page.vertices.Give(*first_vertex, vertex_count);
      return std::nullopt;
    }
    ++page.meshes;
    return Range{&page, *first_vertex, vertex_count, *first_index,
                 index_count};
  };

  std::optional<Range> range;
  for (Page& page : pages_)
    if ((range = take(page)))
      break;
  if (!range) {
    const bgfx::DynamicVertexBufferHandle vbo =
        bgfx::createDynamicVertexBuffer(settings.page_vertices, layout);
    const bgfx::DynamicIndexBufferHandle ibo = bgfx::createDynamicIndexBuffer(
        settings.page_indices, BGFX_BUFFER_INDEX32);
    if (!bgfx::isValid(vbo) || !bgfx::isValid(ibo)) {
      if (bgfx::isValid(vbo))
        bgfx::destroy(vbo);
      if (bgfx::isValid(ibo))
        bgfx::destroy(ibo);
      static bool warned = false;
      if (!warned) {
        warned = true;
        Logger::getInstance().Log(
            LogLevel::Warning,
            "[MeshPool] bgfx has no buffer for a new page (bigger pages "
            "would fit)");
      }
      return std::nullopt;
    }
    Page& page = pages_.emplace_back(Page{layout.m_hash, settings, vbo, ibo});
    page.vertices.free.emplace(0, settings.page_vertices);
    page.indices.free.emplace(0, settings.page_indices);
    range = take(page);
  }

  bgfx::update(range->page->vbo, range->first_vertex,
               bgfx::copy(vertices, layout.getSize(vertex_count)));
  bgfx::update(range->page->ibo, range->first_index,
               bgfx::copy(indices, sizeof(uint32_t) * index_count));
  return range;
}

void MeshPool::Remove(const Range& range) {
  std::scoped_lock lock(mutex_);
  Page& page = *range.page;
  page.vertices.Give(range.first_vertex, range.vertex_count);
  page.indices.Give(range.first_index, range.index_count);
  if (--page.meshes > 0)
    return;
  bgfx::destroy(page.vbo);
  bgfx::destroy(page.ibo);
  pages_.remove_if([&](const Page& p) { return &p == &page; });
}

void MeshPool::Bind(const Range& range) {
  // The indices stay the mesh's own: the first vertex is their base
  bgfx::setVertexBuffer(0, range.page->vbo, range.first_vertex,
                        range.vertex_count);
  bgfx::setIndexBuffer(range.page->ibo, range.first_index, range.index_count);
}

size_t MeshPool::PageCount() const {
  std::scoped_lock lock(mutex_);
  return pages_.size();
}
