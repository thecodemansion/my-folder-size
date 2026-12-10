// Modo normal: recorre las carpetas con varios hilos leyendo cada directorio con
// GetFileInformationByHandleEx y búferes grandes (una llamada trae cientos de entradas).
#include "model.h"
#include "volume.h"
#include "demo.h"
#include <algorithm>
#include <condition_variable>
#include <thread>
#include <unordered_set>

namespace {

struct FileId {
    uint64_t lo, hi;
    bool operator==(const FileId&) const = default;
};
struct FileIdHash {
    size_t operator()(const FileId& f) const noexcept {
        uint64_t h = f.lo * 0x9E3779B97F4A7C15ull ^ (f.hi + 0x632BE59BD9B4E019ull);
        return (size_t)(h ^ (h >> 29));
    }
};

// Conjunto de identificadores de fichero repartido en trozos: detecta enlaces duros.
struct IdSet {
    static constexpr int K = 64;
    std::mutex m[K];
    std::unordered_set<FileId, FileIdHash> s[K];
    bool Insert(const FileId& id) {
        size_t k = (FileIdHash{}(id) >> 11) & (K - 1);
        std::lock_guard l(m[k]);
        return s[k].insert(id).second;
    }
};

struct Local {
    std::vector<Node> nodes;
    std::vector<wchar_t> names;
};

void AddEntry(Local& out, IdSet& ids, const wchar_t* name, size_t nameLen, DWORD attrs, uint64_t size,
              uint64_t alloc, uint64_t mtime, DWORD tag, const FileId* id) {
    if ((nameLen == 1 && name[0] == L'.') || (nameLen == 2 && name[0] == L'.' && name[1] == L'.')) return;
    Node n;
    n.nameOff = (uint32_t)out.names.size();
    n.nameLen = (uint16_t)std::min<size_t>(nameLen, 32767);
    out.names.insert(out.names.end(), name, name + n.nameLen);
    if (attrs & FILE_ATTRIBUTE_HIDDEN) n.flags |= NF_HIDDEN;
    if (attrs & FILE_ATTRIBUTE_SYSTEM) n.flags |= NF_SYSTEM;
    n.mtime = mtime;
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
        n.flags |= NF_DIR;
        if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(tag)) n.flags |= NF_LINK;
    } else {
        n.size = size;
        n.alloc = alloc;
        if (id && (id->lo || id->hi) && !ids.Insert(*id)) {
            n.flags |= NF_HARDLINK;
            n.size = n.alloc = 0;
        }
    }
    out.nodes.push_back(n);
}

// Devuelve false si no se ha podido abrir o leer la carpeta.
bool Enumerate(const std::wstring& path, std::vector<uint64_t>& buf, Local& out, IdSet& ids) {
    HANDLE h = CreateFileW(LongPath(path).c_str(), FILE_LIST_DIRECTORY,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool extd = true, first = true, ok = true;
    const DWORD bytes = (DWORD)(buf.size() * sizeof(uint64_t));
    for (;;) {
        FILE_INFO_BY_HANDLE_CLASS cls = extd ? (first ? FileIdExtdDirectoryRestartInfo : FileIdExtdDirectoryInfo)
                                             : (first ? FileFullDirectoryRestartInfo : FileFullDirectoryInfo);
        if (!GetFileInformationByHandleEx(h, cls, buf.data(), bytes)) {
            DWORD e = GetLastError();
            if (e == ERROR_NO_MORE_FILES) break;
            if (extd && first && (e == ERROR_INVALID_PARAMETER || e == ERROR_NOT_SUPPORTED ||
                                  e == ERROR_INVALID_FUNCTION || e == ERROR_INVALID_LEVEL)) {
                extd = false;
                continue;
            }
            if (first) ok = false;
            break;
        }
        first = false;
        const BYTE* b = (const BYTE*)buf.data();
        for (;;) {
            DWORD next;
            if (extd) {
                auto* e = (const FILE_ID_EXTD_DIR_INFO*)b;
                FileId id;
                memcpy(&id, e->FileId.Identifier, sizeof(id));
                AddEntry(out, ids, e->FileName, e->FileNameLength / sizeof(wchar_t), e->FileAttributes,
                         (uint64_t)e->EndOfFile.QuadPart, (uint64_t)e->AllocationSize.QuadPart,
                         (uint64_t)e->LastWriteTime.QuadPart, e->ReparsePointTag, &id);
                next = e->NextEntryOffset;
            } else {
                auto* e = (const FILE_FULL_DIR_INFO*)b;
                DWORD tag = (e->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ? e->EaSize : 0;
                AddEntry(out, ids, e->FileName, e->FileNameLength / sizeof(wchar_t), e->FileAttributes,
                         (uint64_t)e->EndOfFile.QuadPart, (uint64_t)e->AllocationSize.QuadPart,
                         (uint64_t)e->LastWriteTime.QuadPart, tag, nullptr);
                next = e->NextEntryOffset;
            }
            if (!next) break;
            b += next;
        }
    }
    CloseHandle(h);
    return ok;
}

}  // namespace

std::unique_ptr<Tree> ScanWalk(const std::wstring& path, ScanProgress& prog, std::wstring& err, int threads) {
#if MFS_DEMO
    (void)threads;
    return DemoWalk(path, prog, err);
#endif
    const double tStart = Now();
    EnableBackupPrivilege();  // con permisos de administrador deja leer carpetas protegidas
    DWORD a = GetFileAttributesW(LongPath(path).c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) {
        err = L"No se puede abrir " + path;
        return nullptr;
    }
    auto t = std::make_unique<Tree>();
    t->rootPath = path;
    t->method = L"Modo normal";
    t->Add(NONE, path, NF_DIR);
    t->nodes.reserve(1 << 20);
    t->names.reserve(1 << 24);

    if (threads <= 0) threads = (int)std::clamp(std::thread::hardware_concurrency(), 2u, 16u);
    auto ids = std::make_unique<IdSet>();

    struct Item {
        uint32_t node;
        std::wstring path;
    };
    std::mutex m;
    std::condition_variable cv;
    std::vector<Item> stack;
    int busy = 0;
    stack.push_back({0, path});

    auto worker = [&] {
        std::vector<uint64_t> buf(256 * 1024 / sizeof(uint64_t));
        Local loc;
        std::vector<std::pair<uint32_t, std::wstring>> sub;
        unsigned n = 0;
        for (;;) {
            Item it;
            {
                std::unique_lock lk(m);
                cv.wait(lk, [&] { return !stack.empty() || busy == 0 || prog.cancel.load(); });
                if (prog.cancel || stack.empty()) {
                    cv.notify_all();
                    return;
                }
                it = std::move(stack.back());
                stack.pop_back();
                ++busy;
            }
            loc.nodes.clear();
            loc.names.clear();
            sub.clear();
            bool ok = Enumerate(it.path, buf, loc, *ids);
            for (uint32_t k = 0; k < loc.nodes.size(); ++k) {
                const Node& x = loc.nodes[k];
                if (!x.isDir() || (x.flags & NF_LINK)) continue;
                std::wstring p = it.path;
                if (p.back() != L'\\') p += L'\\';
                p.append(loc.names.data() + x.nameOff, x.nameLen);
                sub.emplace_back(k, std::move(p));
            }
            if ((++n & 63) == 1) prog.SetCurrent(it.path);
            prog.items += loc.nodes.size();
            prog.done = prog.items.load();
            {
                std::lock_guard lk(m);
                const uint32_t base = (uint32_t)t->nodes.size();
                const uint32_t nb = (uint32_t)t->names.size();
                t->names.insert(t->names.end(), loc.names.begin(), loc.names.end());
                for (Node x : loc.nodes) {
                    x.parent = it.node;
                    x.nameOff += nb;
                    t->nodes.push_back(x);
                }
                if (!ok) t->nodes[it.node].flags |= NF_DENIED;
                for (auto& s : sub) stack.push_back({base + s.first, std::move(s.second)});
                --busy;
            }
            cv.notify_all();
        }
    };
    std::vector<std::thread> th;
    for (int i = 0; i < threads; ++i) th.emplace_back(worker);
    for (auto& x : th) x.join();
    if (prog.cancel) {
        err = L"Cancelado";
        return nullptr;
    }
    AddTiming(t->timing, L"recorrido", Now() - tStart);
    return t;
}
