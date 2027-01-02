#pragma once

#include <string>

namespace newb_dialog {

// Opens the native OS file picker (Finder on macOS, Explorer on Windows, zenity/kdialog on Linux)
// filtered to PNG/JPG image files. Returns the selected UTF-8 path, or empty string if cancelled.
std::string openImageFileDialog(const std::string& initialPath = "");

} // namespace newb_dialog
