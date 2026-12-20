#ifndef WINDOWUTILITIES_H
#define WINDOWUTILITIES_H

#ifdef _WIN32
#include <dwmapi.h>
#include <windows.h>
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#define GLFW_EXPOSE_NATIVE_WIN32

#pragma comment(lib, "dwmapi.lib")
#include <winternl.h>
#include <shobjidl.h>
typedef LONG(WINAPI* RtlGetVersionPtr)(PRTL_OSVERSIONINFOW);


namespace Upscaler {
    class Windows {
    public:
        static void EnableWindowDarkMode(GLFWwindow* window) {
            HWND hwnd = glfwGetWin32Window(window);
            SetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, true);
            SetWindowAttribute(hwnd, 19 /* DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1 */, true);
        }

        static void SetWindowAttribute(HWND hwnd, DWORD attribute, BOOL value) {
            (void)DwmSetWindowAttribute(hwnd, attribute, &value, sizeof(value));
        }

        static void SetIcon(GLFWwindow* window) {
            HWND hwnd = glfwGetWin32Window(window);
            HINSTANCE hInstance = GetModuleHandle(NULL);
            HICON hIconBig = (HICON) LoadImage(hInstance, MAKEINTRESOURCE(101), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
            HICON hIconSmall = (HICON) LoadImage(hInstance, MAKEINTRESOURCE(101), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);

            SendMessage(hwnd, WM_SETICON, ICON_BIG, (LPARAM) hIconBig);
            SendMessage(hwnd, WM_SETICON, ICON_BIG, (LPARAM) hIconSmall);

            DestroyIcon(hIconBig);
            DestroyIcon(hIconSmall);
        }

        static std::string WideToUtf8(PCWSTR wide) {
            int size = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
            if (size <= 1) {
                return "";
            }

            std::string utf8(static_cast<size_t>(size), '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8.data(), size, nullptr, nullptr);
            utf8.resize(static_cast<size_t>(size) - 1); // Drop terminating null
            return utf8;
        }

        // Shows the system "open files" dialog with multiselect. Returns UTF-8 paths, empty if cancelled
        static std::vector<std::string> PickVideoFiles(GLFWwindow* window) {
            std::vector<std::string> result;

            HRESULT initResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

            IFileOpenDialog* dialog = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
                DWORD options = 0;
                dialog->GetOptions(&options);
                dialog->SetOptions(options | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
                dialog->SetTitle(L"Select videos");

                COMDLG_FILTERSPEC filters[] = {
                    {L"Videos (*.mp4;*.avi;*.mkv)", L"*.mp4;*.avi;*.mkv"},
                    {L"All files", L"*.*"}
                };
                dialog->SetFileTypes(2, filters);
                dialog->SetFileTypeIndex(1);

                if (SUCCEEDED(dialog->Show(glfwGetWin32Window(window)))) {
                    IShellItemArray* items = nullptr;
                    if (SUCCEEDED(dialog->GetResults(&items))) {
                        DWORD count = 0;
                        items->GetCount(&count);
                        for (DWORD i = 0; i < count; ++i) {
                            IShellItem* item = nullptr;
                            if (FAILED(items->GetItemAt(i, &item))) {
                                continue;
                            }

                            PWSTR path = nullptr;
                            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path != nullptr) {
                                result.push_back(WideToUtf8(path));
                                CoTaskMemFree(path);
                            }
                            item->Release();
                        }
                        items->Release();
                    }
                }
                dialog->Release();
            }

            if (SUCCEEDED(initResult)) {
                CoUninitialize();
            }
            return result;
        }

        // Shows the system "select folder" dialog. Takes and returns UTF-8 paths, returns empty string if cancelled
        static std::string PickFolder(GLFWwindow* window, const std::string& initialFolderUtf8) {
            std::string result;

            // May fail with RPC_E_CHANGED_MODE if COM is already initialized differently, dialog still works then
            HRESULT initResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

            IFileOpenDialog* dialog = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
                DWORD options = 0;
                dialog->GetOptions(&options);
                dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
                dialog->SetTitle(L"Select output folder");

                if (!initialFolderUtf8.empty()) {
                    int size = MultiByteToWideChar(CP_UTF8, 0, initialFolderUtf8.c_str(), -1, nullptr, 0);
                    if (size > 0) {
                        std::wstring wide(static_cast<size_t>(size), L'\0');
                        MultiByteToWideChar(CP_UTF8, 0, initialFolderUtf8.c_str(), -1, wide.data(), size);

                        IShellItem* initialFolder = nullptr;
                        if (SUCCEEDED(SHCreateItemFromParsingName(wide.c_str(), nullptr, IID_PPV_ARGS(&initialFolder)))) {
                            dialog->SetFolder(initialFolder);
                            initialFolder->Release();
                        }
                    }
                }

                if (SUCCEEDED(dialog->Show(glfwGetWin32Window(window)))) {
                    IShellItem* item = nullptr;
                    if (SUCCEEDED(dialog->GetResult(&item))) {
                        PWSTR path = nullptr;
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path != nullptr) {
                            result = WideToUtf8(path);
                            CoTaskMemFree(path);
                        }
                        item->Release();
                    }
                }
                dialog->Release();
            }

            if (SUCCEEDED(initResult)) {
                CoUninitialize();
            }
            return result;
        }

        static void PreventSleep(Logger& logger) {
            if (!SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED)) {
                logger.Error("Failed to block sleep/hibernation. Error code: {}", GetLastError());
            }
        }
    };
}
#endif

#endif //WINDOWUTILITIES_H
