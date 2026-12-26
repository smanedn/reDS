#pragma once

#include <string>

namespace reDS
{

// Native Win32 file/folder picker dialogs
std::string OpenFileDialog(const char* title, const char* filter);
std::string SaveFileDialog(const char* title, const char* filter, const char* defaultExt);
std::string SelectFolderDialog(const char* title);

} // namespace reDS
