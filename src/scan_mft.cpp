// Lectura directa de la MFT de NTFS (necesita administrador).
// Se lee la tabla maestra entera en bloques de 4 MB con varias lecturas en vuelo y se
// analiza en paralelo; luego se monta el árbol con las referencias al padre de cada registro.
#include "model.h"
#include "volume.h"
#include <winioctl.h>
#include <algorithm>
#include <thread>

namespace {

#pragma pack(push, 1)
struct RecHdr {
    uint32_t magic;
    uint16_t usaOff, usaCount;
    uint64_t lsn;
    uint16_t seq, links, attrOff, flags;
    uint32_t used, allocated;
    uint64_t baseRef;
    uint16_t nextId, align;
    uint32_t recNo;
};
struct AttrHdr {
    uint32_t type, len;
    uint8_t nonRes, nameLen;
    uint16_t nameOff, flags, id;
};
struct ResAttr {
    AttrHdr h;
    uint32_t valLen;
    uint16_t valOff;
    uint8_t indexed, pad;
};
struct NonResAttr {
    AttrHdr h;
    uint64_t lowVcn, highVcn;
    uint16_t runOff, compUnit;
    uint32_t pad;
    uint64_t allocSize, dataSize, initSize, compSize;
};
struct FnAttr {
    uint64_t parentRef, ctime, mtime, mftTime, atime, allocSize, dataSize;
    uint32_t attrs, reparse;
    uint8_t nameLen, ns;
    wchar_t name[1];
};
struct SiAttr {
    uint64_t ctime, mtime, mftTime, atime;
    uint32_t attrs;
};
struct AttrListEntry {
    uint32_t type;
    uint16_t len;
    uint8_t nameLen, nameOff;
    uint64_t lowVcn, ref;
    uint16_t id;
};
#pragma pack(pop)

constexpr uint64_t REF_MASK = 0x0000FFFFFFFFFFFFull;
constexpr uint32_t FILE_MAGIC = 0x454C4946;  // "FILE"
constexpr uint32_t kChunkDefault = 4u << 20;

enum : uint8_t { RF_INUSE = 1, RF_DIR = 2, RF_NAME = 4, RF_HIDDEN = 8, RF_SYSTEM = 16, RF_REPARSE = 32 };

struct Rec {  // uno por registro de la MFT
    uint64_t size, alloc, mtime, parentRef;
    uint32_t nameOff, tag;
    uint16_t nameLen, seq;
    uint8_t worker, flags;
    uint16_t pad;
};
struct Extra {  // nombres adicionales (enlaces duros) o que están en registros de extensión
    uint32_t rec, nameOff;
    uint64_t parentRef;
    uint16_t nameLen;
    uint8_t worker, used;
};
struct Contrib {  // tamaños que aparecen en registros de extensión
    uint32_t rec;
    uint64_t size, alloc;
    bool hasSize;
};
struct Worker {
    std::vector<wchar_t> names;
    std::vector<Extra> extras;
    std::vector<Contrib> contribs;
};
struct Extent {
    uint64_t vcn, lcn, len;
};
struct Chunk {
    uint64_t disk;
    uint32_t bytes;
    uint32_t firstRec;
};

bool Fixup(uint8_t* r, uint32_t size) {
    auto* h = (RecHdr*)r;
    if (h->magic != FILE_MAGIC) return false;
    const uint32_t off = h->usaOff, cnt = h->usaCount;
    if (cnt == 0 || off + cnt * 2u > size) return false;
    const uint16_t* usa = (const uint16_t*)(r + off);
    for (uint32_t i = 1; i < cnt; ++i) {
        uint32_t pos = i * 512 - 2;
        if (pos + 2 > size) break;
        uint16_t* w = (uint16_t*)(r + pos);
        if (*w != usa[0]) return false;
        *w = usa[i];
    }
    return true;
}

bool DecodeRuns(const uint8_t* a, uint32_t alen, std::vector<Extent>& out) {
    auto* na = (const NonResAttr*)a;
    uint32_t pos = na->runOff;
    uint64_t vcn = na->lowVcn;
    int64_t lcn = 0;
    while (pos < alen) {
        uint8_t hb = a[pos++];
        if (!hb) break;
        uint32_t ls = hb & 0xF, os = hb >> 4;
        if (!ls || ls > 8 || os > 8 || pos + ls + os > alen) return false;
        uint64_t len = 0;
        for (uint32_t k = 0; k < ls; ++k) len |= (uint64_t)a[pos + k] << (8 * k);
        pos += ls;
        if (os) {
            uint64_t u = 0;
            for (uint32_t k = 0; k < os; ++k) u |= (uint64_t)a[pos + k] << (8 * k);
            int sh = 64 - 8 * (int)os;
            int64_t off = (int64_t)(u << sh) >> sh;
            lcn += off;
            out.push_back({vcn, (uint64_t)lcn, len});
        }
        pos += os;
        vcn += len;
    }
    return true;
}

void ParseRecord(uint8_t* p, uint32_t rs, uint32_t r, Worker& w, uint8_t wid, Rec* recs, uint32_t R) {
    if (!Fixup(p, rs)) return;
    auto* h = (RecHdr*)p;
    if (!(h->flags & 1)) return;
    const uint64_t base = h->baseRef & REF_MASK;
    const bool ext = base != 0;
    if (ext && base >= R) return;
    const uint32_t tgt = ext ? (uint32_t)base : r;
    Rec* x = ext ? nullptr : &recs[r];
    if (x) {
        x->flags |= RF_INUSE;
        if (h->flags & 2) x->flags |= RF_DIR;
        x->seq = h->seq;
    }
    uint64_t cSize = 0, cAlloc = 0;
    bool cHas = false;
    uint32_t off = h->attrOff;
    const uint32_t lim = std::min<uint32_t>(h->used, rs);
    while (off + sizeof(AttrHdr) <= lim) {
        const auto* a = (const AttrHdr*)(p + off);
        if (a->type == 0xFFFFFFFF) break;
        if (a->len < sizeof(AttrHdr) || off + a->len > lim) break;
        const uint8_t* ab = p + off;
        switch (a->type) {
            case 0x10:  // $STANDARD_INFORMATION
                if (!a->nonRes && x) {
                    auto* ra = (const ResAttr*)ab;
                    if (ra->valOff + sizeof(SiAttr) <= a->len) {
                        auto* si = (const SiAttr*)(ab + ra->valOff);
                        x->mtime = si->mtime;
                        if (si->attrs & FILE_ATTRIBUTE_HIDDEN) x->flags |= RF_HIDDEN;
                        if (si->attrs & FILE_ATTRIBUTE_SYSTEM) x->flags |= RF_SYSTEM;
                    }
                }
                break;
            case 0x30: {  // $FILE_NAME
                if (a->nonRes) break;
                auto* ra = (const ResAttr*)ab;
                if (ra->valOff + 0x42u > a->len) break;
                auto* fn = (const FnAttr*)(ab + ra->valOff);
                if (fn->ns == 2) break;  // nombre corto DOS: se ignora
                if (ra->valOff + 0x42u + fn->nameLen * 2u > a->len) break;
                const uint32_t no = (uint32_t)w.names.size();
                w.names.insert(w.names.end(), fn->name, fn->name + fn->nameLen);
                if (x && !(x->flags & RF_NAME)) {
                    x->flags |= RF_NAME;
                    x->nameOff = no;
                    x->nameLen = fn->nameLen;
                    x->worker = wid;
                    x->parentRef = fn->parentRef;
                    if (fn->attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
                        x->flags |= RF_REPARSE;
                        x->tag = fn->reparse;
                    }
                } else {
                    w.extras.push_back({tgt, no, fn->parentRef, fn->nameLen, wid, 0});
                }
                break;
            }
            case 0x80: {  // $DATA
                const bool unnamed = a->nameLen == 0;
                // $BadClus:$Bad es disperso y declara reservado el volumen entero: no ocupa nada
                if (!unnamed && tgt == 8) break;
                if (a->nonRes) {
                    if (a->len < 0x40) break;
                    auto* na = (const NonResAttr*)ab;
                    if (na->lowVcn) break;  // solo el primer fragmento lleva los tamaños
                    uint64_t al = ((a->flags & 0x8001) && a->len >= 0x48) ? na->compSize : na->allocSize;
                    if (unnamed) {
                        cSize = na->dataSize;
                        cHas = true;
                    }
                    cAlloc += al;  // los flujos con nombre (ADS, WofCompressedData…) también ocupan
                } else if (unnamed) {
                    cSize = ((const ResAttr*)ab)->valLen;
                    cHas = true;
                }
                break;
            }
            case 0xA0:  // $INDEX_ALLOCATION: el índice de una carpeta
                if (a->nonRes && a->len >= 0x40) {
                    auto* na = (const NonResAttr*)ab;
                    if (!na->lowVcn) cAlloc += na->allocSize;
                }
                break;
        }
        off += a->len;
    }
    if (x) {
        if (cHas) x->size = cSize;
        x->alloc += cAlloc;
    } else if (cHas || cAlloc) {
        w.contribs.push_back({tgt, cSize, cAlloc, cHas});
    }
}

bool ReadAt(HANDLE h, uint64_t off, void* buf, DWORD len) {
    OVERLAPPED ov{};
    ov.Offset = (DWORD)off;
    ov.OffsetHigh = (DWORD)(off >> 32);
    DWORD br = 0;
    return ReadFile(h, buf, len, &br, &ov) && br == len;
}

struct AlignedBuf {
    uint8_t* p = nullptr;
    explicit AlignedBuf(size_t n) { p = (uint8_t*)VirtualAlloc(nullptr, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }
    ~AlignedBuf() { if (p) VirtualFree(p, 0, MEM_RELEASE); }
};

// Saca los extents de la propia MFT de su registro 0 (y de sus registros de extensión, si los hay).
bool MftExtents(HANDLE hv, const NTFS_VOLUME_DATA_BUFFER& vd, std::vector<Extent>& ext, std::wstring& err) {
    const uint32_t cl = vd.BytesPerCluster, rs = vd.BytesPerFileRecordSegment;
    const uint32_t blk = std::max(cl, rs);
    AlignedBuf b(blk);
    if (!b.p || !ReadAt(hv, (uint64_t)vd.MftStartLcn.QuadPart * cl, b.p, blk) || !Fixup(b.p, rs)) {
        err = L"No se puede leer el registro 0 de la MFT";
        return false;
    }
    std::vector<uint64_t> more;
    auto scanAttrs = [&](uint8_t* p, bool first) {
        auto* h = (RecHdr*)p;
        uint32_t off = h->attrOff, lim = std::min<uint32_t>(h->used, rs);
        while (off + sizeof(AttrHdr) <= lim) {
            auto* a = (AttrHdr*)(p + off);
            if (a->type == 0xFFFFFFFF || a->len < sizeof(AttrHdr) || off + a->len > lim) break;
            if (a->type == 0x80 && a->nameLen == 0 && a->nonRes) DecodeRuns(p + off, a->len, ext);
            if (first && a->type == 0x20 && !a->nonRes) {  // $ATTRIBUTE_LIST
                auto* ra = (ResAttr*)(p + off);
                uint32_t pos = ra->valOff, end = std::min<uint32_t>(ra->valOff + ra->valLen, a->len);
                while (pos + sizeof(AttrListEntry) <= end) {
                    auto* e = (AttrListEntry*)(p + off + pos);
                    if (e->len == 0) break;
                    uint64_t rr = e->ref & REF_MASK;
                    if (e->type == 0x80 && e->nameLen == 0 && e->lowVcn > 0 && rr != 0) more.push_back(rr);
                    pos += e->len;
                }
            }
            off += a->len;
        }
    };
    scanAttrs(b.p, true);
    for (uint64_t rr : more) {
        uint64_t byteOff = rr * rs, vcn = byteOff / cl;
        for (const Extent& e : ext) {
            if (vcn < e.vcn || vcn >= e.vcn + e.len) continue;
            uint64_t disk = (e.lcn + (vcn - e.vcn)) * cl;
            AlignedBuf rb(blk);
            if (rb.p && ReadAt(hv, disk, rb.p, blk)) {
                uint8_t* rp = rb.p + (byteOff % cl);
                if (Fixup(rp, rs)) scanAttrs(rp, false);
            }
            break;
        }
    }
    std::sort(ext.begin(), ext.end(), [](const Extent& a, const Extent& c) { return a.vcn < c.vcn; });
    if (ext.empty()) {
        err = L"La MFT no tiene extents legibles";
        return false;
    }
    return true;
}

}  // namespace

int gMftThreads = 0;
uint32_t gMftChunkKB = 0;

std::unique_ptr<Tree> ScanMft(const std::wstring& volRoot, ScanProgress& prog, std::wstring& err) {
    const double tStart = Now();
    const uint32_t CHUNK = gMftChunkKB ? std::clamp(gMftChunkKB, 64u, 65536u) * 1024u : kChunkDefault;
    const std::wstring dev = L"\\\\.\\" + volRoot.substr(0, 2);
    HANDLE hv = CreateFileW(dev.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                            nullptr);
    if (hv == INVALID_HANDLE_VALUE) {
        err = L"No se puede abrir la unidad para leer la MFT (hace falta administrador)";
        return nullptr;
    }
    const double tOpen1 = Now();
    NTFS_VOLUME_DATA_BUFFER vd{};
    DWORD br = 0;
    if (!DeviceIoControl(hv, FSCTL_GET_NTFS_VOLUME_DATA, nullptr, 0, &vd, sizeof(vd), &br, nullptr)) {
        CloseHandle(hv);
        err = L"La unidad no es NTFS";
        return nullptr;
    }
    const double tVd = Now();
    std::vector<Extent> ext;
    bool okExt = MftExtents(hv, vd, ext, err);
    const double tExt = Now();
    CloseHandle(hv);
    const double tClose1 = Now();
    if (!okExt) return nullptr;

    const uint32_t cl = vd.BytesPerCluster, rs = vd.BytesPerFileRecordSegment;
    const uint32_t R = (uint32_t)std::min<uint64_t>((uint64_t)vd.MftValidDataLength.QuadPart / rs, 0xFFFFFFF0u);

    // Bloques de lectura
    std::vector<Chunk> chunks;
    uint64_t totalBytes = 0;
    for (const Extent& e : ext) {
        const uint64_t bytes = e.len * cl;
        for (uint64_t o = 0; o < bytes; o += CHUNK) {
            const uint64_t fr = (e.vcn * cl + o) / rs;
            if (fr >= R) break;
            uint64_t n = std::min<uint64_t>(CHUNK, bytes - o);
            uint64_t need = ((R - fr) * rs + cl - 1) / cl * cl;
            n = std::min(n, need);
            chunks.push_back({e.lcn * cl + o, (uint32_t)n, (uint32_t)fr});
            totalBytes += n;
        }
    }
    prog.total = totalBytes;
    prog.done = 0;

    HANDLE ho = CreateFileW(dev.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OVERLAPPED | FILE_FLAG_NO_BUFFERING, nullptr);
    if (ho == INVALID_HANDLE_VALUE) {
        err = L"No se puede abrir la unidad para leer la MFT";
        return nullptr;
    }
    const double tOpen2 = Now();
    const double tAlloc0 = Now();
    std::vector<Rec> recs(R);
    const double tAlloc = Now() - tAlloc0;
    const int nW = gMftThreads > 0 ? std::clamp(gMftThreads, 1, 64) : (int)std::clamp(std::thread::hardware_concurrency(), 2u, 12u);
    std::vector<Worker> W(nW);
    std::atomic<size_t> next{0};
    std::atomic<bool> failed{false};
    std::atomic<uint64_t> ioUs{0}, parseUs{0};
    auto work = [&](int wid) {
        AlignedBuf buf(CHUNK);
        HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        Worker& w = W[wid];
        w.names.reserve(1 << 22);
        double io = 0, parse = 0;
        for (;;) {
            size_t i = next++;
            if (i >= chunks.size() || prog.cancel || failed) break;
            const Chunk& c = chunks[i];
            OVERLAPPED ov{};
            ov.Offset = (DWORD)c.disk;
            ov.OffsetHigh = (DWORD)(c.disk >> 32);
            ov.hEvent = ev;
            DWORD got = 0;
            const double a = Now();
            BOOL ok = ReadFile(ho, buf.p, c.bytes, nullptr, &ov);
            if (ok || GetLastError() == ERROR_IO_PENDING) ok = GetOverlappedResult(ho, &ov, &got, TRUE);
            const double b = Now();
            io += b - a;
            if (!ok) {
                failed = true;
                break;
            }
            const uint32_t nrec = got / rs;
            for (uint32_t k = 0; k < nrec; ++k) {
                const uint32_t r = c.firstRec + k;
                if (r >= R) break;
                ParseRecord(buf.p + (size_t)k * rs, rs, r, w, (uint8_t)wid, recs.data(), R);
            }
            parse += Now() - b;
            prog.done += c.bytes;
            prog.items += nrec;
        }
        ioUs += (uint64_t)(io * 1e6);
        parseUs += (uint64_t)(parse * 1e6);
        CloseHandle(ev);
    };
    const double tIo0 = Now();
    std::vector<std::thread> th;
    for (int i = 0; i < nW; ++i) th.emplace_back(work, i);
    for (auto& x : th) x.join();
    const double tIo = Now() - tIo0;
    const double tClose2a = Now();
    CloseHandle(ho);
    const double tClose2 = Now() - tClose2a;
    if (prog.cancel) {
        err = L"Cancelado";
        return nullptr;
    }
    if (failed) {
        err = L"Error de lectura en la MFT";
        return nullptr;
    }
    const double tRead = Now();
    prog.phase = 1;

    // Juntar lo que había en registros de extensión
    for (Worker& w : W)
        for (const Contrib& c : w.contribs) {
            Rec& x = recs[c.rec];
            if (c.hasSize) x.size = c.size;
            x.alloc += c.alloc;
        }
    for (Worker& w : W)
        for (Extra& e : w.extras) {
            Rec& x = recs[e.rec];
            if ((x.flags & RF_INUSE) && !(x.flags & RF_NAME)) {
                x.flags |= RF_NAME;
                x.nameOff = e.nameOff;
                x.nameLen = e.nameLen;
                x.worker = e.worker;
                x.parentRef = e.parentRef;
                e.used = 1;
            }
        }

    // Montar el árbol
    auto t = std::make_unique<Tree>();
    t->rootPath = volRoot;
    t->method = L"MFT";
    size_t nameTotal = 0;
    for (auto& w : W) nameTotal += w.names.size();
    t->names.reserve(nameTotal + 64);
    t->nodes.reserve((size_t)prog.items.load() + 16);
    t->Add(NONE, volRoot, NF_DIR);
    if (R > 5) {
        t->nodes[0].alloc = recs[5].alloc;
        t->nodes[0].mtime = recs[5].mtime;
    }
    std::vector<uint32_t> nodeOf(R, NONE);
    std::vector<uint64_t> pref{0};
    if (R > 5) nodeOf[5] = 0;
    auto flagsOf = [&](const Rec& x, uint32_t r, std::wstring_view name) {
        uint16_t fl = 0;
        if (x.flags & RF_DIR) fl |= NF_DIR;
        if (x.flags & RF_HIDDEN) fl |= NF_HIDDEN;
        if (x.flags & RF_SYSTEM) fl |= NF_SYSTEM;
        if ((x.flags & RF_DIR) && (x.flags & RF_REPARSE) && IsReparseTagNameSurrogate(x.tag)) fl |= NF_LINK;
        if (r < 16 || (r < 64 && !name.empty() && name[0] == L'$')) fl |= NF_META | NF_HIDDEN;
        return fl;
    };
    for (uint32_t r = 0; r < R; ++r) {
        if (r == 5) continue;
        const Rec& x = recs[r];
        if (!(x.flags & RF_INUSE) || !(x.flags & RF_NAME)) continue;
        std::wstring_view name(W[x.worker].names.data() + x.nameOff, x.nameLen);
        uint32_t i = t->Add(NONE, name, flagsOf(x, r, name));
        Node& n = t->nodes[i];
        n.size = (x.flags & RF_DIR) ? 0 : x.size;
        n.alloc = x.alloc;
        n.mtime = x.mtime;
        nodeOf[r] = i;
        pref.push_back(x.parentRef);
    }
    for (Worker& w : W)
        for (const Extra& e : w.extras) {
            if (e.used || nodeOf[e.rec] == NONE) continue;
            const Rec& x = recs[e.rec];
            std::wstring_view name(W[e.worker].names.data() + e.nameOff, e.nameLen);
            uint32_t i = t->Add(NONE, name, (uint16_t)(flagsOf(x, e.rec, name) | NF_HARDLINK));
            t->nodes[i].mtime = x.mtime;  // tamaño 0: ya cuenta en su primer nombre
            pref.push_back(e.parentRef);
        }

    const double tAdd = Now();
    // Padres
    uint32_t orphans = NONE;
    auto getOrphans = [&] {
        if (orphans == NONE) {
            orphans = t->Add(0, L"<huérfanos>", NF_DIR | NF_ORPHANS);
            pref.push_back(0);
        }
        return orphans;
    };
    const uint32_t N0 = (uint32_t)t->nodes.size();
    for (uint32_t i = 1; i < N0; ++i) {
        const uint64_t pr = pref[i] & REF_MASK;
        const uint16_t ps = (uint16_t)(pref[i] >> 48);
        uint32_t p = pr < R ? nodeOf[pr] : NONE;
        if (p != NONE && p != i && (t->nodes[p].flags & NF_DIR) && (ps == 0 || recs[pr].seq == ps))
            t->nodes[i].parent = p;
        else
            t->nodes[i].parent = getOrphans();
    }
    const double tPar = Now();
    // Ciclos (registros corruptos): se cortan y van a huérfanos
    std::vector<uint8_t> st(t->nodes.size(), 0);
    st[0] = 2;
    if (orphans != NONE) st[orphans] = 2;
    std::vector<uint32_t> path;
    for (uint32_t i = 1; i < st.size(); ++i) {
        if (st[i]) continue;
        path.clear();
        uint32_t j = i;
        while (j != NONE && j < st.size() && st[j] == 0) {
            st[j] = 1;
            path.push_back(j);
            j = t->nodes[j].parent;
        }
        if (j == NONE || j >= st.size() || st[j] == 1) {
            t->nodes[path.back()].parent = getOrphans();
            if (st.size() < t->nodes.size()) st.resize(t->nodes.size(), 2);
        }
        for (uint32_t q : path) st[q] = 2;
    }
    AddTiming(t->timing, L"lectura", tRead - tStart);
    const double tEnd = Now();
    AddTiming(t->timing, L"árbol", tEnd - tRead);
    {
        wchar_t d[512];
        swprintf_s(d, L" [%zu fragmentos, %zu bloques; abrir %.2f s, datos NTFS %.2f s, fragmentos %.2f s, cerrar %.2f s, bloques y abrir %.2f s, cerrar lectura %.2f s; %d hilos, bloques de %u KB: reserva %.2f s, hilos %.2f s, E/S %.2f s y análisis %.2f s sumando hilos; nombres %.2f s, padres %.2f s, ciclos %.2f s]",
                   ext.size(), chunks.size(), tOpen1 - tStart, tVd - tOpen1, tExt - tVd, tClose1 - tExt, tOpen2 - tClose1, tClose2, nW, CHUNK / 1024, tAlloc, tIo, ioUs / 1e6, parseUs / 1e6, tAdd - tRead, tPar - tAdd, tEnd - tPar);
        t->timing += d;
    }
    return t;
}
