#ifndef TRASH_H
#define TRASH_H

#include <filesystem>
#include <string>
#include <vector>

// Files and folders moved to the system's Recycle Bin / Trash, so a delete
// can be undone there; false (and why in `error`) when any can't be
bool MoveToTrash(const std::vector<std::filesystem::path>& paths,
                 std::string& error);

#endif  // TRASH_H
