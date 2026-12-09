#include "WinPlatform.h"

#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace phaser {

namespace {

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring w(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), len);
    return w;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string s(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), len, nullptr, nullptr);
    return s;
}

} // namespace

std::string GetAppDataDir() {
    PWSTR path = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &path)) && path) {
        std::wstring ws(path);
        CoTaskMemFree(path);
        return (std::filesystem::path(ws) / "FluxPhaser").string();
    }
    const char* appdata = std::getenv("APPDATA");
    if (appdata && *appdata) {
        return (std::filesystem::path(appdata) / "FluxPhaser").string();
    }
    return (std::filesystem::path(GetExeDir()) / "data").string();
}

std::string GetExeDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0) return ".";
    return std::filesystem::path(std::wstring(buf, len)).parent_path().string();
}

std::string OpenFileDialogSql(const std::string& title, bool project) {
    wchar_t file_buf[4096] = {};
    std::wstring wtitle = Utf8ToWide(title);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = project ? L"FluxPhaser Project (*.fluxphaser)\0*.fluxphaser\0" : L"SQL Files (*.sql)\0*.sql\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = 4096;
    ofn.lpstrTitle = wtitle.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        return WideToUtf8(file_buf);
    }
    return "";
}

std::string SaveFileDialogSql(const std::string& default_name, const std::string& title, bool project) {
    wchar_t file_buf[4096] = {};
    std::wstring wdef = Utf8ToWide(default_name);
    if (wdef.size() < 4095) {
        wcsncpy_s(file_buf, wdef.c_str(), _TRUNCATE);
    }
    std::wstring wtitle = Utf8ToWide(title);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = project ? L"FluxPhaser Project (*.fluxphaser)\0*.fluxphaser\0" : L"SQL Files (*.sql)\0*.sql\0All Files (*.*)\0*.*\0";
    ofn.lpstrDefExt = project ? L"fluxphaser" : L"sql";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = 4096;
    ofn.lpstrTitle = wtitle.c_str();
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn)) {
        return WideToUtf8(file_buf);
    }
    return "";
}

bool ReadTextFileUtf8(const std::string& path, std::string& out_content, std::string& out_error) {
    std::ifstream ifs(std::filesystem::path(Utf8ToWide(path)), std::ios::binary);
    if (!ifs.is_open()) {
        out_error = "Failed to open file: " + path;
        return false;
    }
    out_content.assign(std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>());
    return true;
}

bool WriteTextFileUtf8(const std::string& path, const std::string& content, std::string& out_error) {
    std::ofstream ofs(std::filesystem::path(Utf8ToWide(path)), std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        out_error = "Failed to write file: " + path;
        return false;
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    return ofs.good();
}

bool SetClipboardTextUtf8(const std::string& text) {
    std::wstring w = Utf8ToWide(text);
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hg) {
        CloseClipboard();
        return false;
    }
    void* ptr = GlobalLock(hg);
    if (ptr) {
        memcpy(ptr, w.c_str(), bytes);
        GlobalUnlock(hg);
    }
    SetClipboardData(CF_UNICODETEXT, hg);
    CloseClipboard();
    return true;
}

std::string GetClipboardTextUtf8() {
    if (!OpenClipboard(nullptr)) return "";
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    std::string out;
    if (h) {
        const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h));
        if (p) {
            out = WideToUtf8(p);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}

void AttachParentConsoleForCli() {
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    bool has_pipe_or_file = (h_out != nullptr && h_out != INVALID_HANDLE_VALUE && GetFileType(h_out) != FILE_TYPE_UNKNOWN);
    if (!has_pipe_or_file && AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* fp = nullptr;
        freopen_s(&fp, "CONOUT$", "w", stdout);
        freopen_s(&fp, "CONOUT$", "w", stderr);
    }
}

} // namespace phaser
