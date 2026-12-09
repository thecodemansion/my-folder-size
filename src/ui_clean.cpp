// Ventana «Liberar espacio en C:»: las categorías del limpiador en una lista pintada a mano (filas de alto
// variable), medidas en segundo plano, con confirmación antes de borrar y la limpieza en un hilo aparte.
#include "clean.h"
#include "ui.h"
#include "update.h"
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <thread>

namespace {

const wchar_t* kWndClass = L"MyFolderSizeClean";
const wchar_t* kListClass = L"MyFolderSizeCleanList";
constexpr UINT WM_CL_MEASURED = WM_APP + 20;  // lParam = Result*
constexpr UINT WM_CL_INFOS = WM_APP + 21;     // lParam = Infos*
constexpr UINT WM_CL_STEP = WM_APP + 22;      // wParam = generación, lParam = categoría que empieza
constexpr UINT WM_CL_ITEMDONE = WM_APP + 23;  // lParam = Result*
constexpr UINT WM_CL_FINISHED = WM_APP + 24;  // wParam = generación
constexpr UINT_PTR kTimerRun = 1;
enum { IDC_GO = 300, IDC_CLOSE, IDC_STOP, IDC_ELEV };
constexpr uint64_t kMB = 1ull << 20;
constexpr uint64_t kInfoMin = 256ull << 20;  // lo que se enseña aparte, a partir de este tamaño
constexpr COLORREF kWhite = RGB(255, 255, 255);
constexpr COLORREF kOffInk = RGB(0x8f, 0x8f, 0x8f);
constexpr COLORREF kOffSub = RGB(0xa3, 0xa3, 0xa3);
constexpr COLORREF kYellowBg = RGB(0xff, 0xf4, 0xce);
constexpr COLORREF kYellowFg = RGB(0x7a, 0x4b, 0x00);
constexpr COLORREF kGreen = RGB(0x0e, 0x6b, 0x0e);
constexpr COLORREF kRed = RGB(0xc4, 0x2b, 0x1c);

enum class St { Analyzing, Ready, Running, Done };
enum class Step : uint8_t { None, Wait, Run, Done, Stop };

struct Cat {
    CleanItem it;
    bool on = false, touched = false, open = false;
    Step step = Step::None;
};
struct Info {
    std::wstring name, desc, path;
    uint64_t bytes = 0, files = 0;
    bool isDir = false;
    uint32_t node = NONE;
};
struct Result {
    uint64_t gen;
    int idx;
    CleanItem it;
};
struct Infos {
    uint64_t gen;
    std::vector<CleanInfo> v;
};
struct Shared {
    CleanProgress prog;
    std::atomic<bool> stop{false};
};
struct RowL {
    enum K : uint8_t { Group, Item, Rule, Src, InfoRow } k;
    int idx = 0, sub = 0;  // grupo, categoría o info; y el origen dentro de la categoría
    int y = 0, h = 0;      // en coordenadas del contenido
};
struct Cols {
    int tw, ic, name, files, size, notes;
};

struct State {
    HWND wnd{}, list{}, tip{}, btnGo{}, btnClose{}, btnStop{}, btnElev{};
    HFONT fontH2{};
    HICON shield{}, iconBig{}, iconSmall{};
    HBRUSH winBrush{}, admBrush{};
    St st = St::Analyzing;
    uint64_t gen = 0;
    std::vector<Cat> cats;
    std::vector<Info> infos, treeInfos;
    std::vector<RowL> rows;
    int contentH = 0, scroll = 0, focus = 0, hot = -1, subH = 0;
    RECT rcHead{}, rcAdm{}, rcFoot{};
    RECT rcLinks[2][2]{};      // «Marcar todo» y «Ninguno» de cada grupo (contenido)
    std::vector<RECT> rcShow;  // «Mostrar en el árbol» de cada info (contenido)
    std::shared_ptr<Shared> run;
    int runCur = -1;
    std::vector<int> runList;
    uint64_t free0 = 0, freed = 0, skipped = 0, skippedBytes = 0;
    bool stopped = false;
    int errors = 0;
    VolInfo vol;
    int iconBin = -1, iconSys = -1, iconVhd = -1, iconDrive = -1;
    std::wstring drive, tipText;
};
State cw;

// ---------- estado de cada categoría ----------

bool Blocked(const Cat& c) { return c.it.admin && !g.elevated; }
bool Unknown(const Cat& c) { return c.it.measured && c.it.denied; }
bool Empty(const Cat& c) {
    if (!c.it.measured || c.it.denied || c.it.sizeLater) return false;
    if (c.it.kind == CleanKind::RecycleBin || c.it.kind == CleanKind::Hibernation) return c.it.files == 0;
    return c.it.bytes < kMB;
}
bool Can(const Cat& c) { return c.it.measured && !Blocked(c) && !Unknown(c) && !Empty(c); }
bool Busy() { return cw.st == St::Running || cw.st == St::Done; }

uint64_t Marked(uint64_t* files = nullptr, int* count = nullptr) {
    uint64_t m = 0, f = 0;
    int n = 0;
    for (const Cat& c : cw.cats)
        if (c.on && Can(c) && c.step != Step::Done) {
            if (!c.it.sizeLater) m += c.it.bytes;
            f += c.it.files;
            ++n;
        }
    if (files) *files = f;
    if (count) *count = n;
    return m;
}

std::wstring RuleText(const Cat& c) {
    std::wstring r = c.it.rule;
    const size_t at = r.find(L"{keep}");
    if (at != std::wstring::npos) r.replace(at, 6, c.it.keep ? L" (" + FmtSize(c.it.keep) + L")" : L"");
    return r;
}

// ---------- árbol ----------

bool SameName(std::wstring_view a, const wchar_t* b) {
    const size_t n = wcslen(b);
    return a.size() == n && _wcsnicmp(a.data(), b, n) == 0;
}

uint32_t FindNode(const std::wstring& path0) {
    if (!g.tree) return NONE;
    const Tree& t = *g.tree;
    std::wstring path = path0, root = t.rootPath;
    while (path.size() > 3 && path.back() == L'\\') path.pop_back();
    while (root.size() > 3 && root.back() == L'\\') root.pop_back();
    if (_wcsicmp(path.c_str(), root.c_str()) == 0) return 0;
    if (root.back() != L'\\') root += L'\\';
    if (path.size() <= root.size() || _wcsnicmp(path.c_str(), root.c_str(), root.size()) != 0) return NONE;
    uint32_t n = 0;
    size_t pos = root.size();
    while (pos < path.size()) {
        size_t e = path.find(L'\\', pos);
        if (e == std::wstring::npos) e = path.size();
        const std::wstring_view part(path.data() + pos, e - pos);
        uint32_t next = NONE;
        for (uint32_t ch : t.Children(n)) {
            const std::wstring_view nm = t.Name(ch);
            if (nm.size() == part.size() && _wcsnicmp(nm.data(), part.data(), part.size()) == 0 && !(t.nodes[ch].flags & NF_DELETED)) {
                next = ch;
                break;
            }
        }
        if (next == NONE) return NONE;
        n = next;
        pos = e + 1;
    }
    return n;
}

std::wstring WinDirPath() {
    wchar_t b[MAX_PATH];
    const UINT n = GetSystemWindowsDirectoryW(b, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(b, n) : L"C:\\Windows";
}

// Lo grande que se ve en el árbol y no borra el limpiador: Library de Unity, node_modules y editores viejos de Unity.
void ComputeTreeInfos() {
    cw.treeInfos.clear();
    if (!g.tree) return;
    const Tree& t = *g.tree;
    const std::wstring sys = SystemDriveRoot();
    if (_wcsnicmp(t.rootPath.c_str(), sys.c_str(), 2) != 0) return;
    std::vector<Info> unity;
    uint64_t nmBytes = 0, nmFiles = 0, nmCount = 0;
    uint32_t nmBig = NONE;
    for (uint32_t i = 1; i < (uint32_t)t.nodes.size(); ++i) {
        const Node& n = t.nodes[i];
        if (!n.isDir() || (n.flags & (NF_DELETED | NF_LINK)) || n.parent == NONE) continue;
        const std::wstring_view nm = t.Name(i);
        if (SameName(nm, L"node_modules")) {
            bool nested = false;
            for (uint32_t q = n.parent; q != NONE && q != 0 && !nested; q = t.nodes[q].parent) nested = SameName(t.Name(q), L"node_modules");
            if (nested) continue;
            nmBytes += n.alloc, nmFiles += n.files, ++nmCount;
            if (nmBig == NONE || n.alloc > t.nodes[nmBig].alloc) nmBig = i;
        } else if (SameName(nm, L"Library") && n.alloc >= kInfoMin) {
            bool assets = false, settings = false;
            for (uint32_t s : t.Children(n.parent)) {
                assets |= SameName(t.Name(s), L"Assets");
                settings |= SameName(t.Name(s), L"ProjectSettings");
            }
            if (assets && settings)
                unity.push_back({L"Library de " + std::wstring(t.Name(n.parent)),
                                 L"Unity la vuelve a generar al abrir el proyecto, pero tarda un buen rato.", t.Path(i), n.alloc, n.files, true, i});
        }
    }
    std::sort(unity.begin(), unity.end(), [](const Info& a, const Info& b) { return a.bytes > b.bytes; });
    if (unity.size() > 5) unity.resize(5);
    for (Info& u : unity) cw.treeInfos.push_back(std::move(u));
    if (nmBytes >= kInfoMin && nmBig != NONE)
        cw.treeInfos.push_back({L"Carpetas node_modules (" + FmtNum(nmCount) + L")",
                                L"npm las vuelve a crear con «npm install». «Mostrar en el árbol» lleva a la más grande.", t.Path(nmBig),
                                nmBytes, nmFiles, true, nmBig});
    // Editores de Unity: se queda el más nuevo
    for (const wchar_t* base : {L"Program Files\\Unity\\Hub\\Editor", L"Program Files\\Unity Hub\\Editor"}) {
        const uint32_t ed = FindNode(sys + base);
        if (ed == NONE) continue;
        std::vector<uint32_t> vers;
        for (uint32_t ch : t.Children(ed))
            if (t.nodes[ch].isDir()) vers.push_back(ch);
        std::sort(vers.begin(), vers.end(), [&](uint32_t a, uint32_t b) {
            return CompareVersions(std::wstring(t.Name(a)), std::wstring(t.Name(b))) > 0;
        });
        for (size_t i = 1; i < vers.size(); ++i)
            if (t.nodes[vers[i]].alloc >= kInfoMin)
                cw.treeInfos.push_back({L"Unity " + std::wstring(t.Name(vers[i])),
                                        L"Versión antigua del editor: desinstálala desde Unity Hub si no la usas.", t.Path(vers[i]),
                                        t.nodes[vers[i]].alloc, t.nodes[vers[i]].files, true, vers[i]});
    }
}

// ---------- geometría ----------

int HeadH() { return S(30); }

Cols ColsFor(int width) {
    Cols k;
    k.tw = S(30);
    k.ic = k.tw + S(18);
    k.name = k.ic + S(22);
    const int nameW = std::max(S(180), width - k.name - S(84) - S(92) - S(200));
    k.files = k.name + nameW;
    k.size = k.files + S(84);
    k.notes = k.size + S(92);
    return k;
}

int ViewH() {
    RECT r;
    GetClientRect(cw.list, &r);
    return std::max(0, (int)r.bottom - HeadH());
}

void SetScroll(int y) {
    cw.scroll = std::clamp(y, 0, std::max(0, cw.contentH - ViewH()));
    SCROLLINFO si{sizeof(si), SIF_ALL | SIF_DISABLENOSCROLL};
    si.nMax = std::max(0, cw.contentH - 1);
    si.nPage = (UINT)ViewH();
    si.nPos = cw.scroll;
    SetScrollInfo(cw.list, SB_VERT, &si, TRUE);
    InvalidateRect(cw.list, nullptr, FALSE);
}

bool ShowSrc(const Cat& c, const CleanSource& s) {
    return !c.it.measured || c.it.kind != CleanKind::Files || s.bytes || s.keep || s.denied;
}

void BuildRows() {
    if (!cw.list) return;
    RECT rc;
    GetClientRect(cw.list, &rc);
    const Cols k = ColsFor(rc.right);
    cw.rows.clear();
    int y = 0;
    auto add = [&](RowL::K kind, int idx, int sub, int h) {
        cw.rows.push_back({kind, idx, sub, y, h});
        y += h;
    };
    HDC dc = GetDC(cw.list);
    HGDIOBJ of = SelectObject(dc, g.fontItalic);
    for (int grp = 0; grp < 3; ++grp) {
        if (grp == 2) {
            if (cw.infos.empty()) continue;
            add(RowL::Group, 2, 0, S(40));
            for (int i = 0; i < (int)cw.infos.size(); ++i) add(RowL::InfoRow, i, 0, S(50));
            continue;
        }
        add(RowL::Group, grp, 0, S(40));
        for (int i = 0; i < (int)cw.cats.size(); ++i) {
            const Cat& c = cw.cats[i];
            if (c.it.group != grp) continue;
            add(RowL::Item, i, 0, S(50));
            if (!c.open) continue;
            const std::wstring rule = RuleText(c);
            if (!rule.empty()) {
                RECT r = {0, 0, std::max(S(100), (int)rc.right - k.name - S(12)), 0};
                DrawTextW(dc, rule.c_str(), (int)rule.size(), &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
                add(RowL::Rule, i, 0, std::max(S(24), (int)r.bottom + S(8)));
            }
            for (int s = 0; s < (int)c.it.src.size(); ++s)
                if (ShowSrc(c, c.it.src[s])) add(RowL::Src, i, s, S(24));
        }
    }
    SelectObject(dc, of);
    ReleaseDC(cw.list, dc);
    cw.contentH = y + S(10);
    cw.rcShow.assign(cw.infos.size(), RECT{});
    cw.hot = -1;
    SetScroll(cw.scroll);
}

int RowAt(int yClient) {
    if (yClient < HeadH()) return -1;
    const int y = yClient - HeadH() + cw.scroll;
    for (int i = 0; i < (int)cw.rows.size(); ++i)
        if (y >= cw.rows[i].y && y < cw.rows[i].y + cw.rows[i].h) return i;
    return -1;
}

void EnsureVisible(int cat) {
    for (const RowL& r : cw.rows)
        if (r.k == RowL::Item && r.idx == cat) {
            if (r.y < cw.scroll) SetScroll(r.y - S(4));
            else if (r.y + r.h > cw.scroll + ViewH()) SetScroll(r.y + r.h - ViewH() + S(4));
            return;
        }
}

// ---------- pintado ----------

void Round(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF border) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

void Grad(HDC dc, RECT r, COLORREF top, COLORREF bottom) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    TRIVERTEX v[2] = {{r.left, r.top, (COLOR16)(GetRValue(top) << 8), (COLOR16)(GetGValue(top) << 8), (COLOR16)(GetBValue(top) << 8), 0},
                      {r.right, r.bottom, (COLOR16)(GetRValue(bottom) << 8), (COLOR16)(GetGValue(bottom) << 8),
                       (COLOR16)(GetBValue(bottom) << 8), 0}};
    GRADIENT_RECT gr{0, 1};
    GradientFill(dc, v, 2, &gr, 1, GRADIENT_FILL_RECT_V);
}

void Circle(HDC dc, int x, int y, int d, COLORREF c) {
    HBRUSH br = CreateSolidBrush(c);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, x, y, x + d + 1, y + d + 1);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
}

void PaintCheck(HDC dc, RECT r, bool on, bool enabled) {
    const COLORREF bg = on ? (enabled ? kAccent : RGB(0x9f, 0xc3, 0xe6)) : (enabled ? kWhite : RGB(0xf3, 0xf3, 0xf3));
    const COLORREF bd = on ? bg : (enabled ? RGB(0x86, 0x86, 0x86) : RGB(0xcf, 0xcf, 0xcf));
    Round(dc, r, S(6), bg, bd);
    if (on) PaintText(dc, L"\xE73E", r, DT_CENTER | DT_VCENTER | DT_SINGLELINE, kWhite, g.fontIcon);
}

int IconOf(const Cat& c) {
    switch (c.it.kind) {
        case CleanKind::RecycleBin: return cw.iconBin;
        case CleanKind::Hibernation: return cw.iconSys;
        case CleanKind::RestorePoints: return cw.iconDrive;
        default: return g.iconFolder;
    }
}

void DrawSysIcon(HDC dc, int idx, int x, int cy) {
    if (g.sysIml && idx >= 0) ImageList_Draw(g.sysIml, idx, dc, x, cy - g.icoH / 2, ILD_TRANSPARENT);
}

std::wstring RunText(const Cat& c) {
    switch (c.it.kind) {
        case CleanKind::RecycleBin: return L"Vaciando…";
        case CleanKind::Hibernation: return L"Desactivando…";
        case CleanKind::RestorePoints: return L"Borrando instantáneas…";
        case CleanKind::ComponentStore: return L"DISM trabajando…";
        default: return L"Limpiando…";
    }
}

double RunFrac(const Cat& c) {
    if (!cw.run || c.it.kind != CleanKind::Files || !c.it.bytes) return -1;
    return std::min(1.0, double(cw.run->prog.bytes.load()) / double(c.it.bytes));
}

void MiniBar(HDC dc, int x, int cy, int w, double frac) {
    const int h = S(4);
    Fill(dc, {x, cy - h / 2, x + w, cy - h / 2 + h}, RGB(0xdc, 0xdc, 0xdc));
    if (frac >= 0) {
        Fill(dc, {x, cy - h / 2, x + (int)std::lround(w * frac), cy - h / 2 + h}, kAccent);
    } else {  // sin total: una franja que va y viene
        const double t = std::fmod(GetTickCount64() / 1400.0, 1.0);
        const int a = x + (int)std::lround(w * (t * 1.3 - 0.3)), b = a + (int)std::lround(w * 0.3);
        Fill(dc, {std::max(a, x), cy - h / 2, std::min(b, x + w), cy - h / 2 + h}, kAccent);
    }
}

void PaintNotes(HDC dc, const Cat& c, RECT r) {
    int x = r.left;
    const int cy = (r.top + r.bottom) / 2;
    auto text = [&](const std::wstring& s, COLORREF col, HFONT f) {
        if (x >= r.right) return;
        PaintText(dc, s, {x, r.top, r.right, r.bottom}, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, col, f);
        x += TextWidth(dc, s, f) + S(6);
    };
    auto tag = [&](const std::wstring& s, COLORREF bg, COLORREF fg, bool shield) {
        const int iw = shield ? S(13) + S(4) : 0;
        const int w = TextWidth(dc, s, g.font) + S(14) + iw;
        if (x + w > r.right) return;
        RECT t = {x, cy - S(10), x + w, cy + S(10)};
        Round(dc, t, S(5), bg, bg);
        int tx = x + S(7);
        if (shield && cw.shield) {
            DrawIconEx(dc, tx, cy - S(13) / 2, cw.shield, S(13), S(13), 0, nullptr, DI_NORMAL);
            tx += iw;
        }
        PaintText(dc, s, {tx, t.top, t.right, t.bottom}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, fg, g.font);
        x += w + S(6);
    };
    switch (c.step) {
        case Step::Wait: text(L"En cola", kSub, g.font); return;
        case Step::Run:
            MiniBar(dc, x, cy, S(64), RunFrac(c));
            x += S(72);
            text(RunText(c), kInk, g.font);
            return;
        case Step::Done:
            PaintText(dc, L"\xE73E", {x, r.top, x + S(14), r.bottom}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, kGreen, g.fontIcon);
            x += S(16);
            text(FmtSize(c.it.freed), kGreen, g.fontBold);
            if (c.it.skipped) text(L"· " + FmtNum(c.it.skipped) + L" en uso", kSub, g.font);
            if (!c.it.error.empty()) text(c.it.error, kRed, g.font);
            return;
        case Step::Stop: text(L"No se ha tocado", kSub, g.font); return;
        case Step::None: break;
    }
    if (Blocked(c)) tag(L"Necesita admin", kYellowBg, kYellowFg, true);
    else if (Unknown(c)) text(L"Sin acceso", kSub, g.font);
    else if (Empty(c)) text(L"Nada que borrar", kSub, g.font);
    if (Blocked(c)) return;
    if (!c.it.inUse.empty()) tag(c.it.inUse, kYellowBg, kYellowFg, false);
    if (c.it.estimate) tag(L"estimado", RGB(0xee, 0xf0, 0xf3), RGB(0x56, 0x65, 0x7a), false);
    if (c.it.sizeLater) tag(L"se sabe al acabar", RGB(0xee, 0xf0, 0xf3), RGB(0x56, 0x65, 0x7a), false);
}

void PaintList(HDC dc, const RECT& rc) {
    Fill(dc, rc, kWhite);
    const Cols k = ColsFor(rc.right);
    const int top = HeadH();
    const bool focused = GetFocus() == cw.list;
    static const wchar_t* groups[3][2] = {{L"Se vuelve a crear solo", L"marcado de entrada"},
                                          {L"Revisa antes de marcarlo", L"sin marcar"},
                                          {L"Ocupan mucho, pero eso lo decides tú", L"aquí no se borra: míralo en el árbol"}};
    for (int r = 0; r < (int)cw.rows.size(); ++r) {
        const RowL& row = cw.rows[r];
        const int y = top + row.y - cw.scroll;
        if (y + row.h <= top || y >= rc.bottom) continue;
        const RECT rr = {0, y, rc.right, y + row.h};
        const int cy = y + row.h / 2;
        auto toContent = [&](RECT x) {
            OffsetRect(&x, 0, cw.scroll - top);
            return x;
        };
        switch (row.k) {
            case RowL::Group: {
                RECT t = {S(12), y + S(14), rc.right - S(14), y + row.h - S(6)};
                PaintText(dc, groups[row.idx][0], t, DT_LEFT | DT_BOTTOM | DT_SINGLELINE, kInk, g.fontBold);
                const int tw = TextWidth(dc, groups[row.idx][0], g.fontBold) + S(10);
                int right = t.right;
                if (row.idx < 2 && !Busy()) {
                    const std::wstring all = L"Marcar todo", none = L"Ninguno", dot = L" · ";
                    const int w1 = TextWidth(dc, all, g.font), w2 = TextWidth(dc, none, g.font), wd = TextWidth(dc, dot, g.font);
                    const COLORREF lc = cw.st == St::Ready || cw.st == St::Analyzing ? kAccent : kSub;
                    RECT n = {right - w2, t.top, right, t.bottom}, d = {n.left - wd, t.top, n.left, t.bottom}, a = {d.left - w1, t.top, d.left, t.bottom};
                    PaintText(dc, none, n, DT_LEFT | DT_BOTTOM | DT_SINGLELINE, lc, g.font);
                    PaintText(dc, dot, d, DT_LEFT | DT_BOTTOM | DT_SINGLELINE, kSub, g.font);
                    PaintText(dc, all, a, DT_LEFT | DT_BOTTOM | DT_SINGLELINE, lc, g.font);
                    cw.rcLinks[row.idx][0] = toContent({a.left - S(3), y + S(8), a.right + S(3), y + row.h});
                    cw.rcLinks[row.idx][1] = toContent({n.left - S(3), y + S(8), n.right + S(3), y + row.h});
                    right = a.left - S(16);
                }
                PaintText(dc, groups[row.idx][1], {t.left + tw, t.top, right, t.bottom}, DT_LEFT | DT_BOTTOM | DT_SINGLELINE | DT_END_ELLIPSIS, kSub,
                          g.font);
                Fill(dc, {0, rr.bottom - 1, rc.right, rr.bottom}, kLine);
                break;
            }
            case RowL::Item: {
                const Cat& c = cw.cats[row.idx];
                const bool can = Can(c);
                if (r == cw.hot && !Busy()) Fill(dc, rr, kHover);
                if (focused && row.idx == cw.focus) Frame(dc, rr, kSelBorder);
                const COLORREF ink = !c.it.measured || can ? kInk : kOffInk;
                const COLORREF sub = !c.it.measured || can ? kSub : kOffSub;
                const int bs = S(18);
                PaintCheck(dc, {(k.tw - bs) / 2, cy - bs / 2, (k.tw - bs) / 2 + bs, cy - bs / 2 + bs}, c.on && (can || !c.it.measured),
                           can && !Busy());
                PaintText(dc, c.open ? L"\xE70D" : L"\xE76C", {k.tw, y, k.ic, rr.bottom}, DT_CENTER | DT_VCENTER | DT_SINGLELINE, kSub, g.fontIcon);
                DrawSysIcon(dc, IconOf(c), k.ic + (S(22) - g.icoW) / 2, cy);
                const RECT nr = {k.name + S(6), y + S(7), k.files - S(6), y + S(7) + S(18)};
                PaintText(dc, c.it.name, nr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, ink, g.fontBold);
                PaintText(dc, c.it.desc, {nr.left, nr.bottom, nr.right, nr.bottom + S(18)}, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS,
                          sub, g.font);
                if (c.it.measured && !Unknown(c) && c.it.files && c.it.kind != CleanKind::RestorePoints)
                    PaintText(dc, FmtNum(c.it.files), {k.files, y, k.size - S(6), rr.bottom}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, ink, g.font);
                std::wstring size;
                COLORREF scol = ink;
                if (!c.it.measured) size = L"calculando…", scol = kSub;
                else if (c.it.sizeLater || Unknown(c)) size = L"—";
                else size = FmtSize(c.it.bytes);
                PaintText(dc, size, {k.size, y, k.notes - S(6), rr.bottom}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, scol, g.font);
                PaintNotes(dc, c, {k.notes + S(6), y, rc.right - S(6), rr.bottom});
                break;
            }
            case RowL::Rule: {
                const std::wstring rule = RuleText(cw.cats[row.idx]);
                PaintText(dc, rule, {k.name + S(6), y + S(3), rc.right - S(6), rr.bottom}, DT_LEFT | DT_WORDBREAK, RGB(0x4a, 0x4a, 0x4a),
                          g.fontItalic);
                break;
            }
            case RowL::Src: {
                const Cat& c = cw.cats[row.idx];
                const CleanSource& s = c.it.src[row.sub];
                PaintText(dc, s.label, {k.name + S(6), y, k.files - S(6), rr.bottom}, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, kSub,
                          g.font);
                if (c.it.measured && !s.denied && s.files)
                    PaintText(dc, FmtNum(s.files), {k.files, y, k.size - S(6), rr.bottom}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, kSub, g.font);
                if (c.it.measured && !c.it.sizeLater)
                    PaintText(dc, s.denied ? L"—" : FmtSize(s.bytes), {k.size, y, k.notes - S(6), rr.bottom}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE,
                              kSub, g.font);
                std::wstring note = s.denied ? L"sin acceso" : s.keep && c.it.kind == CleanKind::Files ? L"se deja " + FmtSize(s.keep) : L"";
                PaintText(dc, note, {k.notes + S(6), y, rc.right - S(6), rr.bottom}, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, kSub,
                          g.font);
                break;
            }
            case RowL::InfoRow: {
                const Info& in = cw.infos[row.idx];
                if (r == cw.hot && cw.st != St::Running) Fill(dc, rr, kHover);
                DrawSysIcon(dc, in.isDir ? g.iconFolder : cw.iconVhd, k.ic + (S(22) - g.icoW) / 2, cy);
                const RECT nr = {k.name + S(6), y + S(7), k.files - S(6), y + S(7) + S(18)};
                PaintText(dc, in.name, nr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, kInk, g.fontBold);
                PaintText(dc, in.desc, {nr.left, nr.bottom, nr.right, nr.bottom + S(18)}, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS,
                          kSub, g.font);
                if (in.files)
                    PaintText(dc, FmtNum(in.files), {k.files, y, k.size - S(6), rr.bottom}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, kInk, g.font);
                PaintText(dc, FmtSize(in.bytes), {k.size, y, k.notes - S(6), rr.bottom}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, kInk, g.font);
                cw.rcShow[row.idx] = {};
                if (cw.st != St::Running) {
                    const std::wstring b = L"Mostrar en el árbol";
                    const int bw = TextWidth(dc, b, g.font) + S(24);
                    RECT br = {k.notes + S(6), cy - S(13), k.notes + S(6) + bw, cy + S(13)};
                    if (br.right > rc.right - S(4)) br.right = rc.right - S(4);
                    const bool live = Live(in.node);
                    POINT pt;
                    GetCursorPos(&pt);
                    ScreenToClient(cw.list, &pt);
                    const bool over = live && PtInRect(&br, pt);
                    Round(dc, br, S(5), over ? kHover : kWhite, over ? kSelBorder : kLine2);
                    PaintText(dc, b, br, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, live ? kInk : kOffSub, g.font);
                    if (live) cw.rcShow[row.idx] = toContent(br);
                }
                break;
            }
        }
    }
    // Cabecera de columnas fija
    Fill(dc, {0, 0, rc.right, top}, kWhite);
    Fill(dc, {0, top - 1, rc.right, top}, kLine);
    const UINT fl = DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
    PaintText(dc, L"Qué se borra", {S(10), 0, k.files - S(8), top}, DT_LEFT | fl, kSub, g.font);
    PaintText(dc, L"Ficheros", {k.files, 0, k.size - S(6), top}, DT_RIGHT | fl, kSub, g.font);
    PaintText(dc, L"Tamaño", {k.size, 0, k.notes - S(6), top}, DT_RIGHT | fl, kSub, g.font);
    PaintText(dc, L"Notas", {k.notes + S(8), 0, rc.right, top}, DT_LEFT | fl, kSub, g.font);
    for (int x : {k.files, k.size, k.notes}) Fill(dc, {x, S(6), x + 1, top - S(6)}, kLine);
}

void HeadTexts(std::wstring& h2, std::wstring& sub) {
    const std::wstring d = cw.drive;
    switch (cw.st) {
        case St::Analyzing:
            h2 = L"Buscando qué se puede borrar…";
            sub = L"Mirando " + std::to_wstring(cw.cats.size()) + L" sitios conocidos de " + d + L".";
            break;
        case St::Ready: {
            uint64_t all = 0;
            for (const Cat& c : cw.cats)
                if (Can(c) && !c.it.sizeLater) all += c.it.bytes;
            h2 = all ? L"Puedes liberar hasta " + FmtSize(all) + L" en " + d : L"No hay mucho que limpiar en " + d;
            sub = L"Solo cachés, temporales y cosas que Windows o los programas vuelven a crear. Tus ficheros no se tocan.";
            break;
        }
        case St::Running:
            h2 = L"Limpiando " + d + L"…";
            sub = L"Lo que esté en uso se salta sin tocarlo. Puedes detenerlo: para al acabar la categoría que esté limpiando.";
            break;
        case St::Done:
            h2 = L"Liberados " + FmtSize(cw.freed);
            sub = L"Libre en " + d + L" " + FmtSize(cw.free0) + L" → " + FmtSize(cw.vol.free) + L".";
            if (cw.skipped == 1)
                sub += L" Se ha saltado un fichero en uso (" + FmtSize(cw.skippedBytes) + L"): cierra el programa que lo tenga abierto y vuelve a probar.";
            else if (cw.skipped)
                sub += L" Se han saltado " + FmtNum(cw.skipped) + L" ficheros en uso (" + FmtSize(cw.skippedBytes) +
                       L"): cierra esos programas y vuelve a probar.";
            if (cw.errors) sub += cw.errors == 1 ? L" Una categoría ha dado error: mira sus notas." : L" Hay categorías con error: mira sus notas.";
            if (cw.stopped) sub += L" Lo has detenido antes de acabar.";
            break;
    }
}

bool AdminBarOn() {
    if (g.elevated || cw.st == St::Done) return false;
    for (const Cat& c : cw.cats)
        if (Blocked(c)) return true;
    return false;
}

std::wstring AdminText() {
    int n = 0;
    uint64_t bytes = 0;
    for (const Cat& c : cw.cats)
        if (Blocked(c)) {
            ++n;
            if (c.it.measured && !c.it.denied && !c.it.sizeLater) bytes += c.it.bytes;
        }
    return L"Sin administrador solo se limpia lo de tu usuario. Hay " + std::to_wstring(n) + L" categorías del sistema" +
           (bytes ? L", con al menos " + FmtSize(bytes) + L"," : L"") + L" que necesitan permisos.";
}

void PaintWnd(HDC dc, const RECT& rc) {
    Fill(dc, rc, kWin);
    // Cabecera
    const RECT& hd = cw.rcHead;
    Fill(dc, hd, kWhite);
    Fill(dc, {0, hd.bottom - 1, rc.right, hd.bottom}, kLine2);
    std::wstring h2, sub;
    HeadTexts(h2, sub);
    const int x0 = S(20), w = rc.right - S(40);
    int y = hd.top + S(14), tx = x0;
    if (cw.st == St::Done) {
        const int d = S(22);
        Circle(dc, x0, y + (S(28) - d) / 2, d, RGB(0x0f, 0x7b, 0x0f));
        PaintText(dc, L"\xE73E", {x0, y + (S(28) - d) / 2, x0 + d, y + (S(28) - d) / 2 + d}, DT_CENTER | DT_VCENTER | DT_SINGLELINE, kWhite,
                  g.fontIcon);
        tx += d + S(8);
    }
    PaintText(dc, h2, {tx, y, x0 + w, y + S(28)}, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, kInk, cw.fontH2);
    y += S(28);
    PaintText(dc, sub, {x0, y, x0 + w, y + cw.subH}, DT_LEFT | DT_WORDBREAK, kSub, g.font);
    y += cw.subH + S(12);
    // Barra del volumen: ocupado, lo que se liberará y libre
    const uint64_t total = cw.vol.total ? cw.vol.total : 1, used = cw.vol.total - cw.vol.free;
    const uint64_t m = cw.st == St::Done ? 0 : std::min(Marked(), used), keep = used - m;
    RECT bar = {x0, y, x0 + w, y + S(12)};
    Fill(dc, bar, RGB(0xe9, 0xe9, 0xe9));
    const int uw = (int)std::lround(double(w - 2) * keep / total), mw = (int)std::lround(double(w - 2) * m / total);
    Grad(dc, {bar.left + 1, bar.top + 1, bar.left + 1 + uw, bar.bottom - 1}, RGB(0x5d, 0xb7, 0xf0), RGB(0x1e, 0x88, 0xd1));
    Grad(dc, {bar.left + 1 + uw, bar.top + 1, bar.left + 1 + uw + mw, bar.bottom - 1}, RGB(0x73, 0xd4, 0x8f), RGB(0x2e, 0x9d, 0x5b));
    Frame(dc, bar, RGB(0xd8, 0xd8, 0xd8));
    y += S(12) + S(6);
    // Leyenda
    int lx = x0;
    auto legend = [&](COLORREF sw, bool border, const std::wstring& label, const std::wstring& bold) {
        if (sw != CLR_INVALID) {
            RECT s = {lx, y + (S(20) - S(10)) / 2, lx + S(10), y + (S(20) - S(10)) / 2 + S(10)};
            Fill(dc, s, sw);
            if (border) Frame(dc, s, RGB(0xc8, 0xc8, 0xc8));
            lx += S(16);
        }
        PaintText(dc, label, {lx, y, x0 + w, y + S(20)}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, kSub, g.font);
        lx += TextWidth(dc, label, g.font);
        if (!bold.empty()) {
            PaintText(dc, bold, {lx, y, x0 + w, y + S(20)}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, kInk, g.fontBold);
            lx += TextWidth(dc, bold, g.fontBold);
        }
        lx += S(18);
    };
    legend(RGB(0x1e, 0x88, 0xd1), false, L"Ocupado " + FmtSize(keep), L"");
    if (m) legend(RGB(0x2e, 0x9d, 0x5b), false, L"Se liberará " + FmtSize(m), L"");
    legend(RGB(0xe9, 0xe9, 0xe9), true, L"Libre " + FmtSize(cw.vol.free), L"");
    if (m) legend(CLR_INVALID, false, L"Libre después: ", FmtSize(cw.vol.free + m));

    // Aviso de administrador
    if (cw.rcAdm.bottom > cw.rcAdm.top) {
        const RECT& a = cw.rcAdm;
        Fill(dc, a, kYellowBg);
        Fill(dc, {0, a.bottom - 1, rc.right, a.bottom}, RGB(0xec, 0xd9, 0xa0));
        RECT br;
        GetWindowRect(cw.btnElev, &br);
        MapWindowPoints(nullptr, cw.wnd, (POINT*)&br, 2);
        const std::wstring t = AdminText();
        RECT cr = {x0, 0, br.left - S(12), 0};
        HGDIOBJ of = SelectObject(dc, g.font);
        DrawTextW(dc, t.c_str(), (int)t.size(), &cr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, of);
        const int th = cr.bottom;
        PaintText(dc, t, {x0, a.top + (a.bottom - a.top - th) / 2, br.left - S(12), a.bottom}, DT_LEFT | DT_WORDBREAK, kYellowFg, g.font);
    }

    // Pie
    const RECT& f = cw.rcFoot;
    Fill(dc, {0, f.top, rc.right, f.top + 1}, kLine2);
    int right = rc.right - S(20);
    for (HWND b : {cw.btnGo, cw.btnClose, cw.btnStop})
        if (IsWindowVisible(b)) {
            RECT r;
            GetWindowRect(b, &r);
            MapWindowPoints(nullptr, cw.wnd, (POINT*)&r, 2);
            right = std::min(right, (int)r.left - S(16));
        }
    const RECT tr = {x0, f.top, right, f.bottom};
    const UINT fl = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
    if (cw.st == St::Analyzing) {
        PaintText(dc, L"Calculando…", tr, fl, kSub, g.font);
    } else if (cw.st == St::Ready) {
        uint64_t files = 0;
        int n = 0, can = 0;
        const uint64_t mk = Marked(&files, &n);
        for (const Cat& c : cw.cats) can += Can(c);
        if (!can) {
            PaintText(dc, L"Ahora mismo no hay nada que se pueda limpiar.", tr, fl, kInk, g.font);
        } else {
            int x = tr.left;
            for (auto [s, fn] : {std::pair{std::wstring(L"Marcado: "), g.font}, std::pair{FmtSize(mk), g.fontBold},
                                 std::pair{L" en " + std::to_wstring(n) + L" de " + std::to_wstring(can) + L" categorías" +
                                               (files ? L", unos " + FmtNum(files) + L" ficheros" : L""),
                                           g.font}}) {
                if (x >= tr.right) break;
                PaintText(dc, s, {x, tr.top, tr.right, tr.bottom}, fl, kInk, fn);
                x += TextWidth(dc, s, fn);
            }
        }
    } else if (cw.st == St::Running) {
        int done = 0;
        for (int i : cw.runList) done += cw.cats[i].step == Step::Done;
        const Cat* cur = cw.runCur >= 0 ? &cw.cats[cw.runCur] : nullptr;
        double p = cur ? RunFrac(*cur) : 0;
        if (p < 0) p = 0;
        const double frac = cw.runList.empty() ? 1 : (done + p) / cw.runList.size();
        const int my = (f.top + f.bottom) / 2;
        MiniBar(dc, tr.left, my - S(9), tr.right - tr.left, frac);
        const uint64_t live = cw.freed + (cw.run && cur ? cw.run->prog.bytes.load() : 0);
        const std::wstring s = (cur && cur->step == Step::Run ? L"Limpiando " + std::to_wstring(done + 1) + L" de " + std::to_wstring(cw.runList.size()) +
                                                                    L": " + cur->it.name
                                                              : std::wstring(L"Terminando…")) +
                               L" · " + FmtSize(live) + L" liberados";
        PaintText(dc, s, {tr.left, my - S(4), tr.right, my + S(18)}, fl, kInk, g.font);
    } else {
        PaintText(dc, L"Lo borrado no pasa por la papelera. El árbol y el mapa se ponen al día solos.", tr, fl, kInk, g.font);
    }
}

// ---------- distribución ----------

int ButtonW(HWND b, int extra) {
    wchar_t t[128];
    GetWindowTextW(b, t, 128);
    HDC dc = GetDC(b);
    const int w = TextWidth(dc, t, g.font);
    ReleaseDC(b, dc);
    return std::max(w + extra, S(110));
}

void Layout() {
    if (!cw.wnd) return;
    RECT rc;
    GetClientRect(cw.wnd, &rc);
    const int W = rc.right, H = rc.bottom;
    if (W <= 0 || H <= 0) return;
    std::wstring h2, sub;
    HeadTexts(h2, sub);
    HDC dc = GetDC(cw.wnd);
    HGDIOBJ of = SelectObject(dc, g.font);
    RECT sr = {0, 0, W - S(40), 0};
    DrawTextW(dc, sub.c_str(), (int)sub.size(), &sr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    cw.subH = std::max(S(18), (int)sr.bottom);
    const int headH = S(14) + S(28) + cw.subH + S(12) + S(12) + S(6) + S(20) + S(14);
    cw.rcHead = {0, 0, W, headH};
    int y = headH;
    const bool adm = AdminBarOn();
    ShowWindow(cw.btnElev, adm ? SW_SHOW : SW_HIDE);
    if (adm) {
        const int bw = ButtonW(cw.btnElev, S(52));
        const std::wstring t = AdminText();
        RECT tr = {0, 0, W - S(40) - bw - S(12), 0};
        DrawTextW(dc, t.c_str(), (int)t.size(), &tr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        const int ah = std::max(S(46), (int)tr.bottom + S(18));
        cw.rcAdm = {0, y, W, y + ah};
        MoveWindow(cw.btnElev, W - S(20) - bw, y + (ah - S(30)) / 2, bw, S(30), TRUE);
        y += ah;
    } else {
        cw.rcAdm = {};
    }
    SelectObject(dc, of);
    ReleaseDC(cw.wnd, dc);

    // Pie: botones según el estado
    const int fh = S(60);
    cw.rcFoot = {0, H - fh, W, H};
    const bool running = cw.st == St::Running, done = cw.st == St::Done;
    uint64_t files = 0;
    int n = 0;
    const uint64_t m = Marked(&files, &n);
    SetWindowTextW(cw.btnGo, (L"Limpiar" + (m ? L" " + FmtSize(m) : L"")).c_str());
    EnableWindow(cw.btnGo, cw.st == St::Ready && n > 0);
    ShowWindow(cw.btnGo, !running && !done ? SW_SHOW : SW_HIDE);
    ShowWindow(cw.btnClose, !running ? SW_SHOW : SW_HIDE);
    ShowWindow(cw.btnStop, running ? SW_SHOW : SW_HIDE);
    int x = W - S(20);
    const int by = H - fh + (fh - S(32)) / 2;
    for (HWND b : {cw.btnClose, cw.btnStop, cw.btnGo}) {
        if (!IsWindowVisible(b)) continue;
        const int bw = ButtonW(b, S(32));
        x -= bw;
        MoveWindow(b, x, by, bw, S(32), TRUE);
        x -= S(8);
    }
    MoveWindow(cw.list, 0, y, W, std::max(0, H - fh - y), TRUE);
    BuildRows();
    if (cw.tip) {
        TOOLINFOW ti{sizeof(ti)};
        ti.hwnd = cw.list;
        ti.uId = 1;
        GetClientRect(cw.list, &ti.rect);
        SendMessageW(cw.tip, TTM_NEWTOOLRECTW, 0, (LPARAM)&ti);
    }
    InvalidateRect(cw.wnd, nullptr, FALSE);
}

void Refresh() {
    Layout();
    InvalidateRect(cw.list, nullptr, FALSE);
}

// ---------- acciones ----------

void Toggle(int i) {
    if (i < 0 || i >= (int)cw.cats.size() || Busy()) return;
    Cat& c = cw.cats[i];
    if (!Can(c)) return;
    c.on = !c.on;
    c.touched = true;
    Refresh();
}

void SetAll(int grp, bool on) {
    if (Busy()) return;
    for (Cat& c : cw.cats)
        if (c.it.group == grp && Can(c)) c.on = on, c.touched = true;
    Refresh();
}

void Close() {
    if (!cw.wnd) return;
    if (cw.st == St::Running) {
        MessageBeep(MB_OK);
        return;
    }
    EnableWindow(g.hwnd, TRUE);
    DestroyWindow(cw.wnd);
}

void ShowInTree(int idx) {
    if (cw.st == St::Running || idx < 0 || idx >= (int)cw.infos.size()) return;
    uint32_t n = cw.infos[idx].node;
    if (!Live(n)) n = FindNode(cw.infos[idx].path);
    if (n == NONE) return;
    Close();
    ShowTab(0);
    SelectNode(n, true);
    SetFocus(g.list);
}

bool ConfirmRun(const std::vector<int>& sel, uint64_t m, uint64_t files) {
    std::wstring content = (sel.size() == 1 ? std::wstring(L"Una categoría") : std::to_wstring(sel.size()) + L" categorías") +
                           (files ? L", unos " + FmtNum(files) + L" ficheros." : L".");
    for (int i : sel) switch (cw.cats[i].it.kind) {
            case CleanKind::RecycleBin: content += L"\nSe vaciará la papelera."; break;
            case CleanKind::Hibernation: content += L"\nSe desactivará la hibernación."; break;
            case CleanKind::RestorePoints: content += L"\nSe borrarán los puntos de restauración, menos el último."; break;
            case CleanKind::ComponentStore: content += L"\nYa no podrás desinstalar las actualizaciones instaladas. DISM tarda unos minutos."; break;
            default: break;
        }
    const std::wstring main = m ? L"¿Borrar " + FmtSize(m) + L" para siempre?" : std::wstring(L"¿Limpiar ahora?");
    TASKDIALOG_BUTTON btn{100, L"Limpiar"};
    TASKDIALOGCONFIG tc{sizeof(tc)};
    tc.hwndParent = cw.wnd;
    tc.hInstance = g.inst;
    tc.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    tc.pszWindowTitle = L"MyFolderSize";
    tc.pszMainIcon = TD_WARNING_ICON;
    tc.pszMainInstruction = main.c_str();
    tc.pszContent = content.c_str();
    tc.pszFooter = L"No pasa por la papelera y no se puede deshacer. Lo que esté en uso se salta sin tocarlo.";
    tc.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    tc.cButtons = 1;
    tc.pButtons = &btn;
    tc.nDefaultButton = IDCANCEL;
    int pressed = 0;
    return SUCCEEDED(TaskDialogIndirect(&tc, &pressed, nullptr, nullptr)) && pressed == 100;
}

void StartRun() {
    if (cw.st != St::Ready) return;
    std::vector<int> sel;
    uint64_t m = 0, files = 0;
    for (int i = 0; i < (int)cw.cats.size(); ++i) {
        const Cat& c = cw.cats[i];
        if (!c.on || !Can(c)) continue;
        sel.push_back(i);
        if (!c.it.sizeLater) m += c.it.bytes;
        files += c.it.files;
    }
    if (sel.empty() || !ConfirmRun(sel, m, files)) return;
    cw.st = St::Running;
    cw.free0 = FreeBytes(SystemDriveRoot());
    cw.freed = cw.skipped = cw.skippedBytes = 0;
    cw.stopped = false;
    cw.errors = 0;
    for (Cat& c : cw.cats) c.step = Step::None;
    for (int i : sel) cw.cats[i].step = Step::Wait;
    cw.runList = sel;
    cw.runCur = -1;
    cw.run = std::make_shared<Shared>();
    std::vector<std::pair<int, CleanItem>> work;
    for (int i : sel) work.emplace_back(i, cw.cats[i].it);
    const uint64_t gen = cw.gen;
    HWND w = cw.wnd;
    auto sh = cw.run;
    std::thread([w, gen, sh, work = std::move(work)]() mutable {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (auto& [i, it] : work) {
            if (sh->stop) break;
            sh->prog.bytes = 0;
            sh->prog.files = 0;
            PostMessageW(w, WM_CL_STEP, (WPARAM)gen, i);
            CleanRun(it, sh->prog);
            auto* r = new Result{gen, i, std::move(it)};
            if (!PostMessageW(w, WM_CL_ITEMDONE, 0, (LPARAM)r)) delete r;
        }
        CoUninitialize();
        PostMessageW(w, WM_CL_FINISHED, (WPARAM)gen, 0);
    }).detach();
    SetTimer(cw.wnd, kTimerRun, 120, nullptr);
    SetWindowTextW(cw.btnStop, L"Detener");
    EnableWindow(cw.btnStop, TRUE);
    Refresh();
    SetFocus(cw.btnStop);
}

// Al acabar: el árbol se pone al día reescaneando lo que se ha limpiado.
void AfterClean() {
    cw.vol = GetVolInfo(SystemDriveRoot());
    const std::wstring msg = L"Limpieza terminada: liberados " + FmtSize(cw.freed) +
                             (cw.skipped == 1 ? std::wstring(L"; un fichero en uso se ha saltado.")
                              : cw.skipped    ? L"; " + FmtNum(cw.skipped) + L" ficheros en uso se han saltado."
                                              : std::wstring(L"."));
    if (!g.tree) {
        SetStatus(msg);
        return;
    }
    Tree& t = *g.tree;
    std::vector<uint32_t> todo;
    for (const Cat& c : cw.cats) {
        if (c.step != Step::Done) continue;
        switch (c.it.kind) {
            case CleanKind::Files:
                for (const CleanSource& s : c.it.src)
                    for (const CleanDir& d : s.dirs) {
                        const std::wstring p = d.isFile ? d.path.substr(0, d.path.find_last_of(L'\\')) : d.path;
                        if (const uint32_t n = FindNode(p); n != NONE) todo.push_back(n);
                    }
                break;
            case CleanKind::RecycleBin:
                if (Live(t.bin)) todo.push_back(t.bin);
                break;
            case CleanKind::Hibernation:
                if (c.it.freed)
                    if (const uint32_t n = FindNode(SystemDriveRoot() + L"hiberfil.sys"); n != NONE && n != 0) t.Remove(n);
                break;
            case CleanKind::ComponentStore:
                if (const uint32_t n = FindNode(WinDirPath() + L"\\WinSxS"); n != NONE) todo.push_back(n);
                break;
            default: break;
        }
    }
    std::sort(todo.begin(), todo.end());
    todo.erase(std::unique(todo.begin(), todo.end()), todo.end());
    std::vector<uint32_t> keep;
    for (uint32_t n : todo) {
        bool under = false;
        for (uint32_t m : todo) under |= m != n && t.IsUnder(n, m);
        if (!under) keep.push_back(n);
    }
    RefreshVolume();
    OnTreeChanged();
    SetStatus(msg);
    if (!keep.empty()) g.subDoneMsg = msg;
    for (uint32_t n : keep) StartSubScan(n);
}

// ---------- lista: ratón y teclado ----------

void OnListClick(POINT pt) {
    const int r = RowAt(pt.y);
    if (r < 0) return;
    const RowL row = cw.rows[r];
    const POINT cp = {pt.x, pt.y - HeadH() + cw.scroll};
    switch (row.k) {
        case RowL::Group:
            if (row.idx < 2 && !Busy()) {
                if (PtInRect(&cw.rcLinks[row.idx][0], cp)) SetAll(row.idx, true);
                else if (PtInRect(&cw.rcLinks[row.idx][1], cp)) SetAll(row.idx, false);
            }
            break;
        case RowL::Item: {
            cw.focus = row.idx;
            RECT rc;
            GetClientRect(cw.list, &rc);
            const Cols k = ColsFor(rc.right);
            if (pt.x >= k.tw && pt.x < k.ic) {
                cw.cats[row.idx].open = !cw.cats[row.idx].open;
                BuildRows();
            } else {
                Toggle(row.idx);
            }
            break;
        }
        case RowL::Rule:
        case RowL::Src: cw.focus = row.idx; break;
        case RowL::InfoRow:
            if (row.idx < (int)cw.rcShow.size() && PtInRect(&cw.rcShow[row.idx], cp)) {
                ShowInTree(row.idx);
                return;
            }
            break;
    }
    InvalidateRect(cw.list, nullptr, FALSE);
}

bool OverLink(POINT pt) {
    const int r = RowAt(pt.y);
    if (r < 0) return false;
    const RowL& row = cw.rows[r];
    const POINT cp = {pt.x, pt.y - HeadH() + cw.scroll};
    if (row.k == RowL::Group && row.idx < 2 && !Busy())
        return PtInRect(&cw.rcLinks[row.idx][0], cp) || PtInRect(&cw.rcLinks[row.idx][1], cp);
    if (row.k == RowL::InfoRow && row.idx < (int)cw.rcShow.size()) return PtInRect(&cw.rcShow[row.idx], cp) != FALSE;
    return false;
}

void OnListKey(WPARAM vk) {
    const int n = (int)cw.cats.size();
    if (!n) return;
    switch (vk) {
        case VK_DOWN: cw.focus = std::min(n - 1, cw.focus + 1); break;
        case VK_UP: cw.focus = std::max(0, cw.focus - 1); break;
        case VK_HOME: cw.focus = 0; break;
        case VK_END: cw.focus = n - 1; break;
        case VK_SPACE: Toggle(cw.focus); break;
        case VK_RIGHT:
        case VK_LEFT:
            cw.cats[cw.focus].open = vk == VK_RIGHT;
            BuildRows();
            break;
        case VK_PRIOR: SetScroll(cw.scroll - ViewH()); return;
        case VK_NEXT: SetScroll(cw.scroll + ViewH()); return;
        default: return;
    }
    EnsureVisible(cw.focus);
    InvalidateRect(cw.list, nullptr, FALSE);
}

std::wstring TipFor(int r) {
    if (r < 0 || r >= (int)cw.rows.size()) return L"";
    const RowL& row = cw.rows[r];
    switch (row.k) {
        case RowL::Item: {
            const Cat& c = cw.cats[row.idx];
            std::wstring t = c.it.name + L"\n" + c.it.desc;
            const std::wstring rule = RuleText(c);
            if (!rule.empty()) t += L"\n" + rule;
            return t;
        }
        case RowL::Src: return cw.cats[row.idx].it.src[row.sub].label;
        case RowL::InfoRow: return cw.infos[row.idx].desc + L"\n" + cw.infos[row.idx].path;
        default: return L"";
    }
}

LRESULT CALLBACK ListProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_SIZE: BuildRows(); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC wdc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            HDC dc = CreateCompatibleDC(wdc);
            HBITMAP bm = CreateCompatibleBitmap(wdc, std::max(1L, rc.right), std::max(1L, rc.bottom));
            HGDIOBJ ob = SelectObject(dc, bm);
            PaintList(dc, rc);
            BitBlt(wdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, ob);
            DeleteObject(bm);
            DeleteDC(dc);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_GETDLGCODE: return DLGC_WANTARROWS | DLGC_WANTCHARS;
        case WM_SETFOCUS:
        case WM_KILLFOCUS: InvalidateRect(h, nullptr, FALSE); return 0;
        case WM_VSCROLL: {
            SCROLLINFO si{sizeof(si), SIF_ALL};
            GetScrollInfo(h, SB_VERT, &si);
            int y = cw.scroll;
            switch (LOWORD(wp)) {
                case SB_LINEUP: y -= S(24); break;
                case SB_LINEDOWN: y += S(24); break;
                case SB_PAGEUP: y -= ViewH(); break;
                case SB_PAGEDOWN: y += ViewH(); break;
                case SB_THUMBTRACK:
                case SB_THUMBPOSITION: y = si.nTrackPos; break;
                case SB_TOP: y = 0; break;
                case SB_BOTTOM: y = cw.contentH; break;
            }
            SetScroll(y);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            UINT lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
            SetScroll(cw.scroll - GET_WHEEL_DELTA_WPARAM(wp) * (int)std::max(1u, lines) * S(20) / WHEEL_DELTA);
            return 0;
        }
        case WM_LBUTTONDOWN:
            SetFocus(h);
            OnListClick({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            return 0;
        case WM_MOUSEMOVE: {
            const int r = RowAt(GET_Y_LPARAM(lp));
            const int hot = r >= 0 && (cw.rows[r].k == RowL::Item || cw.rows[r].k == RowL::InfoRow) ? r : -1;
            if (hot != cw.hot) {
                cw.hot = hot;
                if (cw.tip) SendMessageW(cw.tip, TTM_POP, 0, 0);
            }
            InvalidateRect(h, nullptr, FALSE);  // también el botón «Mostrar en el árbol» bajo el ratón
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
            cw.hot = -1;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(h, &pt);
                SetCursor(LoadCursorW(nullptr, OverLink(pt) ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_KEYDOWN: OnListKey(wp); return 0;
        case WM_CHAR: return 0;
        case WM_NOTIFY: {
            auto* nm = (NMHDR*)lp;
            if (nm->hwndFrom == cw.tip && nm->code == TTN_GETDISPINFOW) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(h, &pt);
                cw.tipText = TipFor(RowAt(pt.y));
                ((NMTTDISPINFOW*)lp)->lpszText = cw.tipText.data();
                return 0;
            }
            break;
        }
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------- ventana ----------

void OnMeasured(Result* raw) {
    std::unique_ptr<Result> r(raw);
    if (r->gen != cw.gen || r->idx < 0 || r->idx >= (int)cw.cats.size()) return;
    Cat& c = cw.cats[r->idx];
    c.it = std::move(r->it);
    if (!c.touched) c.on = c.it.group == 0 && Can(c);
    if (cw.st == St::Analyzing && std::all_of(cw.cats.begin(), cw.cats.end(), [](const Cat& x) { return x.it.measured; }))
        cw.st = St::Ready;
    Refresh();
}

void OnInfos(Infos* raw) {
    std::unique_ptr<Infos> p(raw);
    if (p->gen != cw.gen) return;
    cw.infos.clear();
    for (const CleanInfo& ci : p->v) cw.infos.push_back({ci.name, ci.desc, ci.path, ci.bytes, ci.files, ci.isDir, FindNode(ci.path)});
    for (const Info& in : cw.treeInfos) cw.infos.push_back(in);
    std::sort(cw.infos.begin(), cw.infos.end(), [](const Info& a, const Info& b) { return a.bytes > b.bytes; });
    BuildRows();
}

void OnFinished() {
    KillTimer(cw.wnd, kTimerRun);
    for (Cat& c : cw.cats)
        if (c.step == Step::Wait || c.step == Step::Run) c.step = Step::Stop, cw.stopped = true;
    cw.st = St::Done;
    cw.run.reset();
    cw.runCur = -1;
    AfterClean();
    SendMessageW(cw.btnClose, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
    Refresh();
    SetFocus(cw.btnClose);
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_SIZE: Layout(); return 0;
        case WM_GETMINMAXINFO:
            ((MINMAXINFO*)lp)->ptMinTrackSize = {S(780), S(520)};
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC wdc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            HDC dc = CreateCompatibleDC(wdc);
            HBITMAP bm = CreateCompatibleBitmap(wdc, std::max(1L, rc.right), std::max(1L, rc.bottom));
            HGDIOBJ ob = SelectObject(dc, bm);
            PaintWnd(dc, rc);
            BitBlt(wdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, ob);
            DeleteObject(bm);
            DeleteDC(dc);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_CTLCOLORBTN:
            if ((HWND)lp == cw.btnElev) {
                SetBkColor((HDC)wp, kYellowBg);
                return (LRESULT)cw.admBrush;
            }
            SetBkColor((HDC)wp, kWin);
            return (LRESULT)cw.winBrush;
        case DM_GETDEFID: return MAKELRESULT(cw.st == St::Done ? IDC_CLOSE : cw.st == St::Running ? IDC_STOP : IDC_GO, DC_HASDEFID);
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDOK:
                    if (cw.st == St::Ready) StartRun();
                    else if (cw.st == St::Done) Close();
                    break;
                case IDC_GO: StartRun(); break;
                case IDC_CLOSE:
                case IDCANCEL: Close(); break;
                case IDC_STOP:
                    if (cw.run) cw.run->stop = true;
                    SetWindowTextW(cw.btnStop, L"Deteniendo…");
                    EnableWindow(cw.btnStop, FALSE);
                    Layout();
                    break;
                case IDC_ELEV:
                    if (cw.st != St::Running && RelaunchElevated(g.target, L"--clean")) {
                        cw.st = St::Done;
                        EnableWindow(g.hwnd, TRUE);
                        DestroyWindow(cw.wnd);
                        DestroyWindow(g.hwnd);
                    }
                    break;
            }
            return 0;
        case WM_TIMER:
            if (wp == kTimerRun) {
                InvalidateRect(cw.list, nullptr, FALSE);
                InvalidateRect(h, &cw.rcFoot, FALSE);
            }
            return 0;
        case WM_CL_MEASURED: OnMeasured((Result*)lp); return 0;
        case WM_CL_INFOS: OnInfos((Infos*)lp); return 0;
        case WM_CL_STEP:
            if (wp == cw.gen && lp >= 0 && lp < (LPARAM)cw.cats.size()) {
                cw.runCur = (int)lp;
                cw.cats[lp].step = Step::Run;
                EnsureVisible((int)lp);
                Refresh();
            }
            return 0;
        case WM_CL_ITEMDONE: {
            std::unique_ptr<Result> r((Result*)lp);
            if (r->gen != cw.gen || r->idx < 0 || r->idx >= (int)cw.cats.size()) return 0;
            Cat& c = cw.cats[r->idx];
            c.it = std::move(r->it);
            c.step = Step::Done;
            cw.freed += c.it.freed;
            cw.skipped += c.it.skipped;
            cw.skippedBytes += c.it.skippedBytes;
            cw.errors += !c.it.error.empty();
            cw.vol = GetVolInfo(SystemDriveRoot());
            Refresh();
            return 0;
        }
        case WM_CL_FINISHED:
            if (wp == cw.gen) OnFinished();
            return 0;
        case WM_CLOSE: Close(); return 0;
        case WM_DESTROY:
            KillTimer(h, kTimerRun);
            ++cw.gen;  // lo que llegue tarde de los hilos se descarta
            if (cw.fontH2) DeleteObject(cw.fontH2), cw.fontH2 = nullptr;
            if (cw.shield) DestroyIcon(cw.shield), cw.shield = nullptr;
            cw.wnd = cw.list = cw.tip = nullptr;
            g.cleanWnd = nullptr;
            EnableWindow(g.hwnd, TRUE);
            if (IsWindow(g.hwnd)) {
                SetForegroundWindow(g.hwnd);
                SetFocus(g.list);
            }
            return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void InitIcons() {
    SHSTOCKICONINFO sii{sizeof(sii)};
    if (SUCCEEDED(SHGetStockIconInfo(SIID_RECYCLER, SHGSI_SYSICONINDEX | SHGSI_SMALLICON, &sii))) cw.iconBin = sii.iSysImageIndex;
    SHSTOCKICONINFO sh{sizeof(sh)};
    if (SUCCEEDED(SHGetStockIconInfo(SIID_SHIELD, SHGSI_ICON | SHGSI_SMALLICON, &sh))) cw.shield = sh.hIcon;
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(L"x.sys", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON))
        cw.iconSys = sfi.iIcon;
    if (SHGetFileInfoW(L"x.vhdx", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON))
        cw.iconVhd = sfi.iIcon;
    if (SHGetFileInfoW(SystemDriveRoot().c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX | SHGFI_SMALLICON)) cw.iconDrive = sfi.iIcon;
}

}  // namespace

void CleanOpen() {
    if (cw.wnd) {
        SetForegroundWindow(cw.wnd);
        return;
    }
    if (g.scanning) return;
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = g.inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kWndClass;
        RegisterClassExW(&wc);
        WNDCLASSEXW lc{sizeof(lc)};
        lc.lpfnWndProc = ListProc;
        lc.hInstance = g.inst;
        lc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        lc.lpszClassName = kListClass;
        RegisterClassExW(&lc);
        cw.winBrush = CreateSolidBrush(kWin);
        cw.admBrush = CreateSolidBrush(kYellowBg);
        cw.iconBig = (HICON)LoadImageW(g.inst, L"IDI_BROOM", IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
        cw.iconSmall = (HICON)LoadImageW(g.inst, L"IDI_BROOM", IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
        registered = true;
    }
    // Estado nuevo en cada apertura
    cw.st = St::Analyzing;
    cw.cats.clear();
    cw.infos.clear();
    cw.rows.clear();
    cw.scroll = cw.focus = 0;
    cw.hot = -1;
    cw.run.reset();
    cw.runList.clear();
    cw.runCur = -1;
    cw.freed = cw.skipped = cw.skippedBytes = 0;
    cw.stopped = false;
    cw.errors = 0;
    cw.drive = SystemDriveRoot().substr(0, 2);
    cw.vol = GetVolInfo(SystemDriveRoot());
    InitIcons();
    {
        NONCLIENTMETRICSW ncm{sizeof(ncm)};
        SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, g.dpi);
        LOGFONTW lf = ncm.lfMessageFont;
        lf.lfWeight = FW_SEMIBOLD;
        lf.lfHeight = MulDiv(lf.lfHeight, 150, 100);
        cw.fontH2 = CreateFontIndirectW(&lf);
    }
    for (CleanItem& it : CleanCatalog()) cw.cats.push_back({std::move(it)});
    ComputeTreeInfos();

    // Centrada sobre la ventana principal
    RECT mr;
    GetWindowRect(g.hwnd, &mr);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(g.hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT wa = mi.rcWork;
    const int ww = std::min<int>(S(980), (wa.right - wa.left) * 94 / 100), wh = std::min<int>(S(740), (wa.bottom - wa.top) * 92 / 100);
    int x = (mr.left + mr.right - ww) / 2, y = (mr.top + mr.bottom - wh) / 2;
    x = std::clamp<int>(x, wa.left, std::max<int>(wa.left, wa.right - ww));
    y = std::clamp<int>(y, wa.top, std::max<int>(wa.top, wa.bottom - wh));
    const std::wstring title = L"Liberar espacio en " + cw.drive;
    HWND h = CreateWindowExW(WS_EX_CONTROLPARENT, kWndClass, title.c_str(),
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_CLIPCHILDREN, x, y, ww, wh, g.hwnd,
                             nullptr, g.inst, nullptr);
    if (!h) return;
    cw.wnd = g.cleanWnd = h;
    SendMessageW(h, WM_SETICON, ICON_BIG, (LPARAM)cw.iconBig);
    SendMessageW(h, WM_SETICON, ICON_SMALL, (LPARAM)cw.iconSmall);
    cw.list = CreateWindowExW(0, kListClass, nullptr, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | WS_CLIPSIBLINGS, 0, 0, 10, 10, h,
                              nullptr, g.inst, nullptr);
    auto button = [&](int id, const wchar_t* text, DWORD style) {
        HWND b = CreateWindowExW(0, WC_BUTTONW, text, WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS | style, 0, 0, 10, 10, h, (HMENU)(INT_PTR)id,
                                 g.inst, nullptr);
        SendMessageW(b, WM_SETFONT, (WPARAM)g.font, FALSE);
        return b;
    };
    cw.btnGo = button(IDC_GO, L"Limpiar", BS_DEFPUSHBUTTON);
    cw.btnClose = button(IDC_CLOSE, L"Cerrar", BS_PUSHBUTTON);
    cw.btnStop = button(IDC_STOP, L"Detener", BS_PUSHBUTTON);
    cw.btnElev = button(IDC_ELEV, L"Reiniciar como admin", BS_PUSHBUTTON);
    Button_SetElevationRequiredState(cw.btnElev, TRUE);
    cw.tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, h, nullptr, g.inst,
                             nullptr);
    if (cw.tip) {
        TOOLINFOW ti{sizeof(ti)};
        ti.uFlags = TTF_SUBCLASS;
        ti.hwnd = cw.list;
        ti.uId = 1;
        ti.lpszText = LPSTR_TEXTCALLBACKW;
        SendMessageW(cw.tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
        SendMessageW(cw.tip, TTM_SETMAXTIPWIDTH, 0, S(460));
        SendMessageW(cw.tip, TTM_SETDELAYTIME, TTDT_INITIAL, 700);
        SendMessageW(cw.tip, TTM_SETDELAYTIME, TTDT_AUTOPOP, 15000);
    }
    Layout();
    EnableWindow(g.hwnd, FALSE);
    ShowWindow(h, SW_SHOWNORMAL);
    SetFocus(cw.list);

    // Medir cada categoría en su hilo; lo grande para revisar a mano, en otro
    const uint64_t gen = ++cw.gen;
    const bool elev = g.elevated;
    for (int i = 0; i < (int)cw.cats.size(); ++i) {
        CleanItem copy = cw.cats[i].it;
        std::thread([h, gen, i, elev, copy = std::move(copy)]() mutable {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            CleanMeasure(copy, elev);
            CoUninitialize();
            auto* r = new Result{gen, i, std::move(copy)};
            if (!PostMessageW(h, WM_CL_MEASURED, 0, (LPARAM)r)) delete r;
        }).detach();
    }
    std::thread([h, gen] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        auto* p = new Infos{gen, CleanInfos()};
        CoUninitialize();
        if (!PostMessageW(h, WM_CL_INFOS, 0, (LPARAM)p)) delete p;
    }).detach();
}
