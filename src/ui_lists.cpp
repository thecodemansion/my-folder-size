// Pestañas «Ficheros más grandes» y «Por tipo»: ListView virtuales pintadas a mano.
#include "ui.h"
#include <algorithm>

namespace {

uint64_t TypesTotal() {
    uint64_t t = 0;
    for (const ExtStat& s : g.types) t += s.size;
    return t;
}

uint32_t TopNode(int i) { return i >= 0 && i < (int)g.top.size() ? g.top[i] : NONE; }

void FilterByType(int i) {
    if (i < 0 || i >= (int)g.types.size()) return;
    g.topExt = g.types[i].ext;
    ListsRefreshTop();
    ShowTab(1);
    SetFocus(g.topList);
    SetStatus(L"Ficheros más grandes con extensión " + ExtLabel((uint16_t)g.topExt) + L".");
}

std::wstring TopText(int i, int col) {
    const uint32_t node = TopNode(i);
    if (!Live(node)) return L"";
    const Node& n = g.tree->nodes[node];
    switch (col) {
        case 0: return DisplayName(node);
        case 1: return FmtSize(n.size);
        case 2: return g.tree->Path(n.parent);
        case 3: return FmtDate(n.mtime);
    }
    return L"";
}

std::wstring TypeText(int i, int col) {
    if (i < 0 || i >= (int)g.types.size()) return L"";
    const ExtStat& s = g.types[i];
    switch (col) {
        case 0: return ExtLabel(s.ext);
        case 1: return CatName(g.tree->extCats[s.ext]);
        case 2: return FmtSize(s.size);
        case 3: {
            const uint64_t tot = TypesTotal();
            return FmtPct(tot ? double(s.size) / double(tot) : 0.0);
        }
        case 4: return FmtNum(s.files);
    }
    return L"";
}

}  // namespace

std::wstring ExtLabel(uint16_t ext) {
    if (!g.tree || ext == 0 || ext >= g.tree->extNames.size()) return L"(sin extensión)";
    return L"." + g.tree->extNames[ext];
}

void ListsCreate() {
    g.topList = MakeList(ID_TOP, {{L"Nombre", false}, {L"Tamaño", true}, {L"Carpeta", false}, {L"Modificado", true}});
    InstallListHooks(g.topList, &g.topHot);
    g.typeList = MakeList(ID_TYPES, {{L"Extensión", false}, {L"Tipo", false}, {L"Tamaño", true}, {L"% del total", false}, {L"Ficheros", true}});
    InstallListHooks(g.typeList, &g.typeHot);
}

void ListsLayoutColumns() {
    FitColumns(g.topList, {0, 86, 0, 88}, {11, 0, 10, 0});
    FitColumns(g.typeList, {0, 0, 86, 130, 80}, {9, 10, 0, 0, 0});
}

void ListsRefreshTop() {
    g.top = g.tree ? g.tree->TopFiles(1000, g.topExt) : std::vector<uint32_t>{};
    g.topHot = -1;
    ListView_SetItemState(g.topList, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemCountEx(g.topList, (int)g.top.size(), LVSICF_NOSCROLL);
    InvalidateRect(g.topList, nullptr, FALSE);
    InvalidateRect(g.hwnd, &g.rcBar, FALSE);
}

void ListsRefresh() {
    g.types = g.tree ? g.tree->ExtStats() : std::vector<ExtStat>{};
    g.typeHot = -1;
    ListView_SetItemCountEx(g.typeList, (int)g.types.size(), LVSICF_NOSCROLL);
    InvalidateRect(g.typeList, nullptr, FALSE);
    ListsRefreshTop();
}

uint32_t ListsNodeAt(HWND lv, POINT screen) {
    if (lv != g.topList) return NONE;
    POINT p = screen;
    ScreenToClient(lv, &p);
    LVHITTESTINFO ht{};
    ht.pt = p;
    const int i = ListView_HitTest(lv, &ht);
    const uint32_t node = TopNode(i);
    return Live(node) ? node : NONE;
}

LRESULT ListsNotify(NMHDR* nm) {
    if (!g.tree) return 0;
    const HWND h = nm->hwndFrom;
    const bool isTop = h == g.topList;
    switch (nm->code) {
        case LVN_GETDISPINFOW: {
            auto* di = (NMLVDISPINFOW*)nm;
            if ((di->item.mask & LVIF_TEXT) && di->item.cchTextMax > 0) {
                std::wstring s = isTop ? TopText(di->item.iItem, di->item.iSubItem) : TypeText(di->item.iItem, di->item.iSubItem);
                wcsncpy_s(di->item.pszText, di->item.cchTextMax, s.c_str(), _TRUNCATE);
            }
            return 0;
        }
        case LVN_ODFINDITEMW: {
            auto* fi = (NMLVFINDITEMW*)nm;
            if (!(fi->lvfi.flags & (LVFI_STRING | LVFI_PARTIAL)) || !fi->lvfi.psz) return -1;
            const size_t len = wcslen(fi->lvfi.psz);
            const size_t n = isTop ? g.top.size() : g.types.size();
            for (size_t k = 0; k < n; ++k) {
                const int i = (int)((fi->iStart + k) % n);
                std::wstring s = isTop ? TopText(i, 0) : TypeText(i, 0);
                if (!isTop && !s.empty() && s[0] == L'.') s.erase(0, 1);
                if (s.size() >= len && _wcsnicmp(s.c_str(), fi->lvfi.psz, len) == 0) return i;
            }
            return -1;
        }
        case LVN_ITEMCHANGED: {
            auto* lv = (NMLISTVIEW*)nm;
            if (isTop && lv->iItem >= 0 && (lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED))
                SetStatus(Explain(TopNode(lv->iItem)));
            return 0;
        }
        case NM_DBLCLK: {
            auto* ia = (NMITEMACTIVATE*)nm;
            if (isTop) {
                const uint32_t node = TopNode(ia->iItem);
                if (Live(node)) SelectNode(node, true);
            } else {
                FilterByType(ia->iItem);
            }
            return 0;
        }
        case NM_RETURN:
            if (!isTop) FilterByType(ListView_GetNextItem(h, -1, LVNI_SELECTED));
            return 0;
    }
    return 0;
}

void ListsDrawItem(const DRAWITEMSTRUCT* d) {
    if (!g.tree) return;
    const HWND lv = d->hwndItem;
    const bool isTop = lv == g.topList;
    const int i = (int)d->itemID;
    HDC dc = d->hDC;
    const RECT rc = d->rcItem;
    const int top = rc.top, bottom = rc.bottom, mid = (top + bottom) / 2;
    const bool selected = ListView_GetItemState(lv, i, LVIS_SELECTED) & LVIS_SELECTED;
    PaintRowBg(dc, lv, rc, selected, i == (isTop ? g.topHot : g.typeHot));
    const int cols = isTop ? 4 : 5;
    int w[5];
    for (int c = 0; c < cols; ++c) w[c] = ListView_GetColumnWidth(lv, c);
    int x = rc.left;
    const UINT left = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
    const UINT right = DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;

    if (isTop) {
        const uint32_t node = TopNode(i);
        if (!Live(node)) return;
        const Node& n = g.tree->nodes[node];
        PaintIcon(dc, x + S(8), mid - S(8), node);
        PaintText(dc, DisplayName(node), {x + S(30), top, x + w[0] - S(6), bottom}, left, kInk, g.font);
        x += w[0];
        PaintText(dc, FmtSize(n.size), {x + S(6), top, x + w[1] - S(8), bottom}, right, kInk, g.font);
        x += w[1];
        PaintText(dc, g.tree->Path(n.parent), {x + S(8), top, x + w[2] - S(6), bottom},
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS, kSub, g.font);
        x += w[2];
        PaintText(dc, FmtDate(n.mtime), {x + S(6), top, x + w[3] - S(8), bottom}, right, kInk, g.font);
        return;
    }

    if (i < 0 || i >= (int)g.types.size()) return;
    const ExtStat& s = g.types[i];
    const Cat cat = g.tree->extCats[s.ext];
    RECT sw = {x + S(8), mid - S(6), x + S(8) + S(12), mid + S(6)};
    Fill(dc, sw, CatColor(cat));
    PaintText(dc, ExtLabel(s.ext), {x + S(28), top, x + w[0] - S(6), bottom}, left, kInk, g.font);
    x += w[0];
    PaintText(dc, CatName(cat), {x + S(8), top, x + w[1] - S(6), bottom}, left, kSub, g.font);
    x += w[1];
    PaintText(dc, FmtSize(s.size), {x + S(6), top, x + w[2] - S(8), bottom}, right, kInk, g.font);
    x += w[2];
    {
        const uint64_t tot = TypesTotal();
        const double frac = tot ? double(s.size) / double(tot) : 0.0;
        const int pw = S(48);
        RECT bar = {x + S(8), mid - S(6), x + w[3] - S(8) - pw - S(4), mid + S(6)};
        if (bar.right - bar.left > S(16)) PaintBar(dc, bar, frac, false);
        PaintText(dc, FmtPct(frac), {x + w[3] - S(8) - pw, top, x + w[3] - S(8), bottom}, right, kInk, g.font);
        x += w[3];
    }
    PaintText(dc, FmtNum(s.files), {x + S(6), top, x + w[4] - S(8), bottom}, right, kInk, g.font);
}
