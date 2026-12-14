#include "texture_encoding.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_set>

#include <bimg/encode.h>
#include <bx/allocator.h>
#include <bx/error.h>
#include <bx/math.h>

namespace {

std::mutex cache_mutex;
std::filesystem::path cache_folder;

// FNV-1a over the input and how it is laid out
uint64_t _Hash(const std::vector<uint8_t>& chain, const uint32_t (&shape)[5]) {
  uint64_t hash = 0xcbf29ce484222325ull;
  const auto add = [&](const uint8_t* bytes, size_t size) {
    for (size_t i = 0; i < size; ++i)
      hash = (hash ^ bytes[i]) * 0x100000001b3ull;
  };
  add(reinterpret_cast<const uint8_t*>(shape), sizeof(shape));
  add(chain.data(), chain.size());
  return hash;
}

std::filesystem::path _CacheFile(uint64_t hash) {
  char name[32];
  std::snprintf(name, sizeof(name), "%016llx.bc",
                static_cast<unsigned long long>(hash));
  std::scoped_lock lock(cache_mutex);
  return cache_folder.empty() ? std::filesystem::path()
                              : cache_folder / name;
}

// One compression to make in the background
struct Job {
  std::vector<uint8_t> chain;
  int width, height, levels, layers;
  Content::Compression compression;
  uint64_t hash;
};

// Background compressions, made one at a time on its own thread
class Worker {
public:
  ~Worker() {
    {
      std::scoped_lock lock(mutex_);
      stop_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable())
      thread_.join();
  }

  // False when the same one is already waiting or running
  bool Add(Job job) {
    std::scoped_lock lock(mutex_);
    if (!queued_.insert(job.hash).second)
      return false;
    jobs_.push_back(std::move(job));
    if (!thread_.joinable())
      thread_ = std::thread([this] { Run(); });
    wake_.notify_all();
    return true;
  }

  void Wait() {
    std::unique_lock lock(mutex_);
    idle_.wait(lock, [this] { return jobs_.empty() && !busy_; });
  }

  std::atomic<uint64_t> done{0};

private:
  void Run() {
    for (;;) {
      Job job;
      {
        std::unique_lock lock(mutex_);
        wake_.wait(lock, [this] { return stop_ || !jobs_.empty(); });
        if (stop_)
          return;
        job = std::move(jobs_.front());
        jobs_.pop_front();
        busy_ = true;
      }
      CompressChain(job.chain, job.width, job.height, job.levels, job.layers,
                    job.compression);
      {
        std::scoped_lock lock(mutex_);
        queued_.erase(job.hash);
        busy_ = false;
      }
      ++done;
      idle_.notify_all();
    }
  }

  std::mutex mutex_;
  std::condition_variable wake_, idle_;
  std::deque<Job> jobs_;
  std::unordered_set<uint64_t> queued_;
  bool busy_ = false;
  bool stop_ = false;
  std::thread thread_;
};

Worker& _Worker() {
  static Worker worker;
  return worker;
}

}  // namespace

void SetCompressionCache(const std::filesystem::path& folder) {
  std::scoped_lock lock(cache_mutex);
  cache_folder = folder;
}

int PruneCompressionCache(uint64_t max_bytes) {
  std::filesystem::path folder;
  {
    std::scoped_lock lock(cache_mutex);
    folder = cache_folder;
  }
  std::error_code ec;
  if (max_bytes == 0 || folder.empty() ||
      !std::filesystem::is_directory(folder, ec))
    return 0;
  struct Entry {
    std::filesystem::path path;
    std::filesystem::file_time_type used;
    uint64_t size;
  };
  std::vector<Entry> entries;
  uint64_t total = 0;
  for (const auto& item : std::filesystem::directory_iterator(folder, ec)) {
    if (!item.is_regular_file(ec) || item.path().extension() != ".bc")
      continue;
    Entry entry{item.path(), item.last_write_time(ec), item.file_size(ec)};
    total += entry.size;
    entries.push_back(std::move(entry));
  }
  // Oldest use first (a read marks a file used: its write time)
  std::sort(entries.begin(), entries.end(),
            [](const Entry& a, const Entry& b) { return a.used < b.used; });
  int removed = 0;
  for (const Entry& entry : entries) {
    if (total <= max_bytes)
      break;
    if (std::filesystem::remove(entry.path, ec)) {
      total -= entry.size;
      ++removed;
    }
  }
  return removed;
}

uint64_t CompressionsDone() {
  return _Worker().done.load();
}

void WaitForCompressions() {
  _Worker().Wait();
}

bgfx::TextureFormat::Enum CompressedFormat(Content::Compression compression) {
  switch (compression) {
    case Content::Compression::BC1:
      return bgfx::TextureFormat::BC1;
    case Content::Compression::BC3:
      return bgfx::TextureFormat::BC3;
    case Content::Compression::BC5:
      return bgfx::TextureFormat::BC5;
    case Content::Compression::BC6H:
      return bgfx::TextureFormat::BC6H;
    default:
      return bgfx::TextureFormat::RGBA8;
  }
}

bool CompressChain(std::vector<uint8_t>& chain, int width, int height,
                   int levels, int layers, Content::Compression compression,
                   bool* queued) {
  const bgfx::TextureFormat::Enum format = CompressedFormat(compression);
  if (format == bgfx::TextureFormat::RGBA8)
    return false;
  // Before bgfx starts (tests, tools) any format may be made
  if (const bgfx::Caps* caps = bgfx::getCaps();
      caps && caps->rendererType != bgfx::RendererType::Noop &&
      !(caps->formats[format] & BGFX_CAPS_FORMAT_TEXTURE_2D))
    return false;
  const bool half = Content::CompressionForHalf(compression);
  const size_t texel = half ? 8 : 4;  // RGBA16F or RGBA8

  // Its blocks: one per level, each of whole 4 x 4 blocks
  size_t total = 0, input = 0;
  for (int m = 0; m < levels; ++m) {
    const int w = std::max(width >> m, 1), h = std::max(height >> m, 1);
    total += bimg::imageGetSize(nullptr, uint16_t((w + 3) & ~3),
                                uint16_t((h + 3) & ~3), 1, false, false, 1,
                                bimg::TextureFormat::Enum(format));
    input += size_t(w) * h * texel;
  }
  total *= layers;
  if (chain.size() != input * layers)
    return false;

  // Made before: read back
  const uint32_t shape[5] = {uint32_t(width), uint32_t(height),
                             uint32_t(levels), uint32_t(layers),
                             uint32_t(format)};
  const uint64_t hash = _Hash(chain, shape);
  const std::filesystem::path cached = _CacheFile(hash);
  if (!cached.empty()) {
    std::ifstream in(cached, std::ios::binary);
    std::vector<uint8_t> blocks(total);
    if (in && in.read(reinterpret_cast<char*>(blocks.data()),
                      std::streamsize(total)) &&
        in.peek() == std::char_traits<char>::eof()) {
      in.close();
      // Used now: pruning removes the longest unused first
      std::error_code ec;
      std::filesystem::last_write_time(
          cached, std::filesystem::file_time_type::clock::now(), ec);
      chain = std::move(blocks);
      return true;
    }
  }
  // Made in the background, into the cache, when it can be kept there
  if (queued && !cached.empty()) {
    _Worker().Add({chain, width, height, levels, layers, compression, hash});
    *queued = true;
    return false;
  }

  static bx::DefaultAllocator allocator;
  std::vector<uint8_t> out;
  out.reserve(total);
  std::vector<uint8_t> padded;
  std::vector<float> floats;
  size_t at = 0;
  for (int layer = 0; layer < layers; ++layer)
    for (int m = 0; m < levels; ++m) {
      const int w = std::max(width >> m, 1), h = std::max(height >> m, 1);
      // Whole 4 x 4 blocks: the edge texels repeated
      const int pw = (w + 3) & ~3, ph = (h + 3) & ~3;
      padded.resize(size_t(pw) * ph * texel);
      for (int y = 0; y < ph; ++y)
        for (int x = 0; x < pw; ++x)
          std::copy_n(&chain[at + (size_t(std::min(y, h - 1)) * w +
                                   std::min(x, w - 1)) * texel],
                      texel, &padded[(size_t(y) * pw + x) * texel]);
      at += size_t(w) * h * texel;
      const size_t size = bimg::imageGetSize(
          nullptr, uint16_t(pw), uint16_t(ph), 1, false, false, 1,
          bimg::TextureFormat::Enum(format));
      const size_t start = out.size();
      out.resize(start + size);
      // Its error scope reads the error: one must be given
      bx::Error error;
      if (half) {
        floats.resize(size_t(pw) * ph * 4);
        const auto* halves = reinterpret_cast<const uint16_t*>(padded.data());
        for (size_t i = 0; i < floats.size(); ++i)
          floats[i] = bx::halfToFloat(halves[i]);
        bimg::imageEncodeFromRgba32f(
            &allocator, out.data() + start, floats.data(), uint32_t(pw),
            uint32_t(ph), 1, bimg::TextureFormat::Enum(format),
            bimg::Quality::Default, &error);
      } else {
        bimg::imageEncodeFromRgba8(
            &allocator, out.data() + start, padded.data(), uint32_t(pw),
            uint32_t(ph), 1, bimg::TextureFormat::Enum(format),
            compression == Content::Compression::BC5
                ? bimg::Quality::NormalMapDefault
                : bimg::Quality::Default,
            &error);
      }
      if (!error.isOk())
        return false;
    }

  // Kept for next time: written aside, then moved in whole
  if (!cached.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(cached.parent_path(), ec);
    std::filesystem::path part = cached;
    part += ".part";
    {
      std::ofstream file(part, std::ios::binary);
      file.write(reinterpret_cast<const char*>(out.data()),
                 std::streamsize(out.size()));
    }
    std::filesystem::rename(part, cached, ec);
  }
  chain = std::move(out);
  return true;
}
