// Limpiador de espacio: catálogo de sitios conocidos, medida y borrado.
// Reglas: solo rutas predefinidas de la unidad de Windows; no se siguen ni se borran enlaces;
// lo que está en uso se salta; los temporales recientes se dejan; nada pasa por la papelera.
#include "clean.h"
#include "format.h"
#include "volume.h"
#include "demo.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <tlhelp32.h>
#include <wbemidl.h>
#include <algorithm>
#include <set>

namespace {

// ---------- rutas ----------

std::wstring Known(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &p)) && p) r = p;
    CoTaskMemFree(p);
    return r;
}

std::wstring Env(const wchar_t* name) {
    wchar_t b[2048];
    const DWORD n = GetEnvironmentVariableW(name, b, 2048);
    return n && n < 2048 ? std::wstring(b, n) : L"";
}

std::wstring Join(std::wstring a, const std::wstring& b) {
    if (!a.empty() && a.back() != L'\\') a += L'\\';
    return a + b;
}

std::wstring Trim(std::wstring p) {
    while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    return p;
}

std::wstring WinDir() {
    wchar_t b[MAX_PATH];
    const UINT n = GetSystemWindowsDirectoryW(b, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(b, n) : L"C:\\Windows";
}

DWORD Attrs(const std::wstring& p) { return GetFileAttributesW(LongPath(p).c_str()); }

bool IsRealDir(const std::wstring& p) {
    const DWORD a = Attrs(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
}

bool IsRealFile(const std::wstring& p) {
    const DWORD a = Attrs(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
}

bool OnSystemDrive(const std::wstring& p) { return p.size() >= 3 && _wcsnicmp(p.c_str(), SystemDriveRoot().c_str(), 3) == 0; }

// Carpetas que nunca se limpian enteras, por si una variable de entorno apunta donde no debe.
bool SafeDir(const std::wstring& p0) {
    const std::wstring p = Trim(p0);
    if (p.size() < 8 || !OnSystemDrive(p)) return false;
    static const std::vector<std::wstring> bad = [] {
        std::vector<std::wstring> v = {Trim(SystemDriveRoot()), WinDir(), Join(WinDir(), L"System32"), Join(WinDir(), L"SysWOW64"),
                                       Join(WinDir(), L"WinSxS")};
        for (REFKNOWNFOLDERID id : {FOLDERID_UserProfiles, FOLDERID_Profile, FOLDERID_LocalAppData, FOLDERID_LocalAppDataLow,
                                    FOLDERID_RoamingAppData, FOLDERID_ProgramData, FOLDERID_ProgramFiles, FOLDERID_ProgramFilesX86,
                                    FOLDERID_Documents, FOLDERID_Downloads, FOLDERID_Desktop, FOLDERID_Pictures, FOLDERID_Videos,
                                    FOLDERID_Music})
            if (std::wstring k = Known(id); !k.empty()) v.push_back(Trim(k));
        return v;
    }();
    for (const std::wstring& b : bad)
        if (_wcsicmp(p.c_str(), b.c_str()) == 0) return false;
    return true;
}

// ---------- tamaños y fechas ----------

uint64_t Cluster() {
    static const uint64_t c = [] {
        DWORD spc = 0, bps = 0, fc = 0, tc = 0;
        return GetDiskFreeSpaceW(SystemDriveRoot().c_str(), &spc, &bps, &fc, &tc) && spc && bps ? (uint64_t)spc * bps : 4096ull;
    }();
    return c;
}
uint64_t OnDisk(uint64_t size) { return (size + Cluster() - 1) / Cluster() * Cluster(); }
uint64_t U64(const FILETIME& f) { return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime; }
uint64_t NowFt() {
    FILETIME f;
    GetSystemTimeAsFileTime(&f);
    return U64(f);
}
// Viejo = creado y modificado antes del corte (un fichero recién extraído puede traer una fecha antigua).
bool Old(const WIN32_FIND_DATAW& fd, uint64_t cutoff) {
    return !cutoff || (U64(fd.ftCreationTime) < cutoff && U64(fd.ftLastWriteTime) < cutoff);
}

// ---------- recorrer y borrar ----------

struct Walk {
    uint64_t cutoff = 0;
    bool del = false;
    CleanProgress* p = nullptr;
    uint64_t bytes = 0, files = 0, keep = 0, skipped = 0, skippedBytes = 0;
    bool denied = false;
};

bool DeleteOne(const std::wstring& path, DWORD attrs) {
    const std::wstring lp = LongPath(path);
    if (DeleteFileW(lp.c_str())) return true;
    if (attrs & FILE_ATTRIBUTE_READONLY) {
        if (SetFileAttributesW(lp.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY)) {
            if (DeleteFileW(lp.c_str())) return true;
            SetFileAttributesW(lp.c_str(), attrs);
        }
    }
    return false;
}

// Devuelve true si la carpeta queda vacía.
bool WalkDir(const std::wstring& dir, const CleanDir& cd, bool top, Walk& w, int depth) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(LongPath(Join(dir, L"*")).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        if (top && GetLastError() == ERROR_ACCESS_DENIED) w.denied = true;
        return false;
    }
    bool empty = true;
    do {
        const wchar_t* nm = fd.cFileName;
        if (nm[0] == L'.' && (nm[1] == 0 || (nm[1] == L'.' && nm[2] == 0))) continue;
        const std::wstring full = Join(dir, nm);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {  // enlaces: ni se siguen ni se borran
            empty = false;
            continue;
        }
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!cd.recurse || depth > 64) {
                empty = false;
                continue;
            }
            const bool sub = WalkDir(full, cd, false, w, depth + 1);
            // una carpeta vacía se quita si también es vieja (la de un programa que se está instalando, no)
            const bool oldDir = !w.cutoff || U64(fd.ftCreationTime) < w.cutoff;
            if (!(w.del && sub && oldDir && RemoveDirectoryW(LongPath(full).c_str()))) empty = false;
            continue;
        }
        if (!PathMatchSpecW(nm, cd.pattern.c_str())) {
            empty = false;
            continue;
        }
        const uint64_t disk = OnDisk(((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow);
        if (!Old(fd, w.cutoff)) {
            w.keep += disk;
            empty = false;
            continue;
        }
        if (!w.del) {
            w.bytes += disk;
            w.files++;
        } else if (DeleteOne(full, fd.dwFileAttributes)) {
            w.bytes += disk;
            w.files++;
            if (w.p) {
                w.p->bytes += disk;
                w.p->files++;
            }
        } else {
            w.skipped++;
            w.skippedBytes += disk;
            empty = false;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return empty;
}

void WalkSource(CleanSource& s, Walk& w) {
    for (const CleanDir& d : s.dirs) {
        if (d.isFile) {
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW(LongPath(d.path).c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE) continue;
            FindClose(h);
            if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            const uint64_t disk = OnDisk(((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow);
            if (!Old(fd, w.cutoff)) w.keep += disk;
            else if (!w.del) w.bytes += disk, w.files++;
            else if (DeleteOne(d.path, fd.dwFileAttributes)) {
                w.bytes += disk, w.files++;
                if (w.p) w.p->bytes += disk, w.p->files++;
            } else w.skipped++, w.skippedBytes += disk;
        } else if (SafeDir(d.path)) {
            WalkDir(d.path, d, true, w, 0);
        }
    }
}

uint64_t DirSize(const std::wstring& dir, uint64_t* files = nullptr) {
    Walk w;
    CleanDir cd{dir};
    WalkDir(dir, cd, true, w, 0);
    if (files) *files = w.files;
    return w.bytes;
}

// ---------- procesos ----------

DWORD RunHidden(std::wstring cmd, DWORD timeoutMs) {
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return (DWORD)-1;
    WaitForSingleObject(pi.hProcess, timeoutMs);
    DWORD code = (DWORD)-1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

std::set<std::wstring> RunningExes() {
    std::set<std::wstring> s;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return s;
    PROCESSENTRY32W pe{sizeof(pe)};
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        std::wstring n = pe.szExeFile;
        CharLowerBuffW(n.data(), (DWORD)n.size());
        s.insert(n);
    }
    CloseHandle(snap);
    return s;
}

// ---------- instantáneas de volumen (puntos de restauración) por WMI ----------

struct Shadows {
    bool ok = false;
    uint64_t used = 0;
    std::vector<std::pair<std::wstring, std::wstring>> list;  // (fecha de creación, ruta WMI)
};

std::wstring VolumeGuid() {
    wchar_t v[MAX_PATH];
    if (!GetVolumeNameForVolumeMountPointW(SystemDriveRoot().c_str(), v, MAX_PATH)) return L"";
    std::wstring s = v;
    const size_t a = s.find(L'{'), b = s.find(L'}');
    return a != std::wstring::npos && b != std::wstring::npos ? s.substr(a, b - a + 1) : L"";
}

bool HasGuid(const VARIANT& v, const std::wstring& guid) {
    if (v.vt != VT_BSTR || !v.bstrVal || guid.empty()) return false;
    std::wstring s = v.bstrVal;
    CharUpperBuffW(s.data(), (DWORD)s.size());
    std::wstring g = guid;
    CharUpperBuffW(g.data(), (DWORD)g.size());
    return s.find(g) != std::wstring::npos;
}

std::wstring Str(const VARIANT& v) { return v.vt == VT_BSTR && v.bstrVal ? std::wstring(v.bstrVal) : L""; }

IWbemServices* Wmi() {
    IWbemLocator* loc = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, (void**)&loc))) return nullptr;
    IWbemServices* svc = nullptr;
    BSTR ns = SysAllocString(L"ROOT\\CIMV2");
    const HRESULT hr = loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc);
    SysFreeString(ns);
    loc->Release();
    if (FAILED(hr)) return nullptr;
    CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE,
                      nullptr, EOAC_NONE);
    return svc;
}

template <class F>
bool WmiQuery(IWbemServices* svc, const wchar_t* wql, F&& each) {
    BSTR lang = SysAllocString(L"WQL"), q = SysAllocString(wql);
    IEnumWbemClassObject* en = nullptr;
    const HRESULT hr = svc->ExecQuery(lang, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
    SysFreeString(lang);
    SysFreeString(q);
    if (FAILED(hr) || !en) return false;
    for (;;) {
        IWbemClassObject* o = nullptr;
        ULONG n = 0;
        if (FAILED(en->Next(WBEM_INFINITE, 1, &o, &n)) || n == 0) break;
        each(o);
        o->Release();
    }
    en->Release();
    return true;
}

Shadows QueryShadows(IWbemServices* svc) {
    Shadows r;
    const std::wstring guid = VolumeGuid();
    if (!svc || guid.empty()) return r;
    r.ok = WmiQuery(svc, L"SELECT * FROM Win32_ShadowCopy", [&](IWbemClassObject* o) {
        VARIANT vol, date, path;
        VariantInit(&vol), VariantInit(&date), VariantInit(&path);
        o->Get(L"VolumeName", 0, &vol, nullptr, nullptr);
        o->Get(L"InstallDate", 0, &date, nullptr, nullptr);
        o->Get(L"__RELPATH", 0, &path, nullptr, nullptr);
        if (HasGuid(vol, guid) && !Str(path).empty()) r.list.emplace_back(Str(date), Str(path));
        VariantClear(&vol), VariantClear(&date), VariantClear(&path);
    });
    WmiQuery(svc, L"SELECT * FROM Win32_ShadowStorage", [&](IWbemClassObject* o) {
        VARIANT vol, used;
        VariantInit(&vol), VariantInit(&used);
        o->Get(L"Volume", 0, &vol, nullptr, nullptr);
        o->Get(L"UsedSpace", 0, &used, nullptr, nullptr);
        if (HasGuid(vol, guid)) {
            if (used.vt == VT_BSTR) r.used += _wcstoui64(used.bstrVal, nullptr, 10);
            else if (used.vt == VT_UI8) r.used += used.ullVal;
            else if (used.vt == VT_I8) r.used += (uint64_t)used.llVal;
        }
        VariantClear(&vol), VariantClear(&used);
    });
    std::sort(r.list.begin(), r.list.end());
    return r;
}

// ---------- catálogo ----------

void AddDir(CleanItem& it, const std::wstring& label, const std::wstring& path, const wchar_t* pattern = L"*", bool recurse = true) {
    if (path.empty() || !IsRealDir(path) || !SafeDir(path)) return;
    CleanSource s;
    s.label = label.empty() ? path : label;
    s.dirs.push_back({Trim(path), pattern, recurse, false});
    it.src.push_back(std::move(s));
}

// Varias carpetas bajo una misma etiqueta (solo las que existen).
void AddGroup(CleanItem& it, const std::wstring& label, const std::vector<std::wstring>& dirs) {
    CleanSource s;
    s.label = label;
    for (const std::wstring& d : dirs)
        if (!d.empty() && IsRealDir(d) && SafeDir(d)) s.dirs.push_back({Trim(d), L"*", true, false});
    if (!s.dirs.empty()) it.src.push_back(std::move(s));
}

std::wstring ListEs(const std::vector<std::wstring>& v) {
    std::wstring s;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) s += i + 1 == v.size() ? L" y " : L", ";
        s += v[i];
    }
    return s;
}

std::vector<std::wstring> SteamShaderCaches() {
    std::vector<std::wstring> out;
    wchar_t buf[MAX_PATH];
    DWORD sz = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, buf, &sz) != ERROR_SUCCESS)
        return out;
    std::wstring steam = buf;
    std::replace(steam.begin(), steam.end(), L'/', L'\\');
    std::vector<std::wstring> libs = {steam};
    // otras bibliotecas de juegos: líneas «"path"  "D:\\SteamLibrary"» de libraryfolders.vdf
    HANDLE f = CreateFileW(Join(steam, L"steamapps\\libraryfolders.vdf").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        std::string data(1 << 20, '\0');
        DWORD got = 0;
        ReadFile(f, data.data(), (DWORD)data.size(), &got, nullptr);
        CloseHandle(f);
        data.resize(got);
        for (size_t p = data.find("\"path\""); p != std::string::npos; p = data.find("\"path\"", p + 6)) {
            const size_t a = data.find('"', p + 6), b = a == std::string::npos ? a : data.find('"', a + 1);
            if (b == std::string::npos) break;
            std::string v = data.substr(a + 1, b - a - 1), u;
            for (size_t i = 0; i < v.size(); ++i) {
                if (v[i] == '\\' && i + 1 < v.size() && v[i + 1] == '\\') ++i;
                u += v[i];
            }
            const int n = MultiByteToWideChar(CP_UTF8, 0, u.data(), (int)u.size(), nullptr, 0);
            std::wstring w(n, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, u.data(), (int)u.size(), w.data(), n);
            libs.push_back(w);
        }
    }
    std::set<std::wstring> seen;
    for (const std::wstring& l : libs) {
        std::wstring d = Join(Trim(l), L"steamapps\\shadercache"), k = d;
        CharLowerBuffW(k.data(), (DWORD)k.size());
        if (seen.insert(k).second && OnSystemDrive(d)) out.push_back(d);
    }
    return out;
}

}  // namespace

std::wstring SystemDriveRoot() {
    static const std::wstring r = WinDir().substr(0, 2) + L"\\";
    return r;
}

uint64_t FreeBytes(const std::wstring& root) {
#if MFS_DEMO
    return DemoVolInfo(root).free;
#endif
    ULARGE_INTEGER avail{}, total{}, free{};
    return GetDiskFreeSpaceExW(root.c_str(), &avail, &total, &free) ? free.QuadPart : 0;
}

std::vector<CleanItem> CleanCatalog() {
    const std::wstring sys = SystemDriveRoot(), win = WinDir();
    const std::wstring local = Known(FOLDERID_LocalAppData), low = Known(FOLDERID_LocalAppDataLow),
                       roam = Known(FOLDERID_RoamingAppData), prof = Known(FOLDERID_Profile), pdata = Known(FOLDERID_ProgramData);
    const std::wstring drive = sys.substr(0, 2);
    std::vector<CleanItem> v;
    auto item = [&](const wchar_t* id, int group, const wchar_t* name, const std::wstring& desc) -> CleanItem& {
        CleanItem it;
        it.id = id, it.group = group, it.name = name, it.desc = desc;
        v.push_back(std::move(it));
        return v.back();
    };

    {
        CleanItem& it = item(L"utemp", 0, L"Temporales de tu usuario", L"Lo que dejan los programas en tu carpeta %TEMP%.");
        it.minAgeHours = 24;
        it.rule = L"Se dejan los de las últimas 24 horas{keep}.";
        wchar_t t[MAX_PATH], l[MAX_PATH];
        DWORD n = GetTempPathW(MAX_PATH, t);
        if (n && n < MAX_PATH) {
            std::wstring temp = GetLongPathNameW(t, l, MAX_PATH) ? l : t;  // a veces viene en forma corta 8.3
            AddDir(it, L"%TEMP%  (" + Trim(temp) + L")", temp);
        }
    }
    {
        CleanItem& it = item(L"wtemp", 0, L"Temporales de Windows", L"La carpeta " + Join(win, L"Temp") + L".");
        it.admin = true, it.minAgeHours = 24;
        it.rule = L"Se dejan los de las últimas 24 horas{keep}.";
        AddDir(it, L"", Join(win, L"Temp"));
    }
    {
        CleanItem& it = item(L"wu", 0, L"Descargas de Windows Update", L"Actualizaciones que ya están instaladas.");
        it.admin = true;
        it.rule = L"Solo las descargas: el historial de actualizaciones se queda. Lo que esté usando una actualización a medias se salta.";
        AddDir(it, L"", Join(win, L"SoftwareDistribution\\Download"));
        AddDir(it, L"Caché de Optimización de distribución",
               Join(win, L"ServiceProfiles\\NetworkService\\AppData\\Local\\Microsoft\\Windows\\DeliveryOptimization\\Cache"));
    }
    {
        CleanItem& it = item(L"dumps", 0, L"Volcados de programas que se colgaron", L"Ficheros .dmp e informes de error de tus programas.");
        AddDir(it, L"", Join(local, L"CrashDumps"));
        AddGroup(it, L"Informes de errores de Windows (los tuyos)",
                 {Join(local, L"Microsoft\\Windows\\WER\\ReportArchive"), Join(local, L"Microsoft\\Windows\\WER\\ReportQueue")});
    }
    {
        CleanItem& it = item(L"wer", 0, L"Informes de fallos del sistema", L"Volcados del núcleo e informes de errores de Windows.");
        it.admin = true;
        AddDir(it, L"", Join(win, L"LiveKernelReports"));
        AddDir(it, L"", Join(win, L"Minidump"));
        if (IsRealFile(Join(win, L"MEMORY.DMP"))) {
            CleanSource s;
            s.label = Join(win, L"MEMORY.DMP");
            s.dirs.push_back({Join(win, L"MEMORY.DMP"), L"*", false, true});
            it.src.push_back(std::move(s));
        }
        AddGroup(it, L"Informes de errores de Windows (del sistema)",
                 {Join(pdata, L"Microsoft\\Windows\\WER\\ReportArchive"), Join(pdata, L"Microsoft\\Windows\\WER\\ReportQueue"),
                  Join(pdata, L"Microsoft\\Windows\\WER\\Temp")});
    }
    {
        CleanItem& it = item(L"web", 0, L"Caché de los navegadores", L"");
        struct Browser {
            const wchar_t *name, *rel, *exe;
        };
        static const Browser kBrowsers[] = {{L"Chrome", L"Google\\Chrome\\User Data", L"chrome.exe"},
                                            {L"Edge", L"Microsoft\\Edge\\User Data", L"msedge.exe"},
                                            {L"Brave", L"BraveSoftware\\Brave-Browser\\User Data", L"brave.exe"},
                                            {L"Vivaldi", L"Vivaldi\\User Data", L"vivaldi.exe"}};
        const std::set<std::wstring> running = RunningExes();
        std::vector<std::wstring> found, open;
        for (const Browser& b : kBrowsers) {
            const std::wstring base = Join(local, b.rel);
            if (!IsRealDir(base)) continue;
            std::vector<std::wstring> dirs, profiles;
            for (const wchar_t* top : {L"ShaderCache", L"GrShaderCache", L"GraphiteDawnCache"}) dirs.push_back(Join(base, top));
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileExW(Join(base, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchLimitToDirectories, nullptr, 0);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    const std::wstring n = fd.cFileName;
                    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
                    if (n != L"Default" && n.rfind(L"Profile ", 0) != 0 && n != L"Guest Profile") continue;
                    profiles.push_back(n);
                    for (const wchar_t* c : {L"Cache", L"Code Cache", L"GPUCache", L"DawnGraphiteCache", L"DawnWebGPUCache"})
                        dirs.push_back(Join(Join(base, n), c));
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            const size_t before = it.src.size();
            AddGroup(it, std::wstring(b.name) + L": Cache, Code Cache y GPUCache de " +
                             (profiles.size() == 1 ? L"1 perfil" : std::to_wstring(profiles.size()) + L" perfiles"), dirs);
            if (it.src.size() > before) {
                found.push_back(b.name);
                if (running.count(b.exe)) open.push_back(b.name);
            }
        }
        // Firefox: la caché está en Local\Mozilla\Firefox\Profiles\*\cache2
        {
            const std::wstring base = Join(local, L"Mozilla\\Firefox\\Profiles");
            std::vector<std::wstring> dirs;
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileExW(Join(base, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchLimitToDirectories, nullptr, 0);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.')
                        dirs.push_back(Join(Join(base, fd.cFileName), L"cache2"));
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            const size_t before = it.src.size();
            AddGroup(it, L"Firefox: cache2 de cada perfil", dirs);
            if (it.src.size() > before) {
                found.push_back(L"Firefox");
                if (running.count(L"firefox.exe")) open.push_back(L"Firefox");
            }
        }
        it.desc = (found.empty() ? std::wstring(L"Chrome, Edge, Brave y Firefox") : ListEs(found)) +
                  L". No toca historial, contraseñas ni sesiones.";
        if (!open.empty()) {
            const bool one = open.size() == 1;
            it.inUse = one ? open[0] + L" abierto" : ListEs(open) + L" abiertos";
            it.rule = ListEs(open) + (one ? L" está abierto: lo que esté usando se salta. Ciérralo antes si quieres limpiar más."
                                          : L" están abiertos: lo que estén usando se salta. Ciérralos antes si quieres limpiar más.");
        } else {
            it.rule = L"Solo las carpetas de caché de cada perfil.";
        }
    }
    {
        CleanItem& it = item(L"shader", 0, L"Caché de sombreadores", L"");
        std::vector<std::wstring> names;
        auto grp = [&](const wchar_t* name, std::vector<std::wstring> dirs) {
            const size_t before = it.src.size();
            AddGroup(it, name, dirs);
            if (it.src.size() > before) names.push_back(name);
        };
        grp(L"NVIDIA", {Join(local, L"NVIDIA\\DXCache"), Join(local, L"NVIDIA\\GLCache"), Join(low, L"NVIDIA\\PerDriverVersion\\DXCache"),
                        Join(low, L"NVIDIA\\PerDriverVersion\\GLCache")});
        grp(L"AMD", {Join(local, L"AMD\\DxCache"), Join(local, L"AMD\\DxcCache"), Join(local, L"AMD\\VkCache"), Join(local, L"AMD\\GLCache")});
        grp(L"Intel", {Join(local, L"Intel\\ShaderCache")});
        grp(L"DirectX", {Join(local, L"D3DSCache")});
        grp(L"Steam", SteamShaderCaches());
        it.desc = (names.empty() ? std::wstring(L"NVIDIA, AMD, DirectX y Steam") : ListEs(names)) +
                  L". Los juegos la vuelven a crear al arrancar.";
        it.rule = L"Los primeros minutos de cada juego pueden dar algún tirón mientras la rehace.";
    }
    {
        CleanItem& it = item(L"thumbs", 0, L"Miniaturas del Explorador", L"Las vistas previas de fotos y vídeos. Se rehacen al abrir cada carpeta.");
        AddDir(it, Join(local, L"Microsoft\\Windows\\Explorer\\thumbcache_*.db"), Join(local, L"Microsoft\\Windows\\Explorer"), L"thumbcache_*.db", false);
        it.rule = L"Las que esté usando el Explorador en ese momento se saltan.";
    }
    {
        CleanItem& it = item(L"bin", 1, L"Vaciar la papelera", L"Lo que hay en ella dejará de poder recuperarse.");
        it.kind = CleanKind::RecycleBin;
        CleanSource s;
        s.label = L"Papelera de " + drive;
        it.src.push_back(s);
    }
    {
        CleanItem& it = item(L"dev", 1, L"Cachés de programación", L"");
        std::vector<std::wstring> names;
        auto dev = [&](const wchar_t* name, const std::wstring& path) {
            const size_t before = it.src.size();
            AddDir(it, std::wstring(name) + L": " + path, path);
            if (it.src.size() > before) names.push_back(name);
        };
        std::wstring npm = Env(L"npm_config_cache");
        dev(L"npm", npm.empty() ? Join(local, L"npm-cache") : npm);
        if (npm.empty() && IsRealDir(Join(roam, L"npm-cache"))) dev(L"npm", Join(roam, L"npm-cache"));
        dev(L"Yarn", Join(local, L"Yarn\\Cache"));
        std::wstring gradle = Env(L"GRADLE_USER_HOME");
        dev(L"Gradle", Join(gradle.empty() ? Join(prof, L".gradle") : gradle, L"caches"));
        dev(L"Unity", Join(local, L"Unity\\cache"));
        std::wstring nuget = Env(L"NUGET_PACKAGES");
        dev(L"NuGet", nuget.empty() ? Join(prof, L".nuget\\packages") : nuget);
        dev(L"NuGet", Join(local, L"NuGet\\v3-cache"));
        std::wstring pip = Env(L"PIP_CACHE_DIR");
        dev(L"pip", pip.empty() ? Join(local, L"pip\\cache") : pip);
        std::wstring gocache = Env(L"GOCACHE");
        dev(L"Go", gocache.empty() ? Join(local, L"go-build") : gocache);
        dev(L"Cargo", Join(prof, L".cargo\\registry\\cache"));
        names.erase(std::unique(names.begin(), names.end()), names.end());
        it.desc = (names.empty() ? std::wstring(L"npm, Gradle, Unity, NuGet y pip") : ListEs(names)) +
                  L". Se vuelven a descargar cuando hagan falta.";
        it.rule = L"Solo las cachés globales: tus proyectos no se tocan. La próxima compilación de cada uno tardará más.";
    }
    {
        CleanItem& it = item(L"hiber", 1, L"Desactivar la hibernación", L"Borra hiberfil.sys. Pierdes «Hibernar» y el inicio rápido de Windows.");
        it.kind = CleanKind::Hibernation;
        it.admin = true;
        it.rule = L"Es lo mismo que «powercfg /h off». Se vuelve a activar con «powercfg /h on».";
        CleanSource s;
        s.label = sys + L"hiberfil.sys";
        it.src.push_back(s);
    }
    {
        CleanItem& it = item(L"rp", 1, L"Puntos de restauración antiguos", L"Instantáneas del sistema. Se queda la más reciente.");
        it.kind = CleanKind::RestorePoints;
        it.admin = true, it.estimate = true;
        it.rule = L"Se queda el punto de restauración más reciente{keep}. La cifra es una estimación.";
        CleanSource s;
        s.label = sys + L"System Volume Information (instantáneas de volumen)";
        it.src.push_back(s);
    }
    {
        CleanItem& it = item(L"sxs", 1, L"Componentes viejos de Windows", L"Versiones antiguas que guarda WinSxS. Tarda unos minutos.");
        it.kind = CleanKind::ComponentStore;
        it.admin = true, it.sizeLater = true;
        it.rule = L"Es lo mismo que «DISM /Online /Cleanup-Image /StartComponentCleanup». Después ya no se pueden desinstalar "
                  L"las actualizaciones instaladas. Cuánto libera se sabe al acabar.";
        CleanSource s;
        s.label = Join(win, L"WinSxS") + L" (componentes sustituidos)";
        it.src.push_back(s);
    }
#if MFS_DEMO
    DemoCatalog(v);
#endif
    return v;
}

void CleanMeasure(CleanItem& it, bool elevated) {
#if MFS_DEMO
    (void)elevated;
    DemoMeasure(it);
    return;
#endif
    it.bytes = it.files = it.keep = 0;
    it.denied = false;
    switch (it.kind) {
        case CleanKind::Files: {
            const uint64_t cutoff = it.minAgeHours > 0 ? NowFt() - (uint64_t)(it.minAgeHours * 36e9) : 0;
            bool allDenied = !it.src.empty();
            for (CleanSource& s : it.src) {
                Walk w;
                w.cutoff = cutoff;
                WalkSource(s, w);
                s.bytes = w.bytes, s.files = w.files, s.keep = w.keep, s.denied = w.denied;
                it.bytes += w.bytes, it.files += w.files, it.keep += w.keep;
                allDenied &= w.denied;
            }
            it.denied = allDenied;
            break;
        }
        case CleanKind::RecycleBin: {
            SHQUERYRBINFO q{sizeof(q)};
            if (SUCCEEDED(SHQueryRecycleBinW(SystemDriveRoot().c_str(), &q))) it.bytes = (uint64_t)q.i64Size, it.files = (uint64_t)q.i64NumItems;
            break;
        }
        case CleanKind::Hibernation: {
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW((SystemDriveRoot() + L"hiberfil.sys").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                FindClose(h);
                it.bytes = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                it.files = 1;
            }
            break;
        }
        case CleanKind::RestorePoints: {
            if (!elevated) {
                it.denied = true;
                break;
            }
            IWbemServices* svc = Wmi();
            const Shadows s = QueryShadows(svc);
            if (svc) svc->Release();
            if (!s.ok) {
                it.denied = true;
                break;
            }
            const uint64_t n = s.list.size();
            it.keep = n ? s.used / n : s.used;
            it.bytes = n >= 2 ? s.used - it.keep : 0;
            break;
        }
        case CleanKind::ComponentStore:
            it.denied = !elevated;
            break;
    }
    if (it.kind != CleanKind::Files && !it.src.empty()) {
        it.src[0].bytes = it.bytes, it.src[0].files = it.kind == CleanKind::RestorePoints ? 0 : it.files;
        it.src[0].keep = it.keep, it.src[0].denied = it.denied;
    }
    it.measured = true;
}

void CleanRun(CleanItem& it, CleanProgress& p) {
#if MFS_DEMO
    DemoRun(it, p);  // la demostración no borra nada
    return;
#endif
    it.freed = it.skipped = it.skippedBytes = 0;
    it.error.clear();
    const std::wstring root = SystemDriveRoot();
    switch (it.kind) {
        case CleanKind::Files: {
            const uint64_t cutoff = it.minAgeHours > 0 ? NowFt() - (uint64_t)(it.minAgeHours * 36e9) : 0;
            for (CleanSource& s : it.src) {
                Walk w;
                w.cutoff = cutoff, w.del = true, w.p = &p;
                WalkSource(s, w);
                it.freed += w.bytes, it.skipped += w.skipped, it.skippedBytes += w.skippedBytes;
            }
            break;
        }
        case CleanKind::RecycleBin: {
            SHQUERYRBINFO a{sizeof(a)}, b{sizeof(b)};
            SHQueryRecycleBinW(root.c_str(), &a);
            SHEmptyRecycleBinW(nullptr, root.c_str(), SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
            SHQueryRecycleBinW(root.c_str(), &b);
            it.freed = a.i64Size > b.i64Size ? (uint64_t)(a.i64Size - b.i64Size) : 0;
            it.skipped = (uint64_t)b.i64NumItems, it.skippedBytes = (uint64_t)b.i64Size;
            break;
        }
        case CleanKind::Hibernation: {
            CleanMeasure(it, true);
            const uint64_t size = it.bytes;
            RunHidden(L"\"" + Join(WinDir(), L"System32\\powercfg.exe") + L"\" /hibernate off", 120000);
            if (GetFileAttributesW((root + L"hiberfil.sys").c_str()) == INVALID_FILE_ATTRIBUTES) it.freed = size;
            else it.error = L"Windows no ha dejado desactivar la hibernación.";
            break;
        }
        case CleanKind::RestorePoints: {
            IWbemServices* svc = Wmi();
            Shadows s = QueryShadows(svc);
            if (!svc || !s.ok) {
                it.error = L"No se han podido leer las instantáneas.";
                if (svc) svc->Release();
                break;
            }
            for (size_t i = 0; i + 1 < s.list.size(); ++i) {  // la última de la lista es la más reciente: se queda
                BSTR path = SysAllocString(s.list[i].second.c_str());
                if (FAILED(svc->DeleteInstance(path, 0, nullptr, nullptr))) it.skipped++;
                SysFreeString(path);
            }
            const Shadows after = QueryShadows(svc);
            svc->Release();
            it.freed = s.used > after.used ? s.used - after.used : 0;
            break;
        }
        case CleanKind::ComponentStore: {
            const uint64_t before = FreeBytes(root);
            const DWORD code = RunHidden(L"\"" + Join(WinDir(), L"System32\\Dism.exe") + L"\" /Online /Cleanup-Image /StartComponentCleanup", INFINITE);
            const uint64_t after = FreeBytes(root);
            it.freed = after > before ? after - before : 0;
            if (code != 0) it.error = L"DISM ha terminado con el código " + std::to_wstring((long)code) + L".";
            break;
        }
    }
}

std::vector<CleanInfo> CleanInfos() {
#if MFS_DEMO
    return DemoInfos();
#endif
    std::vector<CleanInfo> out;
    const std::wstring local = Known(FOLDERID_LocalAppData), prof = Known(FOLDERID_Profile), down = Known(FOLDERID_Downloads);
    auto fileInfo = [&](const std::wstring& name, const std::wstring& desc, const std::wstring& path) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(LongPath(path).c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        FindClose(h);
        out.push_back({name, desc, path, ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow, 1, false});
    };
    auto dirInfo = [&](const std::wstring& name, const std::wstring& desc, const std::wstring& path) {
        if (!IsRealDir(path)) return;
        CleanInfo ci{name, desc, path, 0, 0, true};
        ci.bytes = DirSize(path, &ci.files);
        out.push_back(ci);
    };
    // Docker y WSL: discos virtuales que crecen y no encogen solos
    for (const wchar_t* rel : {L"Docker\\wsl\\disk\\docker_data.vhdx", L"Docker\\wsl\\data\\ext4.vhdx", L"Docker\\wsl\\main\\ext4.vhdx"})
        fileInfo(L"Disco de Docker", L"No encoge solo al borrar imágenes: límpialo y compáctalo desde Docker.", Join(local, rel));
    {
        WIN32_FIND_DATAW fd;
        const std::wstring pk = Join(local, L"Packages");
        HANDLE h = FindFirstFileExW(Join(pk, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchLimitToDirectories, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                const std::wstring vhd = Join(Join(pk, fd.cFileName), L"LocalState\\ext4.vhdx");
                if (fd.cFileName[0] == L'.' || !IsRealFile(vhd)) continue;
                std::wstring distro = fd.cFileName;  // «CanonicalGroupLimited.Ubuntu24.04LTS_79rhkp1fndgsc»
                distro = distro.substr(0, distro.find(L'_'));
                if (size_t dot = distro.find(L'.'); dot != std::wstring::npos) distro = distro.substr(dot + 1);
                fileInfo(L"Disco de WSL (" + distro + L")", L"Linux dentro de Windows: el disco no encoge solo al borrar dentro.", vhd);
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    dirInfo(L"Emuladores de Android", L"Bórralos desde Android Studio si ya no los usas.", Join(prof, L".android\\avd"));
    if (IsRealDir(down)) {
        CleanInfo ci{L"Instaladores e ISO en Descargas", L"Si ya instalaste el programa, el instalador sobra.", down, 0, 0, true};
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileExW(LongPath(Join(down, L"*")).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
                if (PathMatchSpecW(fd.cFileName, L"*.iso") || PathMatchSpecW(fd.cFileName, L"*.exe") || PathMatchSpecW(fd.cFileName, L"*.msi")) {
                    ci.bytes += OnDisk(((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow);
                    ci.files++;
                }
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        if (ci.files) out.push_back(ci);
    }
    dirInfo(L"Instalación anterior de Windows",
            L"Se quita en Configuración > Sistema > Almacenamiento > Archivos temporales.", SystemDriveRoot() + L"Windows.old");
    out.erase(std::remove_if(out.begin(), out.end(), [](const CleanInfo& c) { return !OnSystemDrive(c.path) || c.bytes < (256ull << 20); }),
              out.end());
    return out;
}
