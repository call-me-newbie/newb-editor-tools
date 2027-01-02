#include "file_dialog.hpp"

#if defined(_WIN32) || defined(_WIN64)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <commdlg.h>
  #include <vector>

namespace newb_dialog {

std::string openImageFileDialog(const std::string& /*initialPath*/) {
    wchar_t fileBuf[4096] = {0};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = L"Image Files (*.png;*.jpg;*.jpeg;*.bmp;*.gif)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(sizeof(fileBuf) / sizeof(fileBuf[0]));
    ofn.lpstrTitle = L"Choose Custom Logo (PNG / JPG)";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetOpenFileNameW(&ofn)) return "";

    int needed = WideCharToMultiByte(CP_UTF8, 0, fileBuf, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return "";
    std::string utf8(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, fileBuf, -1, utf8.data(), needed, nullptr, nullptr);
    return utf8;
}

} // namespace newb_dialog

#else
  #include <cstdio>

namespace newb_dialog {

static std::string runChooserCmd(const char* cmd) {
    FILE* pipe = popen(cmd, "r");
    if (!pipe) return "";
    char buf[4096] = {0};
    std::string out;
    while (std::fgets(buf, sizeof(buf), pipe)) {
        out += buf;
    }
    int rc = pclose(pipe);
    if (rc != 0) return "";
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

std::string openImageFileDialog(const std::string& /*initialPath*/) {
    std::string res = runChooserCmd(
        "zenity --file-selection --title='Choose Custom Logo (PNG / JPG)' "
        "--file-filter='Images | *.png *.jpg *.jpeg *.bmp *.gif' 2>/dev/null"
    );
    if (!res.empty()) return res;
    return runChooserCmd(
        "kdialog --getopenfilename . '*.png *.jpg *.jpeg *.bmp *.gif|Image Files' 2>/dev/null"
    );
}

} // namespace newb_dialog
#endif
