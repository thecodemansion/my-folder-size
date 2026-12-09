#include "model.h"
#include <algorithm>
#include <execution>

namespace {
struct CatInfo { const wchar_t* name; COLORREF color; const wchar_t* exts; };
const CatInfo kCats[] = {
    {L"Discos virtuales", RGB(0x3a, 0x7b, 0xd5), L"vhdx vhd vmdk img qcow2 vdi avhdx"},
    {L"Sistema", RGB(0x56, 0x65, 0x7a), L"sys etl edb mui cat manifest dmp ini evtx regtrans-ms blf"},
    {L"Programas y DLL", RGB(0x2e, 0x9d, 0x5b), L"exe dll so msi msp ocx node pyd msix appx appxbundle msixbundle drv efi"},
    {L"Juegos", RGB(0xe8, 0x74, 0x2a), L"pak ucas utoc assets archive bk2 bnk bundle unity3d vpk resource wad"},
    {L"Vídeo", RGB(0xd6, 0x3a, 0x6a), L"mp4 mkv mov avi webm wmv m4v ts flv"},
    {L"Imágenes", RGB(0xe3, 0xac, 0x00), L"jpg jpeg png psd exr webp heic gif bmp tif tiff raw dng cr2 nef svg ico tga"},
    {L"Audio", RGB(0x8b, 0x5c, 0xd6), L"mp3 wav ogg flac m4a aac wma opus"},
    {L"Comprimidos e ISO", RGB(0xa5, 0x63, 0x3a), L"zip 7z rar gz tgz xz bz2 zst cab iso bak nupkg tar wim esd apk aab xapk dmg"},
    {L"Código y paquetes", RGB(0x13, 0x9e, 0xb3), L"js mjs cjs ts tsx jsx cs cpp c h hpp json map class meta jar pack idx py pyc rs go java kt php rb lua pdb obj lib ilk ipch pch css scss less cmake ps1 psm1 bat cmd sh yml yaml toml xaml sln csproj vcxproj props targets gradle a o wasm swift dart"},
    {L"Documentos", RGB(0x4a, 0x5f, 0xd0), L"pdf docx doc xlsx xls pptx ppt txt md odt ods csv rtf epub html htm xhtml xml chm rst tex pst ost"},
    {L"Caché y temporales", RGB(0xa3, 0xae, 0xbb), L"tmp temp bin db ldb log dat cache sqlite db-wal db-shm old"},
    {L"Otros", RGB(0xb5, 0xa3, 0x7a), L""},
};

const std::unordered_map<std::wstring, Cat>& CatMap() {
    static const std::unordered_map<std::wstring, Cat> m = [] {
        std::unordered_map<std::wstring, Cat> r;
        for (int c = 0; c < (int)Cat::Count; ++c) {
            std::wstring_view s = kCats[c].exts;
            while (!s.empty()) {
                size_t sp = s.find(L' ');
                std::wstring_view w = s.substr(0, sp);
                if (!w.empty()) r.emplace(std::wstring(w), (Cat)c);
                if (sp == std::wstring_view::npos) break;
                s.remove_prefix(sp + 1);
            }
        }
        return r;
    }();
    return m;
}
}  // namespace

const wchar_t* CatName(Cat c) { return kCats[(int)c].name; }
COLORREF CatColor(Cat c) { return kCats[(int)c].color; }
Cat CatOfExt(std::wstring_view e) {
    if (e.empty()) return Cat::Cache;
    auto& m = CatMap();
    auto it = m.find(std::wstring(e));
    return it == m.end() ? Cat::Other : it->second;
}

Tree::Tree() {
    extNames.push_back(L"");
    extCats.push_back(Cat::Cache);
    extIndex.emplace(L"", (uint16_t)0);
}

uint32_t Tree::Add(uint32_t parent, std::wstring_view name, uint16_t flags) {
    Node n;
    n.parent = parent;
    n.flags = flags;
    n.nameOff = (uint32_t)names.size();
    n.nameLen = (uint16_t)std::min<size_t>(name.size(), 32767);
    names.insert(names.end(), name.begin(), name.begin() + n.nameLen);
    nodes.push_back(n);
    return (uint32_t)nodes.size() - 1;
}

std::wstring Tree::Path(uint32_t i) const {
    if (i == 0) return rootPath;
    uint32_t chain[512];
    int n = 0;
    for (uint32_t q = i; q != 0 && q != NONE && n < 512; q = nodes[q].parent) chain[n++] = q;
    std::wstring p = rootPath;
    for (int k = n - 1; k >= 0; --k) {
        if (!p.empty() && p.back() != L'\\') p += L'\\';
        p.append(Name(chain[k]));
    }
    return p;
}

uint16_t Tree::InternExtName(const std::wstring& e) {
    auto it = extIndex.find(e);
    if (it != extIndex.end()) return it->second;
    if (extNames.size() >= 65535) return 0;
    uint16_t id = (uint16_t)extNames.size();
    extNames.push_back(e);
    extCats.push_back(CatOfExt(e));
    extIndex.emplace(e, id);
    return id;
}

uint16_t Tree::InternExt(std::wstring_view n) {
    size_t dot = n.rfind(L'.');
    if (dot == std::wstring_view::npos || dot == 0 || dot + 1 >= n.size() || n.size() - dot - 1 > 16) return 0;
    std::wstring e(n.substr(dot + 1));
    CharLowerBuffW(e.data(), (DWORD)e.size());
    return InternExtName(e);
}

Cat Tree::CatOf(uint32_t i) const {
    const Node& n = nodes[i];
    if (n.flags & NF_META) return Cat::Sys;
    if (n.flags & (NF_UNACC | NF_DIR)) return Cat::Other;
    return extCats[n.ext];
}

bool Tree::IsUnder(uint32_t i, uint32_t anc) const {
    for (uint32_t q = i; q != NONE; q = nodes[q].parent)
        if (q == anc) return true;
    return false;
}

void AddTiming(std::wstring& timing, const wchar_t* name, double secs) {
    wchar_t buf[64];
    swprintf_s(buf, L"%s%s %.2f s", timing.empty() ? L"" : L" · ", name, secs);
    for (wchar_t* p = buf; *p; ++p)
        if (*p == L'.') *p = L',';  // coma decimal
    timing += buf;
}

void Tree::Finalize() {
    double t0 = Now();
    if (isVolume && unacc == NONE) unacc = Add(0, L"Espacio no contabilizado", NF_UNACC);
    const uint32_t N = (uint32_t)nodes.size();

    // Extensiones y contadores propios
    for (uint32_t i = 1; i < N; ++i) {
        Node& n = nodes[i];
        n.files = n.dirs = 0;
        if (!n.isDir() && !(n.flags & NF_UNACC)) n.ext = InternExt(Name(i));
    }
    nodes[0].files = nodes[0].dirs = 0;
    double t1 = Now();
    AddTiming(timing, L"extensiones", t1 - t0);

    // Hijos contiguos
    std::vector<uint32_t> cnt(N, 0);
    for (uint32_t i = 1; i < N; ++i)
        if (!(nodes[i].flags & NF_DELETED) && nodes[i].parent < N) cnt[nodes[i].parent]++;
    uint32_t total = 0;
    for (uint32_t i = 0; i < N; ++i) {
        nodes[i].first = total;
        nodes[i].count = 0;
        total += cnt[i];
    }
    kids.assign(total, 0);
    for (uint32_t i = 1; i < N; ++i) {
        if (nodes[i].flags & NF_DELETED) continue;
        uint32_t p = nodes[i].parent;
        if (p >= N) continue;
        kids[nodes[p].first + nodes[p].count++] = i;
    }

    // Orden en profundidad desde la raíz y suma de abajo arriba
    std::vector<uint32_t> order;
    order.reserve(N);
    std::vector<uint32_t> st{0};
    while (!st.empty()) {
        uint32_t i = st.back();
        st.pop_back();
        order.push_back(i);
        const Node& n = nodes[i];
        for (uint32_t k = 0; k < n.count; ++k) st.push_back(kids[n.first + k]);
    }
    for (size_t k = order.size(); k-- > 1;) {
        const Node& n = nodes[order[k]];
        Node& p = nodes[n.parent];
        p.size += n.size;
        p.alloc += n.alloc;
        if (n.isDir()) {
            p.files += n.files;
            p.dirs += n.dirs + 1;
        } else if (!(n.flags & NF_UNACC)) {
            p.files += 1;
        }
        if (n.mtime > p.mtime) p.mtime = n.mtime;
    }
    for (uint32_t i = 1; i < N; ++i)
        if (!nodes[i].isDir() && !(nodes[i].flags & NF_UNACC)) nodes[i].files = 1;

    double t2 = Now();
    AddTiming(timing, L"sumas", t2 - t1);
    UpdateUnaccounted();
    for (uint32_t c : Children(0)) {
        std::wstring_view nm = Name(c);
        if (nodes[c].isDir() && nm.size() == 12 && _wcsnicmp(nm.data(), L"$Recycle.Bin", 12) == 0) bin = c;
    }
    SortAll(SortKey::Size, false);
    AddTiming(timing, L"orden", Now() - t2);
}

void Tree::UpdateUnaccounted() {
    if (unacc == NONE) return;
    Node& u = nodes[unacc];
    Node& r = nodes[0];
    r.size -= std::min(r.size, u.size);
    r.alloc -= std::min(r.alloc, u.alloc);
    uint64_t v = volUsed > r.alloc ? volUsed - r.alloc : 0;
    u.size = u.alloc = v;
    r.size += v;
    r.alloc += v;
}

void Tree::SortKids(uint32_t dir, SortKey k, bool asc) {
    Node& d = nodes[dir];
    if (d.count < 2) return;
    uint32_t* b = kids.data() + d.first;
    uint32_t* e = b + d.count;
    if (k == SortKey::Name) {
        std::sort(b, e, [&](uint32_t x, uint32_t y) {
            std::wstring_view a = Name(x), c = Name(y);
            int r = CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE | SORT_DIGITSASNUMBERS,
                                    a.data(), (int)a.size(), c.data(), (int)c.size(), nullptr, nullptr, 0);
            if (r == CSTR_EQUAL) return x < y;
            return asc ? r == CSTR_LESS_THAN : r == CSTR_GREATER_THAN;
        });
        return;
    }
    auto key = [&](uint32_t i) -> uint64_t {
        const Node& n = nodes[i];
        switch (k) {
            case SortKey::Alloc: return n.alloc;
            case SortKey::Files: return n.files;
            case SortKey::Dirs: return n.dirs;
            case SortKey::MTime: return n.mtime;
            default: return n.size;
        }
    };
    std::sort(b, e, [&](uint32_t x, uint32_t y) {
        uint64_t a = key(x), c = key(y);
        if (a != c) return asc ? a < c : a > c;
        if (nodes[x].size != nodes[y].size) return nodes[x].size > nodes[y].size;
        return x < y;
    });
}

void Tree::SortAll(SortKey k, bool asc) {
    std::vector<uint32_t> dirs;
    for (uint32_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].count > 1 && !(nodes[i].flags & NF_DELETED)) dirs.push_back(i);
    std::for_each(std::execution::par, dirs.begin(), dirs.end(), [&](uint32_t d) { SortKids(d, k, asc); });
}

void Tree::MarkDeleted(uint32_t i) {
    std::vector<uint32_t> st{i};
    while (!st.empty()) {
        uint32_t q = st.back();
        st.pop_back();
        Node& n = nodes[q];
        n.flags = (uint16_t)((n.flags | NF_DELETED) & ~NF_OPEN);
        for (uint32_t k = 0; k < n.count; ++k) st.push_back(kids[n.first + k]);
    }
}

void Tree::Remove(uint32_t i) {
    if (i == 0 || i >= nodes.size()) return;
    const Node n = nodes[i];
    const uint32_t p = n.parent;
    if (p == NONE || (n.flags & NF_DELETED)) return;
    const uint32_t f = n.isDir() ? n.files : ((n.flags & NF_UNACC) ? 0 : 1);
    const uint32_t d = n.isDir() ? n.dirs + 1 : 0;
    for (uint32_t q = p; q != NONE; q = nodes[q].parent) {
        Node& a = nodes[q];
        a.size -= std::min(a.size, n.size);
        a.alloc -= std::min(a.alloc, n.alloc);
        a.files -= std::min(a.files, f);
        a.dirs -= std::min(a.dirs, d);
    }
    Node& pn = nodes[p];
    uint32_t* b = kids.data() + pn.first;
    uint32_t* e = b + pn.count;
    uint32_t* it = std::find(b, e, i);
    if (it != e) {
        std::move(it + 1, e, it);
        pn.count--;
    }
    MarkDeleted(i);
    if (i == bin) bin = NONE;
    if (i == unacc) unacc = NONE;
}

void Tree::Graft(uint32_t dir, Tree&& sub) {
    const Node old = nodes[dir];
    for (uint32_t k = 0; k < old.count; ++k) MarkDeleted(kids[old.first + k]);

    const uint32_t off = (uint32_t)nodes.size() - 1;  // índice k del subárbol (k >= 1) -> off + k
    const uint32_t nameBase = (uint32_t)names.size();
    names.insert(names.end(), sub.names.begin(), sub.names.end());
    const uint32_t kidBase = (uint32_t)kids.size();
    kids.reserve(kids.size() + sub.kids.size());
    for (uint32_t k : sub.kids) kids.push_back(k + off);
    std::vector<uint16_t> remap(sub.extNames.size());
    for (size_t e = 0; e < remap.size(); ++e) remap[e] = InternExtName(sub.extNames[e]);

    nodes.reserve(nodes.size() + sub.nodes.size());
    for (size_t k = 1; k < sub.nodes.size(); ++k) {
        Node n = sub.nodes[k];
        n.parent = n.parent == 0 ? dir : n.parent + off;
        n.nameOff += nameBase;
        if (n.count) n.first += kidBase;
        n.ext = remap[n.ext];
        n.flags &= (uint16_t)~NF_OPEN;
        nodes.push_back(n);
    }
    const Node& r = sub.nodes[0];
    Node& d = nodes[dir];
    d.first = kidBase + r.first;
    d.count = r.count;
    const int64_t ds = (int64_t)r.size - (int64_t)old.size;
    const int64_t da = (int64_t)r.alloc - (int64_t)old.alloc;
    const int64_t df = (int64_t)r.files - (int64_t)old.files;
    const int64_t dd = (int64_t)r.dirs - (int64_t)old.dirs;
    d.size = r.size;
    d.alloc = r.alloc;
    d.files = r.files;
    d.dirs = r.dirs;
    d.mtime = std::max(r.mtime, old.mtime);
    d.flags = (uint16_t)((d.flags & ~NF_DENIED) | (r.flags & NF_DENIED));
    for (uint32_t q = d.parent; q != NONE; q = nodes[q].parent) {
        Node& a = nodes[q];
        a.size = (uint64_t)((int64_t)a.size + ds);
        a.alloc = (uint64_t)((int64_t)a.alloc + da);
        a.files = (uint32_t)((int64_t)a.files + df);
        a.dirs = (uint32_t)((int64_t)a.dirs + dd);
    }
}

std::vector<uint32_t> Tree::TopFiles(size_t n, int ext) const {
    auto greater = [&](uint32_t a, uint32_t b) { return nodes[a].size > nodes[b].size; };
    std::vector<uint32_t> h;
    h.reserve(n + 1);
    for (uint32_t i = 1; i < nodes.size(); ++i) {
        const Node& x = nodes[i];
        if (x.flags & (NF_DIR | NF_DELETED | NF_UNACC | NF_HARDLINK)) continue;
        if (ext >= 0 && x.ext != ext) continue;
        if (h.size() < n) {
            h.push_back(i);
            std::push_heap(h.begin(), h.end(), greater);
        } else if (n && x.size > nodes[h.front()].size) {
            std::pop_heap(h.begin(), h.end(), greater);
            h.back() = i;
            std::push_heap(h.begin(), h.end(), greater);
        }
    }
    std::sort(h.begin(), h.end(), greater);
    return h;
}

std::vector<ExtStat> Tree::ExtStats() const {
    std::vector<ExtStat> v(extNames.size());
    for (size_t e = 0; e < v.size(); ++e) v[e] = {(uint16_t)e, 0, 0, 0};
    for (uint32_t i = 1; i < nodes.size(); ++i) {
        const Node& x = nodes[i];
        if (x.flags & (NF_DIR | NF_DELETED | NF_UNACC)) continue;
        ExtStat& s = v[(x.flags & NF_META) ? 0 : x.ext];
        s.size += x.size;
        s.alloc += x.alloc;
        s.files++;
    }
    std::erase_if(v, [](const ExtStat& s) { return s.files == 0; });
    std::sort(v.begin(), v.end(), [](const ExtStat& a, const ExtStat& b) { return a.size > b.size; });
    return v;
}
