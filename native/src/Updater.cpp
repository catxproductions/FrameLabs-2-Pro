#include "framelabs/Updater.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <thread>
#include <mutex>
#include <vector>
#include <algorithm>
#include <stdexcept>
#include <cctype>
#include <iterator>

#ifndef FL2PRO_VERSION
#define FL2PRO_VERSION "0.1.0"
#endif

namespace framelabs::updater {
namespace {
constexpr wchar_t kApi[] = L"/repos/catxproductions/FrameLabs-2-Pro/releases/latest";
std::mutex g_mutex;
Status g_status;
std::thread g_worker;
bool g_running = false;
std::wstring g_packageUrl, g_hashUrl;
std::filesystem::path g_stagedZip;

struct UrlParts { std::wstring host, path; INTERNET_PORT port=INTERNET_DEFAULT_HTTPS_PORT; bool secure=true; };
bool crackUrl(const std::wstring& url, UrlParts& p) {
    URL_COMPONENTS c{}; c.dwStructSize=sizeof(c);
    c.dwSchemeLength=c.dwHostNameLength=c.dwUrlPathLength=c.dwExtraInfoLength=static_cast<DWORD>(-1);
    if(!WinHttpCrackUrl(url.c_str(),0,0,&c)) return false;
    p.host.assign(c.lpszHostName,c.dwHostNameLength); p.path.assign(c.lpszUrlPath,c.dwUrlPathLength);
    if(c.dwExtraInfoLength) p.path.append(c.lpszExtraInfo,c.dwExtraInfoLength);
    p.port=c.nPort; p.secure=c.nScheme==INTERNET_SCHEME_HTTPS; return true;
}
bool requestBytes(const std::wstring& url,std::vector<unsigned char>& out) {
    UrlParts p; if(!crackUrl(url,p)) return false;
    HINTERNET s=WinHttpOpen(L"FrameLabs2Pro-FLUS/1.0",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0);
    if(!s) return false;
    WinHttpSetTimeouts(s,7000,7000,15000,30000);
    HINTERNET c=WinHttpConnect(s,p.host.c_str(),p.port,0);
    HINTERNET r=c?WinHttpOpenRequest(c,L"GET",p.path.c_str(),nullptr,WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,p.secure?WINHTTP_FLAG_SECURE:0):nullptr;
    bool ok=r&&WinHttpSendRequest(r,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0)
        &&WinHttpReceiveResponse(r,nullptr);
    DWORD code=0,n=sizeof(code);
    if(ok) ok=WinHttpQueryHeaders(r,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,&code,&n,WINHTTP_NO_HEADER_INDEX)&&code>=200&&code<300;
    while(ok) {
        DWORD available=0; if(!WinHttpQueryDataAvailable(r,&available)){ok=false;break;}
        if(!available) break;
        const size_t old=out.size(); out.resize(old+available); DWORD got=0;
        if(!WinHttpReadData(r,out.data()+old,available,&got)){ok=false;break;}
        out.resize(old+got); if(!got) break;
        if(out.size()>500u*1024u*1024u){ok=false;break;}
    }
    if(r)WinHttpCloseHandle(r); if(c)WinHttpCloseHandle(c); WinHttpCloseHandle(s); return ok;
}
std::string asString(const std::vector<unsigned char>& b){return {b.begin(),b.end()};}
std::wstring widen(const std::string& s){
    if(s.empty())return {}; int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),nullptr,0);
    std::wstring w(n,L'\0'); MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),w.data(),n); return w;
}
std::string field(const std::string& json,const std::string& key){
    std::regex re("\\\""+key+"\\\"\\s*:\\s*\\\"([^\\\"]*)\\\""); std::smatch m;
    return std::regex_search(json,m,re)?m[1].str():std::string{};
}
std::string asset(const std::string& json,const std::string& name){
    std::regex re("\\\"name\\\"\\s*:\\s*\\\""+name+
        "\\\"[\\s\\S]{0,6000}?\\\"browser_download_url\\\"\\s*:\\s*\\\"([^\\\"]+)\\\"");
    std::smatch m; return std::regex_search(json,m,re)?m[1].str():std::string{};
}
std::string cleanVersion(std::string v){if(!v.empty()&&(v[0]=='v'||v[0]=='V'))v.erase(v.begin());return v;}
std::vector<unsigned long long> parts(std::string v){
    v=cleanVersion(v); std::stringstream ss(v); std::string x; std::vector<unsigned long long> a;
    while(std::getline(ss,x,'.')){try{a.push_back(std::stoull(x));}catch(...){a.push_back(0);}} return a;
}
bool newer(const std::string& a,const std::string& b){
    auto x=parts(a),y=parts(b); size_t n=std::max(x.size(),y.size());x.resize(n);y.resize(n);
    return std::lexicographical_compare(y.begin(),y.end(),x.begin(),x.end());
}
bool sha256(const std::filesystem::path& path,std::string& hex){
    BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
    DWORD os=0,hs=0,got=0;
    bool ok=BCryptGetProperty(alg,BCRYPT_OBJECT_LENGTH,(PUCHAR)&os,sizeof(os),&got,0)>=0&&
        BCryptGetProperty(alg,BCRYPT_HASH_LENGTH,(PUCHAR)&hs,sizeof(hs),&got,0)>=0;
    std::vector<unsigned char> object(os),digest(hs);
    if(ok)ok=BCryptCreateHash(alg,&hash,object.data(),os,nullptr,0,0)>=0;
    std::ifstream in(path,std::ios::binary);std::vector<unsigned char> buf(1024*1024);
    while(ok&&in){in.read((char*)buf.data(),(std::streamsize)buf.size());auto count=in.gcount();
        if(count>0)ok=BCryptHashData(hash,buf.data(),(ULONG)count,0)>=0;}
    if(ok)ok=BCryptFinishHash(hash,digest.data(),hs,0)>=0;
    if(hash)BCryptDestroyHash(hash);BCryptCloseAlgorithmProvider(alg,0);if(!ok)return false;
    static const char d[]="0123456789abcdef";hex.clear();
    for(auto b:digest){hex.push_back(d[b>>4]);hex.push_back(d[b&15]);}return true;
}
void status(State s,const std::string& m){std::lock_guard<std::mutex> l(g_mutex);g_status.state=s;g_status.message=m;}
void finish(){std::lock_guard<std::mutex> l(g_mutex);g_running=false;}
bool begin(){
    std::lock_guard<std::mutex> l(g_mutex);if(g_running)return false;
    if(g_worker.joinable())g_worker.join();g_running=true;return true;
}
void checkWorker(){
    try{
        std::vector<unsigned char>b;
        if(!requestBytes(L"https://api.github.com"+std::wstring(kApi),b))
            throw std::runtime_error("Could not contact GitHub Releases.");
        auto json=asString(b);auto tag=field(json,"tag_name");
        auto zip=asset(json,"FrameLabs2Pro-Portable.zip");
        auto hash=asset(json,"FrameLabs2Pro-Portable.zip.sha256");
        if(tag.empty()||zip.empty()||hash.empty())
            throw std::runtime_error("The latest release is missing FLUS package or checksum files.");
        std::lock_guard<std::mutex> l(g_mutex);
        g_status.currentVersion=FL2PRO_VERSION;g_status.latestVersion=cleanVersion(tag);
        g_packageUrl=widen(zip);g_hashUrl=widen(hash);
        if(newer(tag,FL2PRO_VERSION)){g_status.state=State::Available;g_status.message="FrameLabs 2 Pro "+cleanVersion(tag)+" is available.";}
        else{g_status.state=State::UpToDate;g_status.message="FrameLabs 2 Pro is up to date.";}
    }catch(const std::exception&e){status(State::Failed,e.what());}
    finish();
}
void downloadWorker(){
    try{
        std::wstring zipUrl,hashUrl;{std::lock_guard<std::mutex>l(g_mutex);zipUrl=g_packageUrl;hashUrl=g_hashUrl;}
        status(State::Downloading,"Downloading FrameLabs 2 Pro update...");
        std::vector<unsigned char>zip,hash;
        if(!requestBytes(zipUrl,zip)||zip.empty())throw std::runtime_error("The update package download failed.");
        if(!requestBytes(hashUrl,hash)||hash.empty())throw std::runtime_error("Could not download the update checksum.");
        wchar_t temp[MAX_PATH]{};if(!GetTempPathW(MAX_PATH,temp))throw std::runtime_error("Could not find the Windows temporary folder.");
        g_stagedZip=std::filesystem::path(temp)/(L"FrameLabs2Pro-FLUS-"+std::to_wstring(GetCurrentProcessId())+L".zip");
        {std::ofstream out(g_stagedZip,std::ios::binary|std::ios::trunc);if(!out)throw std::runtime_error("Could not create the staged update.");
         out.write((const char*)zip.data(),(std::streamsize)zip.size());if(!out)throw std::runtime_error("Could not save the update package.");}
        std::string actual;if(!sha256(g_stagedZip,actual))throw std::runtime_error("Windows could not verify the update package.");
        std::string expected=asString(hash);std::smatch m;
        if(!std::regex_search(expected,m,std::regex("([a-fA-F0-9]{64})")))throw std::runtime_error("The release checksum is malformed.");
        expected=m[1].str();std::transform(expected.begin(),expected.end(),expected.begin(),[](unsigned char c){return(char)std::tolower(c);});
        if(actual!=expected)throw std::runtime_error("The checksum did not match. The update was not installed.");
        status(State::ReadyToInstall,"Update downloaded and verified. Restart to install it.");
    }catch(const std::exception&e){status(State::Failed,e.what());}
    finish();
}
std::filesystem::path exePath(){
    wchar_t p[32768]{};DWORD n=GetModuleFileNameW(nullptr,p,(DWORD)std::size(p));
    return n?std::filesystem::path(p):std::filesystem::path{};
}
}

const char* currentVersion(){return FL2PRO_VERSION;}
void startCheck(){if(!begin())return;status(State::Checking,"Checking GitHub for updates...");g_worker=std::thread(checkWorker);}
void startDownload(){
    if(!begin())return;
    {std::lock_guard<std::mutex>l(g_mutex);if(g_status.state!=State::Available){g_running=false;return;}}
    g_worker=std::thread(downloadWorker);
}
Status getStatus(){std::lock_guard<std::mutex>l(g_mutex);return g_status;}

bool installAndRestart(){
    if(getStatus().state!=State::ReadyToInstall||g_stagedZip.empty())return false;
    const auto exe=exePath();wchar_t temp[MAX_PATH]{};
    if(exe.empty()||!GetTempPathW(MAX_PATH,temp)){status(State::Failed,"Could not locate the executable or temporary folder.");return false;}
    const auto helper=std::filesystem::path(temp)/(L"FrameLabs2Pro-FLUS-"+std::to_wstring(GetCurrentProcessId())+L".exe");
    std::error_code ec;std::filesystem::copy_file(exe,helper,std::filesystem::copy_options::overwrite_existing,ec);
    if(ec){status(State::Failed,"Could not prepare the built-in FLUS helper.");return false;}
    const auto installDir=exe.parent_path();
    std::wstring command = L"\"" + helper.wstring() + L"\" --flus-update --pid " + std::to_wstring(GetCurrentProcessId()) +
        L" --target \"" + exe.wstring() + L"\" --zip \"" + g_stagedZip.wstring() + L"\"";
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    if(!CreateProcessW(helper.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
        installDir.c_str(),&si,&pi)){DeleteFileW(helper.c_str());status(State::Failed,"Could not launch the built-in FLUS helper.");return false;}
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);ExitProcess(0);return true;
}

int runUpdateHelperMode(){
    int argc=0;wchar_t**argv=CommandLineToArgvW(GetCommandLineW(),&argc);if(!argv)return 2;
    auto value=[&](const wchar_t*k){for(int i=1;i+1<argc;++i)if(_wcsicmp(argv[i],k)==0)return std::wstring(argv[i+1]);return std::wstring{};};
    auto pidText=value(L"--pid");std::filesystem::path target(value(L"--target")),zip(value(L"--zip"));LocalFree(argv);
    if(pidText.empty()||target.empty()||zip.empty())return 2;
    DWORD pid=0;try{pid=(DWORD)std::stoul(pidText);}catch(...){return 2;}
    HANDLE parent=OpenProcess(SYNCHRONIZE,FALSE,pid);
    if(parent){DWORD w=WaitForSingleObject(parent,60000);CloseHandle(parent);if(w!=WAIT_OBJECT_0)return 3;}
    if(!std::filesystem::exists(zip)||!std::filesystem::exists(target))return 4;

    wchar_t temp[MAX_PATH]{};if(!GetTempPathW(MAX_PATH,temp))return 5;
    auto root=std::filesystem::path(temp)/(L"FrameLabs2Pro-FLUS-stage-"+std::to_wstring(GetCurrentProcessId()));
    auto backup=std::filesystem::path(temp)/(L"FrameLabs2Pro-FLUS-backup-"+std::to_wstring(GetCurrentProcessId()));
    auto script=std::filesystem::path(temp)/(L"FrameLabs2Pro-FLUS-"+std::to_wstring(GetCurrentProcessId())+L".ps1");
    std::error_code ec;std::filesystem::create_directories(root,ec);if(ec)return 6;
    const std::string ps=
        "param([string]$Target,[string]$Zip,[string]$Root,[string]$Backup)\n"
        "$ErrorActionPreference='Stop'\n"
        "$Install=Split-Path -Parent $Target\n"
        "try {\n"
        "  Expand-Archive -LiteralPath $Zip -DestinationPath $Root -Force\n"
        "  $Payload=Join-Path $Root 'FrameLabs2Pro'\n"
        "  if (!(Test-Path $Payload)) { $Payload=$Root }\n"
        "  if (!(Test-Path (Join-Path $Payload 'FrameLabs2Pro.exe')) -or !(Test-Path (Join-Path $Payload 'assets/index.html'))) { throw 'Update package contents are incomplete.' }\n"
        "  New-Item -ItemType Directory -Force -Path $Backup | Out-Null\n"
        "  $HadExe=Test-Path $Target; $HadAssets=Test-Path (Join-Path $Install 'assets'); $MovedExe=$false; $MovedAssets=$false; $InstalledExe=$false; $InstalledAssets=$false\n"
        "  try {\n"
        "    if ($HadExe) { Move-Item -LiteralPath $Target -Destination (Join-Path $Backup 'FrameLabs2Pro.exe') -Force; $MovedExe=$true }\n"
        "    if ($HadAssets) { Move-Item -LiteralPath (Join-Path $Install 'assets') -Destination (Join-Path $Backup 'assets') -Force; $MovedAssets=$true }\n"
        "    Move-Item -LiteralPath (Join-Path $Payload 'FrameLabs2Pro.exe') -Destination $Target -Force; $InstalledExe=$true\n"
        "    Move-Item -LiteralPath (Join-Path $Payload 'assets') -Destination (Join-Path $Install 'assets') -Force; $InstalledAssets=$true\n"
        "  } catch { if ($InstalledExe -and (Test-Path $Target)) { Remove-Item -LiteralPath $Target -Force }; if ($InstalledAssets -and (Test-Path (Join-Path $Install 'assets'))) { Remove-Item -LiteralPath (Join-Path $Install 'assets') -Recurse -Force }; if ($MovedExe -and (Test-Path (Join-Path $Backup 'FrameLabs2Pro.exe'))) { Move-Item (Join-Path $Backup 'FrameLabs2Pro.exe') $Target -Force }; if ($MovedAssets -and (Test-Path (Join-Path $Backup 'assets'))) { Move-Item (Join-Path $Backup 'assets') (Join-Path $Install 'assets') -Force }; throw }\n"
        "  Start-Process -FilePath $Target -WorkingDirectory $Install\n"
        "  Start-Sleep -Seconds 2; Remove-Item -LiteralPath $Backup -Recurse -Force -ErrorAction SilentlyContinue; Remove-Item -LiteralPath $Root -Recurse -Force -ErrorAction SilentlyContinue; Remove-Item -LiteralPath $Zip -Force -ErrorAction SilentlyContinue\n"
        "} catch { exit 20 }\n";
    {std::ofstream out(script,std::ios::binary|std::ios::trunc);if(!out)return 7;out<<ps;}
    auto quote=[](const std::wstring& value){ return L"\"" + value + L"\""; };
    std::wstring powershell=L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File "+quote(script.wstring())+
        L" -Target "+quote(target.wstring())+L" -Zip "+quote(zip.wstring())+L" -Root "+quote(root.wstring())+L" -Backup "+quote(backup.wstring());
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    if(!CreateProcessW(nullptr,powershell.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
        target.parent_path().c_str(),&si,&pi))return 8;
    WaitForSingleObject(pi.hProcess,120000);DWORD code=1;GetExitCodeProcess(pi.hProcess,&code);
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
    if(code!=0){MessageBoxW(nullptr,L"FLUS could not finish installing the update. Your previous application files were preserved where possible.",L"FrameLabs 2 Pro — FLUS",MB_OK|MB_ICONERROR);return 9;}
    wchar_t self[MAX_PATH]{};DWORD n=GetModuleFileNameW(nullptr,self,MAX_PATH);
    if(n&&n<MAX_PATH)MoveFileExW(self,nullptr,MOVEFILE_DELAY_UNTIL_REBOOT);
    return 0;
}
}
#else
namespace framelabs::updater {
void startCheck(){} void startDownload(){} Status getStatus(){return{};} bool installAndRestart(){return false;}
int runUpdateHelperMode(){return 2;} const char* currentVersion(){return "0.0.0";}
}
#endif
