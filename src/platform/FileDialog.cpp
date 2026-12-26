#include "platform/FileDialog.h"

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <vector>

namespace reDS
{

namespace
{
std::wstring Utf8ToWide(const char* str)
{
    if (!str || !*str) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, str, -1, nullptr, 0);
    std::wstring out(len > 0 ? len - 1 : 0, L'\0');
    if (len > 1)
        MultiByteToWideChar(CP_UTF8, 0, str, -1, out.data(), len);
    return out;
}

std::string WideToUtf8(const wchar_t* wstr)
{
    if (!wstr || !*wstr) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    std::string out(len > 0 ? len - 1 : 0, '\0');
    if (len > 1)
        WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), len, nullptr, nullptr);
    return out;
}

// Convert pipe-delimited filter like "NDS ROMs (*.nds)|*.nds|All Files (*.*)|*.*" to double-null wide string
std::vector<wchar_t> BuildFilter(const char* filter)
{
    std::wstring w = Utf8ToWide(filter);
    std::vector<wchar_t> buf;
    buf.reserve(w.size() + 2);
    for (wchar_t c : w)
        buf.push_back(c == L'|' ? L'\0' : c);
    buf.push_back(L'\0');
    buf.push_back(L'\0');
    return buf;
}
} // namespace

std::string OpenFileDialog(const char* title, const char* filter)
{
    wchar_t filename[MAX_PATH * 4]{};
    auto wtitle = Utf8ToWide(title);
    auto wfilter = BuildFilter(filter);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = wfilter.data();
    ofn.lpstrFile = filename;
    ofn.nMaxFile = static_cast<DWORD>(std::size(filename));
    ofn.lpstrTitle = wtitle.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameW(&ofn))
        return WideToUtf8(filename);
    return {};
}

std::string SaveFileDialog(const char* title, const char* filter, const char* defaultExt)
{
    wchar_t filename[MAX_PATH * 4]{};
    auto wtitle = Utf8ToWide(title);
    auto wfilter = BuildFilter(filter);
    auto wext = Utf8ToWide(defaultExt);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = wfilter.data();
    ofn.lpstrFile = filename;
    ofn.nMaxFile = static_cast<DWORD>(std::size(filename));
    ofn.lpstrTitle = wtitle.c_str();
    ofn.lpstrDefExt = wext.empty() ? nullptr : wext.c_str();
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;

    if (GetSaveFileNameW(&ofn))
        return WideToUtf8(filename);
    return {};
}

std::string SelectFolderDialog(const char* title)
{
    std::string result;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool shouldUninit = SUCCEEDED(hr);

    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dialog))))
    {
        DWORD options = 0;
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST);

        auto wtitle = Utf8ToWide(title);
        if (!wtitle.empty())
            dialog->SetTitle(wtitle.c_str());

        if (SUCCEEDED(dialog->Show(nullptr)))
        {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item)))
            {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
                {
                    result = WideToUtf8(path);
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dialog->Release();
    }

    if (shouldUninit)
        CoUninitialize();

    return result;
}

} // namespace reDS
#endif
