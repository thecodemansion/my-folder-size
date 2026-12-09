// mfs.exe: escaneo por línea de comandos para probar y medir.
//   mfs [--mode auto|mft|walk] [--top N] [--threads N] <unidad o carpeta>
//   mfs --clean      lo que liberaría el limpiador (no borra nada)
//   mfs --version
#include "clean.h"
#include "format.h"
#include "model.h"
#include "version.h"
#include "volume.h"
#include <objbase.h>
#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>
#include <cstdio>
#include <string>

static void Out(const std::wstring& s) {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0, w = 0;
    if (GetConsoleMode(h, &mode)) {
        WriteConsoleW(h, s.data(), (DWORD)s.size(), &w, nullptr);
    } else {
        int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
        std::string u(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), u.data(), n, nullptr, nullptr);
        WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr);
    }
}

// Lectura directa (sin caché, solapada) de un fichero o volumen, para medir lo que da el disco.
static int ReadTest(const std::wstring& path, int threads, uint32_t chunkKB, uint64_t limit) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        Out(L"No se puede abrir " + path + L" (error " + std::to_wstring(GetLastError()) + L")\n");
        return 1;
    }
    const uint64_t chunk = (uint64_t)(chunkKB ? chunkKB : 4096) * 1024;
    LARGE_INTEGER sz{};
    uint64_t total = limit;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0) total = std::min<uint64_t>(limit, (uint64_t)sz.QuadPart);
    total = total / chunk * chunk;
    if (threads <= 0) threads = 12;
    std::atomic<uint64_t> next{0}, done{0};
    const double t0 = Now();
    std::vector<std::thread> th;
    for (int i = 0; i < threads; ++i)
        th.emplace_back([&] {
            void* buf = VirtualAlloc(nullptr, chunk, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            for (;;) {
                const uint64_t off = next.fetch_add(chunk);
                if (off >= total) break;
                OVERLAPPED ov{};
                ov.Offset = (DWORD)off;
                ov.OffsetHigh = (DWORD)(off >> 32);
                ov.hEvent = ev;
                DWORD got = 0;
                BOOL ok = ReadFile(h, buf, (DWORD)chunk, nullptr, &ov);
                if (ok || GetLastError() == ERROR_IO_PENDING) ok = GetOverlappedResult(h, &ov, &got, TRUE);
                if (!ok) break;
                done += got;
            }
            CloseHandle(ev);
            VirtualFree(buf, 0, MEM_RELEASE);
        });
    for (auto& t : th) t.join();
    const double secs = Now() - t0;
    CloseHandle(h);
    wchar_t line[256];
    swprintf_s(line, L"Leídos %s en %.2f s: %.0f MB/s (%d hilos, bloques de %llu KB)\n", FmtSize(done).c_str(), secs,
               done / 1048576.0 / std::max(secs, 1e-6), threads, chunk / 1024);
    Out(line);
    return 0;
}

static std::wstring Pad(std::wstring s, size_t n, bool right = true) {
    if (s.size() >= n) return s;
    return right ? std::wstring(n - s.size(), L' ') + s : s + std::wstring(n - s.size(), L' ');
}

// Lo que liberaría el limpiador, categoría por categoría. Solo mide: no borra nada.
static int CleanReport() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool elev = IsElevated();
    const double t0 = Now();
    std::vector<CleanItem> items = CleanCatalog();
    std::vector<std::thread> th;
    for (CleanItem& it : items)
        th.emplace_back([&it, elev] {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            CleanMeasure(it, elev);
            CoUninitialize();
        });
    for (auto& t : th) t.join();
    const std::vector<CleanInfo> infos = CleanInfos();
    std::wstring s = L"Limpiador en " + SystemDriveRoot() + (elev ? L" (administrador)" : L" (sin administrador)") +
                     L", medido en " + FmtSecs(Now() - t0) + L"\n";
    uint64_t total = 0;
    for (int grp = 0; grp < 2; ++grp) {
        s += grp == 0 ? L"\nSe vuelve a crear solo:\n" : L"\nRevisa antes de marcarlo:\n";
        for (const CleanItem& it : items) {
            if (it.group != grp) continue;
            const std::wstring size = it.sizeLater ? L"al acabar" : it.denied ? L"sin acceso" : FmtSize(it.bytes);
            std::wstring note;
            if (it.admin && !elev) note += L"  [necesita admin]";
            if (!it.inUse.empty()) note += L"  [" + it.inUse + L"]";
            if (it.keep) note += L"  (se deja " + FmtSize(it.keep) + L")";
            s += Pad(size, 11) + L"  " + Pad(it.files ? FmtNum(it.files) : L"", 10) + L"  " + it.name + note + L"\n";
            if (!it.denied && !it.sizeLater) total += it.bytes;
            if (it.kind != CleanKind::Files) continue;
            for (const CleanSource& c : it.src)
                if (c.bytes || c.keep || c.denied)
                    s += Pad(c.denied ? L"sin acceso" : FmtSize(c.bytes), 25) + L"      " + c.label + L"\n";
        }
    }
    s += L"\nTotal que se podría liberar: " + FmtSize(total) + L"\n";
    if (!infos.empty()) {
        s += L"\nPara revisar a mano (el limpiador no lo borra):\n";
        for (const CleanInfo& c : infos) s += Pad(FmtSize(c.bytes), 11) + L"  " + c.name + L"  " + c.path + L"\n";
    }
    Out(s);
    CoUninitialize();
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    ScanMode mode = ScanMode::Auto;
    size_t top = 15;
    int threads = 0;
    std::wstring target, readTest;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--mode" && i + 1 < argc) {
            std::wstring m = argv[++i];
            mode = m == L"mft" ? ScanMode::Mft : m == L"walk" ? ScanMode::Walk : ScanMode::Auto;
        } else if (a == L"--top" && i + 1 < argc) {
            top = (size_t)_wtoi(argv[++i]);
        } else if (a == L"--readtest" && i + 1 < argc) {
            readTest = argv[++i];
        } else if (a == L"--chunk" && i + 1 < argc) {
            gMftChunkKB = (uint32_t)_wtoi(argv[++i]);
        } else if (a == L"--threads" && i + 1 < argc) {
            threads = _wtoi(argv[++i]);
            gMftThreads = threads;
        } else if (a == L"--clean") {
            return CleanReport();
        } else if (a == L"--version" || a == L"-v") {
            Out(L"MyFolderSize " MFS_VERSION_W L"\n");
            return 0;
        } else if (a == L"-h" || a == L"--help") {
            Out(L"Uso: mfs [--mode auto|mft|walk] [--top N] [--threads N] [--chunk KB] <unidad o carpeta>\n"
                L"     mfs --clean     lo que liberaría el limpiador (no borra nada)\n"
                L"     mfs --version\n");
            return 0;
        } else {
            target = a;
        }
    }
    if (!readTest.empty()) return ReadTest(readTest, threads, gMftChunkKB, 4ull << 30);
    if (target.empty()) target = L"C:\\";
    ScanProgress prog;
    std::wstring err;
    std::unique_ptr<Tree> t;
    if (threads > 0 && mode == ScanMode::Walk) {
        LARGE_INTEGER f, t0, t1;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&t0);
        std::wstring tg = NormalizeTarget(target);
        t = ScanWalk(tg, prog, err, threads);
        if (t) {
            t->isVolume = IsDriveRoot(tg);
            if (t->isVolume) {
                VolInfo v = GetVolInfo(tg);
                t->volTotal = v.total;
                t->volUsed = v.total - v.free;
            }
            t->Finalize();
            QueryPerformanceCounter(&t1);
            t->seconds = double(t1.QuadPart - t0.QuadPart) / double(f.QuadPart);
        }
    } else {
        t = Scan(target, mode, prog, err);
    }
    if (!t) {
        Out(L"Error: " + err + L"\n");
        return 1;
    }
    const Node& r = t->nodes[0];
    std::wstring s;
    s += L"Ruta:           " + t->rootPath + L"\n";
    s += L"Método:         " + t->method + (IsElevated() ? L" (administrador)" : L" (sin administrador)") + L"\n";
    s += L"Tiempo:         " + FmtSecs(t->seconds) + L"  (" + t->timing + L")\n";
    s += L"Elementos:      " + FmtNum(t->Items()) + L" (" + FmtNum(r.files) + L" ficheros, " + FmtNum(r.dirs) +
         L" carpetas)\n";
    s += L"Tamaño:         " + FmtSize(r.size) + L" (" + FmtNum(r.size) + L" bytes)\n";
    s += L"En disco:       " + FmtSize(r.alloc) + L"\n";
    if (t->isVolume) {
        s += L"Volumen usado:  " + FmtSize(t->volUsed) + L" de " + FmtSize(t->volTotal) + L"\n";
        if (t->unacc != NONE) s += L"No contabiliz.: " + FmtSize(t->nodes[t->unacc].alloc) + L"\n";
    }
    s += L"\nCarpetas y ficheros de primer nivel:\n";
    size_t k = 0;
    for (uint32_t c : t->Children(0)) {
        if (k++ >= top) break;
        const Node& n = t->nodes[c];
        s += Pad(FmtSize(n.size), 11) + L"  " + Pad(FmtSize(n.alloc), 11) + L"  " + Pad(FmtNum(n.files), 11) + L"  " +
             std::wstring(t->Name(c)) + (n.isDir() ? L"\\" : L"") + ((n.flags & NF_DENIED) ? L"  [sin acceso]" : L"") +
             L"\n";
    }
    s += L"\nFicheros más grandes:\n";
    for (uint32_t i : t->TopFiles(top)) s += Pad(FmtSize(t->nodes[i].size), 11) + L"  " + t->Path(i) + L"\n";
    s += L"\nPor extensión:\n";
    auto st = t->ExtStats();
    for (size_t i = 0; i < std::min(top, st.size()); ++i) {
        const std::wstring& e = t->extNames[st[i].ext];
        s += Pad(FmtSize(st[i].size), 11) + L"  " + Pad(FmtNum(st[i].files), 11) + L"  " +
             (e.empty() ? L"(sin extensión)" : L"." + e) + L"\n";
    }
    Out(s);
    return 0;
}
