#include "volume.h"
#include "model.h"
#include "demo.h"
#include <algorithm>

bool IsElevated() {
#if MFS_DEMO
    return true;  // la demostración hace como que lee la MFT
#endif
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION e{};
    DWORD len = 0;
    bool r = GetTokenInformation(tok, TokenElevation, &e, sizeof(e), &len) && e.TokenIsElevated;
    CloseHandle(tok);
    return r;
}

bool EnableBackupPrivilege() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) return false;
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    bool ok = LookupPrivilegeValueW(nullptr, SE_BACKUP_NAME, &tp.Privileges[0].Luid) &&
              AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), nullptr, nullptr) &&
              GetLastError() == ERROR_SUCCESS;
    CloseHandle(tok);
    return ok;
}

VolInfo GetVolInfo(const std::wstring& root) {
#if MFS_DEMO
    return DemoVolInfo(root);
#endif
    VolInfo v;
    v.root = root;
    v.type = GetDriveTypeW(root.c_str());
    wchar_t label[MAX_PATH + 1] = {}, fs[MAX_PATH + 1] = {};
    DWORD serial = 0, maxLen = 0, fl = 0;
    if (GetVolumeInformationW(root.c_str(), label, MAX_PATH, &serial, &maxLen, &fl, fs, MAX_PATH)) {
        v.label = label;
        v.fs = fs;
    }
    ULARGE_INTEGER avail{}, total{}, freeB{};
    if (GetDiskFreeSpaceExW(root.c_str(), &avail, &total, &freeB)) {
        v.total = total.QuadPart;
        v.free = freeB.QuadPart;
        v.ok = true;
    }
    return v;
}

std::vector<VolInfo> ListDrives() {
#if MFS_DEMO
    return DemoDrives();
#endif
    std::vector<VolInfo> out;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        std::wstring root = std::wstring(1, (wchar_t)(L'A' + i)) + L":\\";
        UINT t = GetDriveTypeW(root.c_str());
        if (t != DRIVE_FIXED && t != DRIVE_REMOVABLE && t != DRIVE_REMOTE) continue;
        VolInfo v = GetVolInfo(root);
        if (v.ok) out.push_back(v);
    }
    return out;
}

bool IsDriveRoot(const std::wstring& p) {
    return p.size() == 3 && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/') && iswalpha(p[0]);
}

std::wstring VolumeRootOf(const std::wstring& p) {
    if (p.size() >= 2 && p[1] == L':') return std::wstring(1, (wchar_t)towupper(p[0])) + L":\\";
    wchar_t buf[MAX_PATH] = {};
    if (GetVolumePathNameW(p.c_str(), buf, MAX_PATH)) return buf;
    return p;
}

std::wstring NormalizeTarget(std::wstring p) {
    while (!p.empty() && (p.back() == L'"' || p.back() == L' ')) p.pop_back();
    while (!p.empty() && (p.front() == L'"' || p.front() == L' ')) p.erase(p.begin());
    std::replace(p.begin(), p.end(), L'/', L'\\');
    if (p.size() == 2 && p[1] == L':') p += L'\\';
    wchar_t buf[32768];
    DWORD n = GetFullPathNameW(p.c_str(), 32768, buf, nullptr);
    if (n > 0 && n < 32768) p = buf;
    if (p.size() >= 2 && p[1] == L':') p[0] = (wchar_t)towupper(p[0]);
    if (!IsDriveRoot(p))
        while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    return p;
}

std::wstring LongPath(const std::wstring& p) {
    if (p.rfind(L"\\\\?\\", 0) == 0) return p;
    if (p.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + p.substr(2);
    return L"\\\\?\\" + p;
}

std::unique_ptr<Tree> Scan(const std::wstring& target0, ScanMode mode, ScanProgress& prog, std::wstring& err) {
#if MFS_DEMO
    (void)mode;
    return DemoScan(target0, prog, err);
#endif
    LARGE_INTEGER f, t0, t1;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    std::wstring target = NormalizeTarget(target0);
    const bool root = IsDriveRoot(target);
    VolInfo vi = GetVolInfo(VolumeRootOf(target));
    const bool ntfs = _wcsicmp(vi.fs.c_str(), L"NTFS") == 0;
    const bool local = vi.type == DRIVE_FIXED || vi.type == DRIVE_REMOVABLE;
    const bool canMft = root && vi.ok && ntfs && local && IsElevated();

    std::unique_ptr<Tree> t;
    std::wstring mftErr;
    if (mode != ScanMode::Walk && canMft) {
        prog.mft = true;
        t = ScanMft(target, prog, mftErr);
        if (prog.cancel) { err = L"Cancelado"; return nullptr; }
        if (!t && mode == ScanMode::Mft) { err = mftErr; return nullptr; }
    } else if (mode == ScanMode::Mft) {
        err = L"Para leer la MFT hace falta ejecutar como administrador y escanear una unidad NTFS local entera.";
        return nullptr;
    }
    if (!t) {
        prog.mft = false;
        prog.done = 0;
        prog.total = 0;
        t = ScanWalk(target, prog, err);
        if (!t) return nullptr;
        if (!mftErr.empty()) t->method = L"Modo normal (la MFT falló: " + mftErr + L")";
    }
    t->isVolume = root;
    if (root && vi.ok) {
        t->volTotal = vi.total;
        t->volUsed = vi.total - vi.free;
    }
    prog.phase = 1;
    t->Finalize();
    QueryPerformanceCounter(&t1);
    t->seconds = double(t1.QuadPart - t0.QuadPart) / double(f.QuadPart);
    return t;
}
