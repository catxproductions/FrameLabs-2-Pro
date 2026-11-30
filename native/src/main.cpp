#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <wrl.h>
#include <WebView2.h>
#include "framelabs/Updater.hpp"
#include <filesystem>
#include <string>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {
ComPtr<ICoreWebView2Controller> g_controller;
ComPtr<ICoreWebView2> g_webview;
std::filesystem::path g_assetsPath;
bool g_updatePrompted=false, g_installPrompted=false, g_failurePrompted=false;

void ResizeWebView(HWND hwnd) {
    if (!g_controller) return;
    RECT bounds{}; GetClientRect(hwnd,&bounds); g_controller->put_Bounds(bounds);
}
void PollUpdater(HWND hwnd) {
    using framelabs::updater::State;
    const auto s=framelabs::updater::getStatus();
    if(s.state==State::Available&&!g_updatePrompted) {
        g_updatePrompted=true;
        if(MessageBoxA(hwnd,(s.message+"\n\nDownload and install it now?").c_str(),
            "FrameLabs 2 Pro — FLUS",MB_YESNO|MB_ICONINFORMATION)==IDYES)
            framelabs::updater::startDownload();
    } else if(s.state==State::ReadyToInstall&&!g_installPrompted) {
        g_installPrompted=true;
        if(MessageBoxA(hwnd,"The update has been downloaded and its SHA-256 checksum verified.\n\nRestart FrameLabs 2 Pro to install it?",
            "FrameLabs 2 Pro — FLUS",MB_YESNO|MB_ICONQUESTION)==IDYES)
            framelabs::updater::installAndRestart();
    } else if(s.state==State::Failed&&!g_failurePrompted) {
        g_failurePrompted=true;
        MessageBoxA(hwnd,s.message.c_str(),"FrameLabs 2 Pro — FLUS",MB_OK|MB_ICONWARNING);
    }
}
void InitializeWebView(HWND hwnd) {
    wchar_t path[MAX_PATH]{}; GetModuleFileNameW(nullptr,path,MAX_PATH);
    g_assetsPath=std::filesystem::path(path).parent_path()/L"assets";
    CreateCoreWebView2EnvironmentWithOptions(nullptr,nullptr,nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
        [hwnd](HRESULT hr,ICoreWebView2Environment* env)->HRESULT {
            if(FAILED(hr)||!env) {
                MessageBoxW(hwnd,L"WebView2 could not start. Install the Microsoft Edge WebView2 Runtime and try again.",
                    L"FrameLabs 2 Pro",MB_ICONERROR|MB_OK); return hr;
            }
            ComPtr<ICoreWebView2Environment> envRef=env;
            return envRef->CreateCoreWebView2Controller(hwnd,
                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [hwnd,envRef](HRESULT result,ICoreWebView2Controller* controller)->HRESULT {
                    if(FAILED(result)||!controller)return result;
                    g_controller=controller;g_controller->get_CoreWebView2(&g_webview);ResizeWebView(hwnd);
                    g_webview->SetVirtualHostNameToFolderMapping(L"fl2pro.local",g_assetsPath.c_str(),
                        COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
                    g_webview->Navigate(L"https://fl2pro.local/index.html");return S_OK;
                }).Get());
        }).Get());
}
LRESULT CALLBACK WindowProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_SIZE: ResizeWebView(hwnd); return 0;
    case WM_TIMER: if(wp==1){PollUpdater(hwnd);return 0;} break;
    case WM_DESTROY: KillTimer(hwnd,1);g_webview.Reset();g_controller.Reset();PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    int argc=0;wchar_t**argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(argv){bool helper=false;for(int i=1;i<argc;++i)if(_wcsicmp(argv[i],L"--flus-update")==0)helper=true;LocalFree(argv);if(helper)return framelabs::updater::runUpdateHelperMode();}
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    const wchar_t CLASS_NAME[]=L"FrameLabs2ProWindow";
    WNDCLASSW wc{};wc.lpfnWndProc=WindowProc;wc.hInstance=instance;wc.lpszClassName=CLASS_NAME;
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
    if(!RegisterClassW(&wc)){CoUninitialize();return 1;}
    HWND hwnd=CreateWindowExW(0,CLASS_NAME,L"FrameLabs 2 Pro",WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,CW_USEDEFAULT,1440,900,nullptr,nullptr,instance,nullptr);
    if(!hwnd){CoUninitialize();return 1;}
    ShowWindow(hwnd,show);UpdateWindow(hwnd);InitializeWebView(hwnd);
    framelabs::updater::startCheck();SetTimer(hwnd,1,500,nullptr);
    MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    CoUninitialize();return (int)msg.wParam;
}
