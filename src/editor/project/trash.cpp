#include "trash.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#else
#include <cstdlib>
#endif

#if defined(_WIN32)

bool MoveToTrash(const std::vector<std::filesystem::path>& paths,
                 std::string& error) {
  // Absolute paths, each null-terminated, the list ended by another null
  std::wstring list;
  for (const auto& path : paths)
    list += std::filesystem::absolute(path).wstring() + L'\0';
  list += L'\0';
  SHFILEOPSTRUCTW operation = {};
  operation.wFunc = FO_DELETE;
  operation.pFrom = list.c_str();
  operation.fFlags =
      FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
  const int result = SHFileOperationW(&operation);
  if (result != 0 || operation.fAnyOperationsAborted) {
    error = "the Recycle Bin refused it (code " + std::to_string(result) + ")";
    return false;
  }
  return true;
}

#else

// The Trash folder: macOS's, else the XDG one (Linux)
// TODO: XDG .trashinfo files, so the desktop's Restore knows where it was;
// other volumes' trash folders
static std::filesystem::path _TrashFolder() {
  const char* home = std::getenv("HOME");
  if (!home)
    return {};
#if defined(__APPLE__)
  return std::filesystem::path(home) / ".Trash";
#else
  if (const char* data = std::getenv("XDG_DATA_HOME"); data && *data)
    return std::filesystem::path(data) / "Trash" / "files";
  return std::filesystem::path(home) / ".local" / "share" / "Trash" / "files";
#endif
}

bool MoveToTrash(const std::vector<std::filesystem::path>& paths,
                 std::string& error) {
  const std::filesystem::path trash = _TrashFolder();
  if (trash.empty()) {
    error = "no home folder";
    return false;
  }
  std::error_code ec;
  std::filesystem::create_directories(trash, ec);
  for (const auto& path : paths) {
    // As the Trash names a second one: "name 2.ext", ...
    std::filesystem::path to = trash / path.filename();
    for (int n = 2; std::filesystem::exists(to); ++n)
      to = trash / (path.stem().string() + " " + std::to_string(n) +
                    path.extension().string());
    std::filesystem::rename(path, to, ec);
    if (ec) {
      error = ec.message();
      return false;
    }
  }
  return true;
}

#endif
