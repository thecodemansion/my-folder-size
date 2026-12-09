// Árbol de carpetas: ListView virtual (LVS_OWNERDATA) pintado a mano, con filas aplanadas.
#include "ui.h"
#include <uxtheme.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace {

const SortKey kColKeys[7] = {SortKey::Name, SortKey::Size, SortKey::Alloc, SortKey::Pct, SortKey::Files, SortKey::Dirs, SortKey::MTime};

int KeyCol(SortKey k) {
    for (int c = 0; c < 7; ++c)
        if (kColKeys[c] == k) return c;
    return 1;
}

void UpdateHeaderArrows() {
    HWND hdr = ListView_GetHeader(g.list);
    for (int c = 0; c < 7; ++c) {
        HDITEMW hi{};
        hi.mask = HDI_FORMAT;
        Header_GetItem(hdr, c, &hi);
        hi.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (c == KeyCol(g.sortKey)) hi.fmt |= g.sortAsc ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(hdr, c, &hi);
    }
}

bool CanExpand(uint32_t node) {
    const Node& n = g.tree->nodes[node];
    return n.isDir() && n.count > 0;
}

// Añade a out las filas visibles bajo node (sin incluirlo), respetando las carpetas abiertas.
void AppendSubtree(std::vector<Row>& out, uint32_t node, uint16_t depth) {
    const Tree& t = *g.tree;
    std::vector<Row> st;
    auto kids = t.Children(node);
    for (size_t k = kids.size(); k-- > 0;) st.push_back({kids[k], (uint16_t)(depth + 1)});
    while (!st.empty()) {
        Row r = st.back();
        st.pop_back();
        out.push_back(r);
        const Node& n = t.nodes[r.node];
        if ((n.flags & NF_OPEN) && n.count) {
            auto ks = t.Children(r.node);
            for (size_t k = ks.size(); k-- > 0;) st.push_back({ks[k], (uint16_t)(r.depth + 1)});
        }
    }
}

void SetCount() {
    ListView_SetItemCountEx(g.list, (int)g.rows.size(), LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
    InvalidateRect(g.list, nullptr, FALSE);
}

int RowOf(uint32_t node) {
    for (size_t i = 0; i < g.rows.size(); ++i)
        if (g.rows[i].node == node) return (int)i;
    return -1;
}

void Expand(int i) {
    if (i < 0 || i >= (int)g.rows.size()) return;
    const uint32_t node = g.rows[i].node;
    if (!CanExpand(node) || (g.tree->nodes[node].flags & NF_OPEN)) return;
    g.tree->nodes[node].flags |= NF_OPEN;
    std::vector<Row> sub;
    AppendSubtree(sub, node, g.rows[i].depth);
    g.rows.insert(g.rows.begin() + i + 1, sub.begin(), sub.end());
    SetCount();
    TreeSyncSelection(false);
    // que se vea lo que se ha abierto, sin perder de vista la fila
    if (!sub.empty()) ListView_EnsureVisible(g.list, std::min<int>(i + (int)sub.size(), i + ListView_GetCountPerPage(g.list) - 1), FALSE);
    ListView_EnsureVisible(g.list, i, FALSE);
}

void Collapse(int i) {
    if (i < 0 || i >= (int)g.rows.size()) return;
    const uint32_t node = g.rows[i].node;
    g.tree->nodes[node].flags &= (uint16_t)~NF_OPEN;
    size_t j = i + 1;
    while (j < g.rows.size() && g.rows[j].depth > g.rows[i].depth) ++j;
    bool selInside = false;
    for (size_t k = i + 1; k < j; ++k) selInside |= g.rows[k].node == g.sel;
    g.rows.erase(g.rows.begin() + i + 1, g.rows.begin() + j);
    if (selInside) {
        g.sel = node;
        MapSelChanged();
        SetStatus(Explain(node));
    }
    SetCount();
    TreeSyncSelection(false);
}

void Toggle(int i) {
    if (i < 0 || i >= (int)g.rows.size()) return;
    if (g.tree->nodes[g.rows[i].node].flags & NF_OPEN) Collapse(i);
    else Expand(i);
}

void SortBy(int col) {
    if (!g.tree) return;
    const SortKey k = kColKeys[col];
    if (k == g.sortKey) g.sortAsc = !g.sortAsc;
    else {
        g.sortKey = k;
        g.sortAsc = k == SortKey::Name;
    }
    HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    g.tree->SortAll(g.sortKey, g.sortAsc);
    SetCursor(old);
    TreeRebuildRows();
    TreeSyncSelection(true);
    UpdateHeaderArrows();
    MapRefresh();
}

int GlyphX(int row) {
    RECT r{};
    ListView_GetItemRect(g.list, row, &r, LVIR_BOUNDS);
    return r.left + S(4) + g.rows[row].depth * S(16);
}

std::wstring CellText(const Row& row, int col) {
    const Tree& t = *g.tree;
    const Node& n = t.nodes[row.node];
    const bool un = n.flags & NF_UNACC;
    switch (col) {
        case 0: return DisplayName(row.node);
        case 1: return FmtSize(n.size);
        case 2: return FmtSize(n.alloc);
        case 4: return n.isDir() ? FmtNum(n.files) : L"";
        case 5: return n.isDir() ? FmtNum(n.dirs) : L"";
        case 6: return un ? L"" : FmtDate(n.mtime);
    }
    return L"";
}

bool OnTreeKey(WPARAM vk) {
    if (!g.tree) return false;
    const int i = RowOf(g.sel);
    if (i < 0) return false;
    const uint32_t node = g.rows[i].node;
    const bool open = g.tree->nodes[node].flags & NF_OPEN;
    if (vk == VK_RIGHT || vk == VK_ADD) {
        if (CanExpand(node) && !open) Expand(i);
        else if (open && vk == VK_RIGHT && i + 1 < (int)g.rows.size()) SelectNode(g.rows[i + 1].node, false);
        return true;
    }
    if (vk == VK_LEFT || vk == VK_SUBTRACT) {
        if (open) Collapse(i);
        else if (vk == VK_LEFT && g.tree->nodes[node].parent != NONE) SelectNode(g.tree->nodes[node].parent, false);
        return true;
    }
    return false;
}

bool OnListKey(HWND h, WPARAM vk) {
    if (h == g.list && OnTreeKey(vk)) return true;
    if (h == g.typeList) return false;  // Intro llega como NM_RETURN
    const uint32_t node = FocusNodeOf(h);
    if (node == NONE) return false;
    const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    if (vk == VK_RETURN) {
        RunCommand(CMD_OPEN, node);
        return true;
    }
    if (vk == VK_DELETE) {
        RunCommand(shift ? CMD_DELETE : CMD_RECYCLE, node);
        return true;
    }
    if (ctrl && vk == 'C') {
        RunCommand(CMD_COPY, node);
        return true;
    }
    return false;
}

LRESULT CALLBACK ListSubclass(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
    int* hot = (int*)ref;
    switch (m) {
        case WM_MOUSEMOVE: {
            LVHITTESTINFO ht{};
            ht.pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            int i = ListView_HitTest(h, &ht);
            if (i != *hot) {
                int old = *hot;
                *hot = i;
                if (old >= 0) ListView_RedrawItems(h, old, old);
                if (i >= 0) ListView_RedrawItems(h, i, i);
            }
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
            TrackMouseEvent(&tme);
            break;
        }
        case WM_MOUSELEAVE:
            if (*hot >= 0) {
                int old = *hot;
                *hot = -1;
                ListView_RedrawItems(h, old, old);
            }
            break;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            InvalidateRect(h, nullptr, FALSE);
            break;
        case WM_ERASEBKGND: {
            // fondo blanco liso: sin las líneas de columna que el tema pinta en la zona vacía
            RECT rc;
            GetClientRect(h, &rc);
            Fill((HDC)wp, rc, RGB(255, 255, 255));
            return 1;
        }
        case WM_GETDLGCODE:
            if (lp) {
                const MSG* msg = (const MSG*)lp;
                if (msg->message == WM_KEYDOWN && msg->wParam == VK_RETURN)
                    return DLGC_WANTMESSAGE | DefSubclassProc(h, m, wp, lp);
            }
            break;
        case WM_KEYDOWN:
            if (OnListKey(h, wp)) return 0;
            break;
        case WM_SYSKEYDOWN:
            if (wp == VK_RETURN) {
                uint32_t node = FocusNodeOf(h);
                if (node != NONE) RunCommand(CMD_PROPS, node);
                return 0;
            }
            break;
        case WM_CHAR:
            if (wp == L'\r' || wp == 3) return 0;  // sin pitido con Intro ni Ctrl+C
            break;
        case WM_NCDESTROY:
            RemoveWindowSubclass(h, ListSubclass, 1);
            break;
    }
    return DefSubclassProc(h, m, wp, lp);
}

}  // namespace

// ---------- piezas de dibujo compartidas por las tres listas ----------

void PaintRowBg(HDC dc, HWND lv, const RECT& rc, bool selected, bool hot) {
    Fill(dc, rc, selected ? kSel : hot ? kHover : RGB(255, 255, 255));
    if (selected && GetFocus() == lv) Frame(dc, rc, kSelBorder);
}

void PaintBar(HDC dc, RECT rc, double frac, bool red) {
    Fill(dc, rc, RGB(0xf1, 0xf1, 0xf1));
    Frame(dc, rc, RGB(0xd8, 0xd8, 0xd8));
    frac = std::clamp(frac, 0.0, 1.0);
    const int w = (int)std::lround((rc.right - rc.left - 2) * frac);
    if (w <= 0) return;
    const COLORREF a = red ? RGB(0xf0, 0x70, 0x70) : RGB(0x5d, 0xb7, 0xf0);
    const COLORREF b = red ? RGB(0xd0, 0x2a, 0x2a) : RGB(0x1e, 0x88, 0xd1);
    TRIVERTEX v[2] = {
        {rc.left + 1, rc.top + 1, (COLOR16)(GetRValue(a) << 8), (COLOR16)(GetGValue(a) << 8), (COLOR16)(GetBValue(a) << 8), 0},
        {rc.left + 1 + w, rc.bottom - 1, (COLOR16)(GetRValue(b) << 8), (COLOR16)(GetGValue(b) << 8), (COLOR16)(GetBValue(b) << 8), 0}};
    GRADIENT_RECT gr{0, 1};
    GradientFill(dc, v, 2, &gr, 1, GRADIENT_FILL_RECT_V);
}

void PaintIcon(HDC dc, int x, int y, uint32_t node) {
    const Node& n = g.tree->nodes[node];
    const int box = S(16);
    if (n.flags & NF_UNACC) {
        RECT r = {x + S(1), y + S(1), x + box - S(1), y + box - S(1)};
        Fill(dc, r, RGB(0xe9, 0xe9, 0xe9));
        HRGN rg = CreateRectRgnIndirect(&r);
        SelectClipRgn(dc, rg);
        HPEN pen = CreatePen(PS_SOLID, std::max(1, S(1)), RGB(0xa5, 0xa5, 0xa5));
        HGDIOBJ op = SelectObject(dc, pen);
        for (int k = -box; k < box; k += S(4)) {
            MoveToEx(dc, r.left + k, r.bottom, nullptr);
            LineTo(dc, r.left + k + box, r.bottom - box);
        }
        SelectObject(dc, op);
        DeleteObject(pen);
        SelectClipRgn(dc, nullptr);
        DeleteObject(rg);
        Frame(dc, r, RGB(0xa5, 0xa5, 0xa5));
        return;
    }
    const int ic = IconFor(node);
    if (ic < 0 || !g.sysIml) return;
    const UINT style = (n.flags & NF_HIDDEN) ? ILD_BLEND50 : ILD_NORMAL;
    ImageList_DrawEx(g.sysIml, ic, dc, x + (box - g.icoW) / 2, y + (box - g.icoH) / 2, 0, 0, CLR_NONE, CLR_NONE, style);
}

void InstallListHooks(HWND lv, int* hot) { SetWindowSubclass(lv, ListSubclass, 1, (DWORD_PTR)hot); }

void FitColumns(HWND lv, const std::vector<int>& fixed, const std::vector<int>& flex) {
    if (!lv) return;
    RECT rc;
    GetClientRect(lv, &rc);
    int sumFixed = 0, sumFlex = 0, nFlex = 0;
    for (size_t c = 0; c < fixed.size(); ++c) {
        sumFixed += flex[c] ? 0 : S(fixed[c]);
        sumFlex += flex[c];
        nFlex += flex[c] ? 1 : 0;
    }
    const int rest = std::max(S(160) * std::max(1, nFlex), (int)rc.right - sumFixed);
    for (size_t c = 0; c < fixed.size(); ++c) {
        int w = flex[c] ? rest * flex[c] / std::max(1, sumFlex) : S(fixed[c]);
        if (ListView_GetColumnWidth(lv, (int)c) != w) ListView_SetColumnWidth(lv, (int)c, w);
    }
}

HWND MakeList(int id, const std::vector<std::pair<const wchar_t*, bool>>& cols) {
    HWND lv = CreateWindowExW(0, WC_LISTVIEWW, nullptr,
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | LVS_REPORT | LVS_OWNERDATA |
                                  LVS_OWNERDRAWFIXED | LVS_SHOWSELALWAYS | LVS_SINGLESEL,
                              0, 0, 100, 100, g.hwnd, (HMENU)(INT_PTR)id, g.inst, nullptr);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    SetWindowTheme(lv, L"Explorer", nullptr);
    SendMessageW(lv, WM_SETFONT, (WPARAM)g.font, FALSE);
    for (size_t c = 0; c < cols.size(); ++c) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_FMT | LVCF_WIDTH;
        col.fmt = cols[c].second ? LVCFMT_RIGHT : LVCFMT_LEFT;
        col.pszText = (LPWSTR)cols[c].first;
        col.cx = S(90);
        ListView_InsertColumn(lv, (int)c, &col);
    }
    return lv;
}

void NudgeRowHeight(HWND lv) {
    // WM_WINDOWPOSCHANGED con cambio de tamaño hace que la ListView vuelva a pedir WM_MEASUREITEM
    if (!lv) return;
    RECT r;
    GetWindowRect(lv, &r);
    const int w = r.right - r.left, h = r.bottom - r.top;
    SetWindowPos(lv, nullptr, 0, 0, w + 1, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(lv, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

uint32_t FocusNodeOf(HWND lv) {
    if (!g.tree) return NONE;
    if (lv == g.list) return Live(g.sel) ? g.sel : NONE;
    if (lv == g.topList) {
        int i = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
        return i >= 0 && i < (int)g.top.size() && Live(g.top[i]) ? g.top[i] : NONE;
    }
    return NONE;
}

// ---------- árbol ----------

void TreeCreate() {
    g.list = MakeList(ID_TREE, {{L"Nombre", false}, {L"Tamaño", true}, {L"En disco", true}, {L"% del padre", false},
                                {L"Ficheros", true}, {L"Carpetas", true}, {L"Modificado", true}});
    InstallListHooks(g.list, &g.hot);
    UpdateHeaderArrows();
}

void TreeLayoutColumns() { FitColumns(g.list, {0, 86, 86, 136, 80, 70, 88}, {1, 0, 0, 0, 0, 0, 0}); }

void TreeRebuildRows() {
    g.rows.clear();
    if (!g.tree) {
        SetCount();
        return;
    }
    g.tree->nodes[0].flags |= NF_OPEN;
    g.rows.push_back({0, 0});
    AppendSubtree(g.rows, 0, 0);
    g.hot = -1;
    SetCount();
}

void TreeSyncSelection(bool ensureVisible) {
    const int i = RowOf(g.sel);
    g.settingSel = true;
    ListView_SetItemState(g.list, -1, 0, LVIS_SELECTED);
    if (i >= 0) {
        ListView_SetItemState(g.list, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        if (ensureVisible) ListView_EnsureVisible(g.list, i, FALSE);
    }
    g.settingSel = false;
    InvalidateRect(g.list, nullptr, FALSE);
}

uint32_t TreeNodeAt(POINT screen) {
    POINT p = screen;
    ScreenToClient(g.list, &p);
    LVHITTESTINFO ht{};
    ht.pt = p;
    int i = ListView_HitTest(g.list, &ht);
    if (i < 0 || i >= (int)g.rows.size()) return NONE;
    if (g.rows[i].node != g.sel) SelectNode(g.rows[i].node, false);
    return g.rows[i].node;
}

LRESULT TreeNotify(NMHDR* nm) {
    if (!g.tree) return 0;
    switch (nm->code) {
        case LVN_GETDISPINFOW: {
            auto* di = (NMLVDISPINFOW*)nm;
            if ((di->item.mask & LVIF_TEXT) && di->item.iItem >= 0 && di->item.iItem < (int)g.rows.size() && di->item.cchTextMax > 0) {
                std::wstring s = CellText(g.rows[di->item.iItem], di->item.iSubItem);
                wcsncpy_s(di->item.pszText, di->item.cchTextMax, s.c_str(), _TRUNCATE);
            }
            return 0;
        }
        case LVN_ODFINDITEMW: {
            auto* fi = (NMLVFINDITEMW*)nm;
            if (!(fi->lvfi.flags & (LVFI_STRING | LVFI_PARTIAL)) || !fi->lvfi.psz) return -1;
            const size_t len = wcslen(fi->lvfi.psz), n = g.rows.size();
            for (size_t k = 0; k < n; ++k) {
                size_t i = (fi->iStart + k) % n;
                std::wstring name = DisplayName(g.rows[i].node);
                if (name.size() >= len && _wcsnicmp(name.c_str(), fi->lvfi.psz, len) == 0) return (LRESULT)i;
            }
            return -1;
        }
        case LVN_ITEMCHANGED: {
            auto* lv = (NMLISTVIEW*)nm;
            if (!g.settingSel && lv->iItem >= 0 && lv->iItem < (int)g.rows.size() && (lv->uNewState & LVIS_SELECTED) &&
                !(lv->uOldState & LVIS_SELECTED)) {
                g.sel = g.rows[lv->iItem].node;
                MapSelChanged();
                SetStatus(Explain(g.sel));
            }
            return 0;
        }
        case NM_CLICK: {
            auto* ia = (NMITEMACTIVATE*)nm;
            if (ia->iItem >= 0 && ia->iItem < (int)g.rows.size()) {
                const int gx = GlyphX(ia->iItem);
                if (ia->ptAction.x >= gx - S(2) && ia->ptAction.x < gx + S(18)) Toggle(ia->iItem);
            }
            return 0;
        }
        case NM_DBLCLK: {
            auto* ia = (NMITEMACTIVATE*)nm;
            if (ia->iItem >= 0 && ia->iItem < (int)g.rows.size()) {
                const int gx = GlyphX(ia->iItem);
                const bool onGlyph = ia->ptAction.x >= gx - S(2) && ia->ptAction.x < gx + S(18);
                if (!onGlyph && CanExpand(g.rows[ia->iItem].node)) Toggle(ia->iItem);
            }
            return 0;
        }
        case LVN_COLUMNCLICK:
            SortBy(((NMLISTVIEW*)nm)->iSubItem);
            return 0;
    }
    return 0;
}

void TreeDrawItem(const DRAWITEMSTRUCT* d) {
    const int i = (int)d->itemID;
    if (!g.tree || i < 0 || i >= (int)g.rows.size()) return;
    const Row& row = g.rows[i];
    const Tree& t = *g.tree;
    const Node& n = t.nodes[row.node];
    HDC dc = d->hDC;
    const RECT rc = d->rcItem;
    PaintRowBg(dc, g.list, rc, row.node == g.sel, i == g.hot);
    const int top = rc.top, bottom = rc.bottom, mid = (top + bottom) / 2;
    int w[7];
    for (int c = 0; c < 7; ++c) w[c] = ListView_GetColumnWidth(g.list, c);
    int x = rc.left;
    const bool un = n.flags & NF_UNACC;

    // Nombre: triángulo, icono, texto y etiqueta
    {
        const int right = x + w[0] - S(6);
        const int gx = x + S(4) + row.depth * S(16);
        if (CanExpand(row.node) && !un)
            PaintText(dc, (n.flags & NF_OPEN) ? L"\xE70D" : L"\xE76C", {gx, top, gx + S(16), bottom},
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE, RGB(0x6b, 0x6b, 0x6b), g.fontIcon);
        const int ix = gx + S(18);
        if (ix + S(16) <= right) PaintIcon(dc, ix, mid - S(8), row.node);
        const int tx = ix + S(22);
        std::wstring tag;
        COLORREF tagBg = 0, tagFg = 0;
        if (n.flags & NF_DENIED) tag = L"sin acceso", tagBg = RGB(0xfd, 0xe7, 0xe9), tagFg = RGB(0x9e, 0x20, 0x27);
        else if (n.flags & NF_LINK) tag = L"enlace, no se sigue", tagBg = RGB(0xea, 0xf1, 0xfb), tagFg = RGB(0x2b, 0x53, 0x84);
        else if (n.flags & NF_HARDLINK) tag = L"enlace duro", tagBg = RGB(0xea, 0xf1, 0xfb), tagFg = RGB(0x2b, 0x53, 0x84);
        HFONT f = row.node == 0 ? g.fontBold : un ? g.fontItalic : g.font;
        const std::wstring name = DisplayName(row.node);
        const int tagW = tag.empty() ? 0 : TextWidth(dc, tag, g.font) + S(12);
        int avail = right - tx - (tagW ? tagW + S(6) : 0);
        if (avail < S(40)) avail = right - tx;  // poco sitio: la etiqueta se cae
        const int nameW = std::min(TextWidth(dc, name, f), avail);
        if (avail > 0) PaintText(dc, name, {tx, top, tx + avail, bottom}, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, un ? kSub : kInk, f);
        if (tagW && tx + nameW + S(6) + tagW <= right) {
            RECT tr = {tx + nameW + S(6), mid - S(9), tx + nameW + S(6) + tagW, mid + S(9)};
            Fill(dc, tr, tagBg);
            PaintText(dc, tag, tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE, tagFg, g.font);
        }
        x += w[0];
    }
    auto num = [&](int c, const std::wstring& s) {
        PaintText(dc, s, {x + S(6), top, x + w[c] - S(8), bottom}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, kInk, g.font);
        x += w[c];
    };
    num(1, FmtSize(n.size));
    num(2, FmtSize(n.alloc));
    // % del padre (en la raíz de una unidad: lo usado del volumen)
    {
        double frac = 1.0;
        bool red = false;
        if (row.node == 0) {
            if (t.isVolume && t.volTotal) {
                frac = double(t.volUsed) / double(t.volTotal);
                red = frac > 0.9;
            }
        } else {
            const uint64_t pm = Metric(t.nodes[n.parent]);
            frac = pm ? double(Metric(n)) / double(pm) : 0.0;
        }
        const int pw = S(48);
        RECT bar = {x + S(8), mid - S(6), x + w[3] - S(8) - pw - S(4), mid + S(6)};
        if (bar.right - bar.left > S(16)) PaintBar(dc, bar, frac, red);
        PaintText(dc, FmtPct(frac), {x + w[3] - S(8) - pw, top, x + w[3] - S(8), bottom}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, kInk, g.font);
        x += w[3];
    }
    num(4, n.isDir() ? FmtNum(n.files) : L"");
    num(5, n.isDir() ? FmtNum(n.dirs) : L"");
    num(6, un ? L"" : FmtDate(n.mtime));
}
