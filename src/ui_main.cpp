// Ventana principal: distribución, barra superior, pestañas, progreso, escaneo y barra de estado.
#include "ui.h"
#include <appmodel.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <thread>

namespace {

const wchar_t* kMainClass = L"MyFolderSizeMain";
const wchar_t* kOverlayClass = L"MyFolderSizeOverlay";
const wchar_t* kTabNames[3] = {L"Mapa", L"Ficheros más grandes", L"Por tipo"};
constexpr UINT_PTR kTimerProgress = 1;
HBRUSH gWinBrush;

int ToolH() { return S(46); }
int TopH() { return ToolH() + 1 + UpdateBarH(); }  // donde empiezan los paneles (bajo el aviso de versión nueva)
int TabsH() { return S(38); }
int BarH() { return S(39); }

bool FontExists(const wchar_t* face) {
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, face);
    bool found = false;
    HDC dc = GetDC(nullptr);
    EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
        *(bool*)p = true;
        return 0;
    }, (LPARAM)&found, 0);
    ReleaseDC(nullptr, dc);
    return found;
}

void CreateFonts() {
    for (HFONT* f : {&g.font, &g.fontBold, &g.fontItalic, &g.fontBig, &g.fontIcon, &g.fontIconBig})
        if (*f) DeleteObject(*f), *f = nullptr;
    NONCLIENTMETRICSW ncm{sizeof(ncm)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, g.dpi);
    LOGFONTW lf = ncm.lfMessageFont;
    g.font = CreateFontIndirectW(&lf);
    LOGFONTW b = lf;
    b.lfWeight = FW_SEMIBOLD;
    g.fontBold = CreateFontIndirectW(&b);
    LOGFONTW it = lf;
    it.lfItalic = TRUE;
    g.fontItalic = CreateFontIndirectW(&it);
    LOGFONTW big = b;
    big.lfHeight = MulDiv(lf.lfHeight, 118, 100);
    g.fontBig = CreateFontIndirectW(&big);
    static const bool fluent = FontExists(L"Segoe Fluent Icons");
    LOGFONTW ic{};
    ic.lfCharSet = DEFAULT_CHARSET;
    ic.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(ic.lfFaceName, fluent ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets");
    ic.lfHeight = -S(10);
    g.fontIcon = CreateFontIndirectW(&ic);
    ic.lfHeight = -S(14);
    g.fontIconBig = CreateFontIndirectW(&ic);
}

void ApplyFonts() {
    for (HWND h : {g.combo, g.btnScan, g.btnPick, g.btnCancel, g.btnElev, g.btnClean, g.btnUpdNotes, g.btnUpdGo, g.status})
        if (h) SendMessageW(h, WM_SETFONT, (WPARAM)g.font, TRUE);
    if (g.btnMore) SendMessageW(g.btnMore, WM_SETFONT, (WPARAM)g.fontIconBig, TRUE);
    if (g.btnUpdHide) SendMessageW(g.btnUpdHide, WM_SETFONT, (WPARAM)g.fontIcon, TRUE);
    if (g.btnClean) {
        if (g.broom) DestroyIcon(g.broom);
        g.broom = (HICON)LoadImageW(g.inst, L"IDI_BROOM", IMAGE_ICON, S(16), S(16), 0);
        SendMessageW(g.btnClean, BM_SETIMAGE, IMAGE_ICON, (LPARAM)g.broom);
    }
    for (HWND h : {g.list, g.topList, g.typeList})
        if (h) SendMessageW(h, WM_SETFONT, (WPARAM)g.font, TRUE);
    if (g.combo) SendMessageW(g.combo, CB_SETITEMHEIGHT, (WPARAM)-1, S(24));
}

void InitIcons() {
    SHFILEINFOW sfi{};
    g.sysIml = (HIMAGELIST)SHGetFileInfoW(L"x", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                                          SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON);
    g.iconFile = sfi.iIcon;
    SHGetFileInfoW(L"x", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                   SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON);
    g.iconFolder = sfi.iIcon;
    if (g.sysIml) ImageList_GetIconSize(g.sysIml, &g.icoW, &g.icoH);
}

std::wstring Where(const std::wstring& target) {
    // «C:» para una unidad entera, la ruta completa para una carpeta
    if (IsDriveRoot(target) && target.size() == 3) return target.substr(0, 2);
    return target;
}

int WalkThreads() { return (int)std::clamp(std::thread::hardware_concurrency(), 2u, 16u); }

bool IsMftTree() { return g.tree && g.tree->method.rfind(L"MFT", 0) == 0; }

void UpdateTitle() {
    std::wstring t = L"MyFolderSize";
    if (!g.target.empty()) t += L" — " + g.target;
    if (g.elevated) t += L" (Administrador)";
    SetWindowTextW(g.hwnd, t.c_str());
}

void UpdateButtons() {
    EnableWindow(g.btnScan, !g.scanning);
    EnableWindow(g.btnPick, !g.scanning);
    EnableWindow(g.combo, !g.scanning);
    EnableWindow(g.btnCancel, g.scanning);
    EnableWindow(g.btnClean, !g.scanning);
    ShowWindow(g.btnElev, g.elevated ? SW_HIDE : SW_SHOW);
}

void FillCombo() {
    g.drives = ListDrives();
    SendMessageW(g.combo, CB_RESETCONTENT, 0, 0);
    const std::wstring cur = VolumeRootOf(g.target);
    int sel = 0;
    for (size_t i = 0; i < g.drives.size(); ++i) {
        const VolInfo& d = g.drives[i];
        std::wstring kind = d.type == DRIVE_REMOVABLE ? L"Extraíble" : d.type == DRIVE_REMOTE ? L"Unidad de red" : L"Disco local";
        std::wstring s = d.root.substr(0, 2) + L"   " + (d.label.empty() ? kind : d.label);
        if (d.total) s += L", " + FmtSize(d.total);
        if (!d.fs.empty()) s += L", " + d.fs;
        SendMessageW(g.combo, CB_ADDSTRING, 0, (LPARAM)s.c_str());
        if (_wcsicmp(d.root.c_str(), cur.c_str()) == 0) sel = (int)i;
    }
    SendMessageW(g.combo, CB_SETCURSEL, sel, 0);
}

std::wstring ComboDrive() {
    int i = (int)SendMessageW(g.combo, CB_GETCURSEL, 0, 0);
    if (i < 0 || i >= (int)g.drives.size()) return L"";
    return g.drives[i].root;
}

std::wstring PillText() {
    const bool mft = g.tree ? IsMftTree() : g.elevated;
    if (mft) return L"Lectura directa de la MFT";
    return g.elevated ? L"Recorrido de carpetas" : L"Modo normal, sin administrador";
}

// ---------- distribución ----------

int ButtonWidth(HWND b, int extra) {
    wchar_t t[128];
    GetWindowTextW(b, t, 128);
    HDC dc = GetDC(b);
    int w = TextWidth(dc, t, g.font);
    ReleaseDC(b, dc);
    return std::max(w + extra, S(84));
}

void Layout() {
    RECT rc;
    GetClientRect(g.hwnd, &rc);
    const int W = rc.right, H = rc.bottom;
    if (W <= 0 || H <= 0) return;
    SendMessageW(g.status, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g.status, &sr);
    const int sh = sr.bottom - sr.top;

    // Barra superior
    const int bh = S(32), by = (ToolH() - bh) / 2;
    int x = S(10);
    RECT cr;
    GetWindowRect(g.combo, &cr);
    const int ch = cr.bottom - cr.top;
    MoveWindow(g.combo, x, (ToolH() - ch) / 2, S(290), ch + S(300), TRUE);
    x += S(290) + S(8);
    for (HWND b : {g.btnScan, g.btnPick, g.btnCancel, g.btnClean}) {
        int w = ButtonWidth(b, b == g.btnClean ? S(52) : S(28));
        MoveWindow(b, x, by, w, bh, TRUE);
        x += w + S(6);
    }
    int xr = W - S(10);
    xr -= S(40);
    MoveWindow(g.btnMore, xr, by, S(40), bh, TRUE);
    xr -= S(8);
    if (!g.elevated) {
        int w = ButtonWidth(g.btnElev, S(48));
        xr -= w;
        MoveWindow(g.btnElev, xr, by, w, bh, TRUE);
        xr -= S(8);
    }
    {
        HDC dc = GetDC(g.hwnd);
        int tw = TextWidth(dc, PillText(), g.fontBold) + S(24) + ((g.tree ? IsMftTree() : g.elevated) ? S(20) : 0);
        ReleaseDC(g.hwnd, dc);
        const int ph = S(28);
        g.rcPill = {std::max(x + S(8), xr - tw), (ToolH() - ph) / 2, xr, (ToolH() - ph) / 2 + ph};
    }

    // Aviso de versión nueva
    UpdateLayoutBar(ToolH() + 1, W);

    // Panel izquierdo, separador y panel derecho
    const int top = TopH(), bottom = H - sh;
    const int lw = std::clamp((int)std::lround(W * g.splitFrac), S(320), std::max(S(320), W - S(340)));
    MoveWindow(g.list, 0, top, lw, bottom - top, TRUE);
    MoveWindow(g.overlay, 0, top, lw, bottom - top, TRUE);
    g.rcSplit = {lw, top, lw + S(6), bottom};
    const int x0 = lw + S(6);
    int tx = x0 + S(8);
    {
        HDC dc = GetDC(g.hwnd);
        for (int i = 0; i < 3; ++i) {
            int w = TextWidth(dc, kTabNames[i], g.fontBold) + S(28);
            g.rcTabs[i] = {tx, top + S(6), tx + w, top + TabsH()};
            tx += w + S(2);
        }
        ReleaseDC(g.hwnd, dc);
    }
    const int paneTop = top + TabsH() + 1;
    MoveWindow(g.map, x0, paneTop, W - x0, bottom - paneTop, TRUE);
    g.rcBar = {x0, paneTop, W, paneTop + BarH()};
    MoveWindow(g.topList, x0, paneTop + BarH(), W - x0, bottom - paneTop - BarH(), TRUE);
    MoveWindow(g.typeList, x0, paneTop + BarH(), W - x0, bottom - paneTop - BarH(), TRUE);
    MoveWindow(g.overlayR, x0, top, W - x0, bottom - top, TRUE);
    TreeLayoutColumns();
    ListsLayoutColumns();
    UpdateStatusBar();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// ---------- pintado de la ventana principal ----------

void RoundBox(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF border) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

void PaintMain(HDC dc, const RECT& rc) {
    Fill(dc, rc, kWin);
    Fill(dc, {0, ToolH(), rc.right, ToolH() + 1}, kLine2);

    // Píldora del modo
    {
        const bool mft = g.tree ? IsMftTree() : g.elevated;
        const COLORREF bg = mft ? RGB(0xdf, 0xf6, 0xdd) : RGB(0xff, 0xf4, 0xce);
        const COLORREF fg = mft ? RGB(0x0e, 0x6b, 0x0e) : RGB(0x7a, 0x4b, 0x00);
        RECT p = g.rcPill;
        RoundBox(dc, p, p.bottom - p.top, bg, bg);
        RECT t = p;
        t.left += S(12);
        if (mft) {
            PaintText(dc, L"\xE945", {t.left, t.top, t.left + S(16), t.bottom}, DT_CENTER | DT_VCENTER | DT_SINGLELINE, fg, g.fontIconBig);
            t.left += S(20);
        }
        PaintText(dc, PillText(), t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, fg, g.fontBold);
    }

    UpdatePaintBar(dc, ToolH() + 1, rc.right);

    // Separador
    Fill(dc, g.rcSplit, kWin);
    Fill(dc, {g.rcSplit.left, g.rcSplit.top, g.rcSplit.left + 1, g.rcSplit.bottom}, kLine2);
    Fill(dc, {g.rcSplit.right - 1, g.rcSplit.top, g.rcSplit.right, g.rcSplit.bottom}, kLine2);

    // Pestañas
    const int top = TopH();
    const int lineY = top + TabsH();
    Fill(dc, {g.rcSplit.right, lineY, rc.right, lineY + 1}, kLine2);
    for (int i = 0; i < 3; ++i) {
        RECT r = g.rcTabs[i];
        if (i == g.tab) {
            Fill(dc, {r.left, r.top, r.right, r.bottom + 1}, RGB(255, 255, 255));
            Fill(dc, {r.left, r.top, r.left + 1, r.bottom + 1}, kLine2);
            Fill(dc, {r.right - 1, r.top, r.right, r.bottom + 1}, kLine2);
            Fill(dc, {r.left, r.top, r.right, r.top + 1}, kLine2);
        }
        PaintText(dc, kTabNames[i], r, DT_CENTER | DT_VCENTER | DT_SINGLELINE, i == g.tab ? kInk : kSub,
                  i == g.tab ? g.fontBold : g.font);
    }

    // Barra de la pestaña «Ficheros más grandes» o «Por tipo»
    g.rcChipX = {};
    if (g.tab != 0) {
        RECT b = g.rcBar;
        Fill(dc, b, RGB(255, 255, 255));
        Fill(dc, {b.left, b.bottom - 1, b.right, b.bottom}, kLine);
        RECT t = {b.left + S(10), b.top, b.right - S(10), b.bottom - 1};
        std::wstring hint = g.tab == 1 ? L"Doble clic: mostrar en el árbol" : L"Doble clic: ver sus ficheros más grandes";
        const int hw = TextWidth(dc, hint, g.font);
        if (t.right - t.left > hw + S(300)) {
            PaintText(dc, hint, t, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, kSub, g.font);
            t.right -= hw + S(12);
        }
        if (g.tab == 1) {
            std::wstring s = L"Los ficheros más grandes de " + (g.tree ? Where(g.tree->rootPath) : std::wstring(L"…"));
            PaintText(dc, s, t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, kInk, g.font);
            if (g.topExt >= 0 && g.tree) {
                int x = t.left + TextWidth(dc, s, g.font) + S(10);
                std::wstring c = L"Solo " + ExtLabel((uint16_t)g.topExt);
                int cw = TextWidth(dc, c, g.font) + S(40);
                RECT chip = {x, b.top + S(7), x + cw, b.bottom - S(8)};
                if (chip.right < t.right) {
                    RoundBox(dc, chip, chip.bottom - chip.top, kSel, kSelBorder);
                    PaintText(dc, c, {chip.left + S(10), chip.top, chip.right - S(26), chip.bottom},
                              DT_LEFT | DT_VCENTER | DT_SINGLELINE, kInk, g.font);
                    PaintText(dc, L"\xE711", {chip.right - S(26), chip.top, chip.right - S(6), chip.bottom},
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE, kInk, g.fontIcon);
                    g.rcChipX = chip;
                }
            }
        } else {
            PaintText(dc, L"Espacio por extensión", t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, kInk, g.font);
        }
    }
}

// ---------- capa de progreso ----------

void ProgressInfo(std::wstring& title, double& frac, std::wstring& l1, std::wstring& l2) {
    ScanProgress& p = *g.prog;
    const double secs = (GetTickCount64() - g.scanTick) / 1000.0;
    const std::wstring where = Where(g.scanTarget);
    frac = -1;
    if (p.phase == 1) {
        title = L"Sumando y ordenando " + where;
        l1 = FmtNum(p.mft ? p.items.load() : p.done.load()) + L" elementos";
        l2 = FmtSecs(secs);
    } else if (p.mft) {
        title = L"Leyendo la MFT de " + where;
        const uint64_t tot = p.total, done = p.done;
        if (tot) frac = std::min(1.0, double(done) / double(tot));
        l1 = FmtSize(done) + (tot ? L" de " + FmtSize(tot) : L"") + L", " + FmtNum(p.items) + L" registros";
        l2 = FmtSecs(secs);
    } else {
        title = L"Recorriendo las carpetas de " + where + L" con " + std::to_wstring(WalkThreads()) + L" hilos";
        const uint64_t done = p.done;
        if (g.estItems) frac = std::min(0.99, double(done) / double(g.estItems));
        l1 = FmtNum(done) + L" elementos, " + FmtSecs(secs);
        l2 = p.Current();
    }
}

LRESULT CALLBACK OverlayProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC wdc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            HDC dc = CreateCompatibleDC(wdc);
            HBITMAP bm = CreateCompatibleBitmap(wdc, std::max(1L, rc.right), std::max(1L, rc.bottom));
            HGDIOBJ ob = SelectObject(dc, bm);
            if (GetWindowLongPtrW(h, GWLP_USERDATA) == 1) {
                Fill(dc, rc, kWin);
                PaintText(dc, L"El mapa aparece al terminar el escaneo", rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE, kSub, g.font);
            } else {
                Fill(dc, rc, RGB(0xfd, 0xfd, 0xfd));
                if (g.prog) {
                    std::wstring title, l1, l2;
                    double frac;
                    ProgressInfo(title, frac, l1, l2);
                    const int bw = std::min<int>(S(400), rc.right * 86 / 100);
                    const int x = (rc.right - bw) / 2;
                    int y = (rc.bottom - S(96)) / 2;
                    PaintText(dc, title, {x, y, x + bw, y + S(26)}, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, kInk, g.fontBig);
                    y += S(34);
                    RECT track = {x, y, x + bw, y + S(4)};
                    Fill(dc, track, RGB(0xdc, 0xdc, 0xdc));
                    if (frac >= 0) {
                        Fill(dc, {x, y, x + (int)std::lround(bw * frac), y + S(4)}, kAccent);
                    } else {
                        const double t = std::fmod((GetTickCount64() - g.scanTick) / 1400.0, 1.0);
                        int a = x + (int)std::lround(bw * (t * 1.3 - 0.3)), b = a + (int)std::lround(bw * 0.3);
                        Fill(dc, {std::max(a, x), y, std::min(b, x + bw), y + S(4)}, kAccent);
                    }
                    y += S(12);
                    PaintText(dc, l1, {x, y, x + bw, y + S(22)}, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, kSub, g.font);
                    y += S(22);
                    PaintText(dc, l2, {x, y, x + bw, y + S(22)}, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS, kSub, g.font);
                }
            }
            BitBlt(wdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, ob);
            DeleteObject(bm);
            DeleteDC(dc);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_APPSTARTING));
            return TRUE;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void ShowOverlays(bool on) {
    for (HWND o : {g.overlay, g.overlayR}) {
        if (on) SetWindowPos(o, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        else ShowWindow(o, SW_HIDE);
    }
}

// ---------- fin de los escaneos ----------

void OnScanDone(ScanResult* raw) {
    std::unique_ptr<ScanResult> r(raw);
    const bool cancelled = g.prog && g.prog->cancel;
    g.scanning = false;
    g.prog.reset();
    KillTimer(g.hwnd, kTimerProgress);
    ShowOverlays(false);
    UpdateButtons();
    if (g.openCleanAfterScan) {
        g.openCleanAfterScan = false;
        PostMessageW(g.hwnd, WM_COMMAND, ID_CLEAN, 0);
    }
    if (!r->tree) {
        if (cancelled) SetStatus(g.tree ? L"Escaneo cancelado. Se mantiene el resultado anterior." : L"Escaneo cancelado.");
        else SetStatus(L"No se ha podido escanear " + r->target + L": " + r->err);
        if (!g.tree) ShowWindow(g.overlayR, SW_SHOW);
        return;
    }
    g.tree = std::move(r->tree);
    g.gen++;
    g.target = g.tree->rootPath;
    g.subQueue.clear();
    g.extIcon.assign(g.tree->extNames.size(), -2);
    {
        SHFILEINFOW sfi{};
        g.iconDrive = -1;
        if (g.tree->isVolume && SHGetFileInfoW(g.target.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX | SHGFI_SMALLICON))
            g.iconDrive = sfi.iIcon;
    }
    if (g.sortKey != SortKey::Size || g.sortAsc) g.tree->SortAll(g.sortKey, g.sortAsc);
    g.tree->nodes[0].flags |= NF_OPEN;
    g.sel = 0;
    g.topExt = -1;
    g.vol = GetVolInfo(VolumeRootOf(g.target));
    TreeRebuildRows();
    TreeSyncSelection(true);
    ListsRefresh();
    MapReset();
    UpdateTitle();
    FillCombo();

    std::wstring msg;
    const std::wstring& m = g.tree->method;
    if (m.find(L"falló") != std::wstring::npos) msg = L"No se ha podido leer la MFT; se ha escaneado en modo normal. " + m;
    else if (IsMftTree()) msg = L"Escaneo terminado leyendo la MFT en " + FmtSecs(g.tree->seconds) + L".";
    else if (!g.elevated && g.tree->isVolume)
        msg = L"Escaneo terminado en modo normal: hay carpetas sin acceso y más espacio sin contabilizar.";
    else msg = L"Escaneo terminado en " + FmtSecs(g.tree->seconds) + L".";
    if (!g.subDoneMsg.empty()) {  // el limpiador ha pedido reescanear la raíz: se enseña su resultado
        msg = g.subDoneMsg;
        g.subDoneMsg.clear();
    }
    if (!g.noteAfterScan.empty()) {
        msg += L" " + g.noteAfterScan;
        g.noteAfterScan.clear();
    }
    SetStatus(msg);
    Layout();
    SetFocus(g.list);
}

void OnSubDone(SubResult* raw) {
    std::unique_ptr<SubResult> r(raw);
    g.subScanning = false;
    if (r->gen == g.gen && Live(r->node) && r->tree) {
        Tree& t = *g.tree;
        const std::wstring path = t.Path(r->node);
        const uint64_t before = t.nodes[r->node].size;
        const size_t firstNew = t.nodes.size();
        t.Graft(r->node, std::move(*r->tree));
        if (g.sortKey != SortKey::Size || g.sortAsc) {
            for (size_t i = firstNew; i < t.nodes.size(); ++i)
                if (t.nodes[i].count > 1) t.SortKids((uint32_t)i, g.sortKey, g.sortAsc);
            t.SortKids(r->node, g.sortKey, g.sortAsc);
        }
        for (uint32_t q = t.nodes[r->node].parent; q != NONE; q = t.nodes[q].parent) t.SortKids(q, g.sortKey, g.sortAsc);
        RefreshVolume();
        OnTreeChanged();
        const uint64_t after = t.nodes[r->node].size;
        if (r->node != t.bin && g.subDoneMsg.empty())
            SetStatus(L"Reescaneada " + path + L": " + FmtSize(after) +
                      (after == before ? L", sin cambios." : L" (antes " + FmtSize(before) + L")."));
    } else if (!r->tree && r->gen == g.gen) {
        SetStatus(L"No se ha podido reescanear: " + r->err);
    }
    if (!g.subQueue.empty()) {
        uint32_t n = g.subQueue.front();
        g.subQueue.erase(g.subQueue.begin());
        StartSubScan(n);
    } else if (!g.subDoneMsg.empty()) {
        SetStatus(g.subDoneMsg);
        g.subDoneMsg.clear();
    }
}

// ---------- ratón en la ventana principal ----------

void OnLButtonDown(POINT pt) {
    if (PtInRect(&g.rcSplit, pt)) {
        g.dragging = true;
        SetCapture(g.hwnd);
        return;
    }
    for (int i = 0; i < 3; ++i)
        if (PtInRect(&g.rcTabs[i], pt)) {
            ShowTab(i);
            return;
        }
    if (g.tab == 1 && PtInRect(&g.rcChipX, pt)) {
        g.topExt = -1;
        ListsRefreshTop();
        InvalidateRect(g.hwnd, &g.rcBar, FALSE);
    }
}

void OnContextMenu(HWND from, POINT pt) {
    if (!g.tree || (from != g.list && from != g.topList)) return;
    uint32_t node = NONE;
    if (pt.x == -1 && pt.y == -1) {
        node = FocusNodeOf(from);
        int i = ListView_GetNextItem(from, -1, LVNI_FOCUSED);
        RECT r{};
        if (i >= 0 && ListView_GetItemRect(from, i, &r, LVIR_BOUNDS)) pt = {r.left + S(40), r.bottom};
        else pt = {S(40), S(40)};
        ClientToScreen(from, &pt);
    } else {
        node = from == g.list ? TreeNodeAt(pt) : ListsNodeAt(from, pt);
    }
    if (node != NONE) ShowNodeMenu(node, pt);
}

LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_SIZE:
            Layout();
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mm = (MINMAXINFO*)lp;
            mm->ptMinTrackSize = {S(860), S(520)};
            return 0;
        }
        case WM_DPICHANGED: {
            g.dpi = HIWORD(wp);
            CreateFonts();
            ApplyFonts();
            for (HWND lv : {g.list, g.topList, g.typeList}) NudgeRowHeight(lv);
            MapDpiChanged();
            const RECT* r = (const RECT*)lp;
            SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            Layout();
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC wdc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            HDC dc = CreateCompatibleDC(wdc);
            HBITMAP bm = CreateCompatibleBitmap(wdc, std::max(1L, rc.right), std::max(1L, rc.bottom));
            HGDIOBJ ob = SelectObject(dc, bm);
            PaintMain(dc, rc);
            BitBlt(wdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, ob);
            DeleteObject(bm);
            DeleteDC(dc);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_CTLCOLORBTN:
        case WM_CTLCOLORSTATIC:
            if (HBRUSH br = UpdateBarBrush((HWND)lp)) return (LRESULT)br;
            SetBkColor((HDC)wp, kWin);
            return (LRESULT)gWinBrush;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case ID_SCAN: {
                    if (g.scanning) break;
                    std::wstring d = ComboDrive();
                    if (!g.target.empty() && (d.empty() || _wcsicmp(VolumeRootOf(g.target).c_str(), d.c_str()) == 0))
                        StartScan(g.target);
                    else if (!d.empty()) StartScan(d);
                    break;
                }
                case ID_PICK: PickFolder(); break;
                case ID_CLEAN: CleanOpen(); break;
                case ID_MORE: UpdateShowMenu(); break;
                case ID_UPD_NOTES:
                case ID_UPD_GO:
                case ID_UPD_HIDE: UpdateOnCommand(LOWORD(wp)); break;
                case ID_CANCEL:
                    if (g.scanning && g.prog) {
                        g.prog->cancel = true;
                        SetStatus(L"Cancelando…");
                    }
                    break;
                case ID_ELEV:
                    if (RelaunchElevated(g.target.empty() ? ComboDrive() : g.target)) DestroyWindow(h);
                    else if (GetLastError() == ERROR_CANCELLED) SetStatus(L"Sigues en modo normal: las carpetas protegidas salen como «sin acceso».");
                    break;
                case ID_COMBO:
                    if (HIWORD(wp) == CBN_SELENDOK && !g.scanning) {
                        // se lee la selección después de que el combo la aplique
                        PostMessageW(h, WM_COMMAND, MAKEWPARAM(ID_COMBO, 0xFFFF), 0);
                    } else if (HIWORD(wp) == 0xFFFF && !g.scanning) {
                        std::wstring d = ComboDrive();
                        if (!d.empty() && _wcsicmp(d.c_str(), g.target.c_str()) != 0) StartScan(d);
                    }
                    break;
            }
            return 0;
        case WM_NOTIFY: {
            NMHDR* nm = (NMHDR*)lp;
            if (nm->hwndFrom == g.list) return TreeNotify(nm);
            if (nm->hwndFrom == g.topList || nm->hwndFrom == g.typeList) return ListsNotify(nm);
            break;
        }
        case WM_MEASUREITEM: {
            auto* mi = (MEASUREITEMSTRUCT*)lp;
            if (mi->CtlType == ODT_LISTVIEW) {
                mi->itemHeight = S(24);
                return TRUE;
            }
            break;
        }
        case WM_DRAWITEM: {
            auto* d = (const DRAWITEMSTRUCT*)lp;
            if (d->hwndItem == g.list) TreeDrawItem(d);
            else if (d->hwndItem == g.topList || d->hwndItem == g.typeList) ListsDrawItem(d);
            else if (d->hwndItem == g.status) {
                RECT r = d->rcItem;
                SetBkMode(d->hDC, TRANSPARENT);
                if (g.vol.ok && g.vol.total) {
                    const uint64_t used = g.vol.total - g.vol.free;
                    const double u = double(used) / double(g.vol.total);
                    std::wstring s = L"Usado " + FmtSize(used) + L", libre " + FmtSize(g.vol.free);
                    RECT tr = {r.left + S(6), r.top, r.right - S(84), r.bottom};
                    PaintText(d->hDC, s, tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, kSub, g.font);
                    const int bx = r.right - S(80), by = (r.top + r.bottom) / 2 - S(4);
                    Fill(d->hDC, {bx, by, bx + S(72), by + S(8)}, RGB(0xe0, 0xe0, 0xe0));
                    Fill(d->hDC, {bx, by, bx + (int)std::lround(S(72) * u), by + S(8)},
                         u > 0.9 ? RGB(0xd0, 0x2a, 0x2a) : RGB(0x1e, 0x88, 0xd1));
                }
            }
            return TRUE;
        }
        case WM_CONTEXTMENU:
            OnContextMenu((HWND)wp, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            return 0;
        case WM_LBUTTONDOWN:
            OnLButtonDown({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            return 0;
        case WM_MOUSEMOVE:
            if (g.dragging) {
                RECT rc;
                GetClientRect(h, &rc);
                if (rc.right > 0) g.splitFrac = std::clamp((GET_X_LPARAM(lp) - S(3)) / double(rc.right), 0.2, 0.8);
                Layout();
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            if (g.dragging) {
                g.dragging = false;
                if (m == WM_LBUTTONUP) ReleaseCapture();
            }
            return 0;
        case WM_SETCURSOR:
            if ((HWND)wp == h && LOWORD(lp) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(h, &pt);
                if (PtInRect(&g.rcSplit, pt) || g.dragging) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return TRUE;
                }
                bool hand = g.tab == 1 && PtInRect(&g.rcChipX, pt);
                for (int i = 0; i < 3; ++i) hand |= i != g.tab && PtInRect(&g.rcTabs[i], pt);
                if (hand) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            break;
        case WM_TIMER:
            if (wp == kTimerProgress) InvalidateRect(g.overlay, nullptr, FALSE);
            return 0;
        case WM_APP_SCANDONE:
            OnScanDone((ScanResult*)lp);
            return 0;
        case WM_APP_SUBDONE:
            OnSubDone((SubResult*)lp);
            return 0;
        case WM_APP_UPDCHECK:
            UpdateOnCheckDone(wp, lp);
            return 0;
        case WM_DESTROY:
            if (g.prog) g.prog->cancel = true;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

}  // namespace

// ---------- utilidades de dibujo ----------

void Fill(HDC dc, const RECT& r, COLORREF c) {
    SetDCBrushColor(dc, c);
    ::FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

void Frame(HDC dc, const RECT& r, COLORREF c) {
    SetDCBrushColor(dc, c);
    ::FrameRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

void PaintText(HDC dc, const std::wstring& s, RECT rc, UINT fmt, COLORREF color, HFONT font) {
    HGDIOBJ of = SelectObject(dc, font ? font : g.font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, s.c_str(), (int)s.size(), &rc, fmt | DT_NOPREFIX);
    SelectObject(dc, of);
}

int TextWidth(HDC dc, const std::wstring& s, HFONT font) {
    HGDIOBJ of = SelectObject(dc, font ? font : g.font);
    SIZE sz{};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    SelectObject(dc, of);
    return sz.cx;
}

// ---------- API ----------

void SetStatus(const std::wstring& msg) {
    g.statusMsg = msg;
    if (g.status) SendMessageW(g.status, SB_SETTEXTW, 0, (LPARAM)g.statusMsg.c_str());
}

void UpdateStatusBar() {
    if (!g.status) return;
    RECT rc;
    GetClientRect(g.status, &rc);
    HDC dc = GetDC(g.status);
    std::wstring items = g.tree ? FmtNum(g.tree->Items()) + L" elementos" : L"";
    std::wstring time = g.tree ? L"Escaneado en " + FmtSecs(g.tree->seconds) : L"";
    std::wstring mode = g.tree ? (IsMftTree() ? L"MFT" : L"Modo normal") : L"";
    std::wstring vol = g.vol.ok ? L"Usado " + FmtSize(g.vol.total - g.vol.free) + L", libre " + FmtSize(g.vol.free) : L"";
    int w4 = TextWidth(dc, vol, g.font) + S(110);
    int w3 = TextWidth(dc, mode, g.font) + S(24);
    int w2 = TextWidth(dc, time, g.font) + S(24);
    int w1 = TextWidth(dc, items, g.font) + S(24);
    ReleaseDC(g.status, dc);
    int right = rc.right;
    int edges[5];
    edges[4] = -1;
    edges[3] = right - w4;
    edges[2] = edges[3] - w3;
    edges[1] = edges[2] - w2;
    edges[0] = std::max<int>(S(100), edges[1] - w1);
    SendMessageW(g.status, SB_SETPARTS, 5, (LPARAM)edges);
    SendMessageW(g.status, SB_SETTEXTW, 0, (LPARAM)g.statusMsg.c_str());
    SendMessageW(g.status, SB_SETTEXTW, 1, (LPARAM)items.c_str());
    SendMessageW(g.status, SB_SETTEXTW, 2, (LPARAM)time.c_str());
    SendMessageW(g.status, SB_SETTEXTW, 3, (LPARAM)mode.c_str());
    SendMessageW(g.status, SB_SETTEXTW, 4 | SBT_OWNERDRAW, 0);
}

void RefreshVolume() {
    g.vol = GetVolInfo(VolumeRootOf(g.target));
    if (g.tree && g.tree->isVolume && g.vol.ok) {
        g.tree->volTotal = g.vol.total;
        g.tree->volUsed = g.vol.total - g.vol.free;
        g.tree->UpdateUnaccounted();
    }
}

void StartScan(const std::wstring& target0) {
    if (g.scanning || target0.empty()) return;
    const std::wstring target = NormalizeTarget(target0);
    g.scanning = true;
    g.prog = std::make_shared<ScanProgress>();
    g.scanTarget = target;
    g.scanTick = GetTickCount64();
    g.estItems = g.tree && _wcsicmp(g.tree->rootPath.c_str(), target.c_str()) == 0 ? g.tree->Items() : 0;
    g.subQueue.clear();
    auto prog = g.prog;
    HWND hwnd = g.hwnd;
    const ScanMode mode = g.forceMode;
    std::thread([prog, hwnd, mode, target] {
        auto* r = new ScanResult;
        r->target = target;
        r->tree = Scan(target, mode, *prog, r->err);
        r->cancelled = prog->cancel;
        if (!PostMessageW(hwnd, WM_APP_SCANDONE, 0, (LPARAM)r)) delete r;
    }).detach();
    UpdateButtons();
    ShowOverlays(true);
    SetTimer(g.hwnd, kTimerProgress, 100, nullptr);
    SetStatus(L"Escaneando " + target + L"…");
}

void StartSubScan(uint32_t node) {
    if (!Live(node)) return;
    if (node == 0) {
        StartScan(g.target);
        return;
    }
    if (g.scanning || g.subScanning) {
        if (std::find(g.subQueue.begin(), g.subQueue.end(), node) == g.subQueue.end()) g.subQueue.push_back(node);
        return;
    }
    g.subScanning = true;
    const std::wstring path = g.tree->Path(node);
    const uint64_t gen = g.gen;
    HWND hwnd = g.hwnd;
    if (node != g.tree->bin) SetStatus(L"Reescaneando " + path + L"…");
    std::thread([path, gen, node, hwnd] {
        auto* r = new SubResult;
        r->node = node;
        r->gen = gen;
        ScanProgress p;
        r->tree = ScanWalk(path, p, r->err);
        if (r->tree) {
            r->tree->isVolume = false;
            r->tree->Finalize();
        }
        if (!PostMessageW(hwnd, WM_APP_SUBDONE, 0, (LPARAM)r)) delete r;
    }).detach();
}

void OnTreeChanged() {
    if (!g.tree) return;
    while (g.sel != NONE && !Live(g.sel)) g.sel = g.tree->nodes[g.sel].parent;
    if (g.sel == NONE) g.sel = 0;
    TreeRebuildRows();
    TreeSyncSelection(false);
    ListsRefresh();
    MapRefresh();
    UpdateStatusBar();
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

void SelectNode(uint32_t node, bool reveal) {
    if (!Live(node)) return;
    g.sel = node;
    if (reveal) {
        bool changed = false;
        for (uint32_t q = g.tree->nodes[node].parent; q != NONE; q = g.tree->nodes[q].parent)
            if (!(g.tree->nodes[q].flags & NF_OPEN)) {
                g.tree->nodes[q].flags |= NF_OPEN;
                changed = true;
            }
        if (changed) TreeRebuildRows();
    }
    TreeSyncSelection(true);
    MapSelChanged();
    SetStatus(Explain(node));
}

void ShowTab(int t) {
    g.tab = std::clamp(t, 0, 2);
    ShowWindow(g.map, g.tab == 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(g.topList, g.tab == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(g.typeList, g.tab == 2 ? SW_SHOW : SW_HIDE);
    if (g.scanning || !g.tree) SetWindowPos(g.overlayR, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    InvalidateRect(g.hwnd, nullptr, FALSE);
}

// Si el programa corre dentro de un paquete MSIX (la versión de la Store), su entrada en Aplicaciones:
// «shell:AppsFolder\<familia>!MyFolderSize». Vacío si no está empaquetado.
static std::wstring PackagedApp() {
    UINT32 n = 0;
    if (GetCurrentPackageFamilyName(&n, nullptr) != ERROR_INSUFFICIENT_BUFFER || !n) return L"";
    std::wstring pfn(n, L'\0');
    if (GetCurrentPackageFamilyName(&n, pfn.data()) != ERROR_SUCCESS) return L"";
    pfn.resize(wcslen(pfn.c_str()));
    return L"shell:AppsFolder\\" + pfn + L"!MyFolderSize";
}

bool RelaunchElevated(const std::wstring& target, const std::wstring& extra) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring t = target;
    if (!t.empty() && t.back() == L'\\') t += L'\\';  // que la barra final no escape la comilla
    std::wstring params = L"--elevated";
    if (!t.empty()) params += L" --scan \"" + t + L"\"";
    if (!extra.empty()) params += L" " + extra;
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.lpVerb = L"runas";
    sei.lpParameters = params.c_str();
    sei.hwnd = g.hwnd;
    sei.nShow = SW_SHOWNORMAL;
    // Empaquetado: se relanza por su entrada de aplicación, como «Ejecutar como administrador» en Inicio,
    // para que siga dentro del paquete. Si eso falla (y no es que el usuario haya dicho que no), por la ruta del .exe.
    const std::wstring app = PackagedApp();
    if (!app.empty()) {
        sei.lpFile = app.c_str();
        if (ShellExecuteExW(&sei)) return true;
        if (GetLastError() == ERROR_CANCELLED) return false;
    }
    sei.lpFile = exe;
    return ShellExecuteExW(&sei) != FALSE;
}

int IconFor(uint32_t node) {
    if (!g.tree) return -1;
    const Node& n = g.tree->nodes[node];
    if (n.flags & NF_UNACC) return -1;
    if (node == 0) return g.tree->isVolume && g.iconDrive >= 0 ? g.iconDrive : g.iconFolder;
    if (n.isDir()) return g.iconFolder;
    if (n.flags & NF_META) return g.iconFile;
    if (n.ext >= g.extIcon.size()) g.extIcon.resize(g.tree->extNames.size(), -2);
    int& ic = g.extIcon[n.ext];
    if (ic == -2) {
        SHFILEINFOW sfi{};
        std::wstring fake = L"x." + g.tree->extNames[n.ext];
        ic = SHGetFileInfoW(fake.c_str(), FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                            SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON)
                 ? sfi.iIcon
                 : g.iconFile;
    }
    return ic;
}

std::wstring DisplayName(uint32_t node) {
    if (!g.tree) return L"";
    if (node == 0) return g.tree->rootPath;
    return std::wstring(g.tree->Name(node));
}

std::wstring Explain(uint32_t node) {
    if (!Live(node)) return L"";
    const Node& n = g.tree->nodes[node];
    if (n.flags & NF_UNACC)
        return L"Espacio no contabilizado: lo que Windows da como usado y no está en ningún fichero leído "
               L"(instantáneas, metadatos de NTFS y carpetas sin acceso).";
    if (n.flags & NF_ORPHANS) return L"Registros de la MFT cuya carpeta ya no existe.";
    std::wstring p = g.tree->Path(node);
    if (n.flags & NF_DENIED)
        return p + (g.elevated ? L"  ·  sin acceso" : L"  ·  sin acceso: reinicia como administrador para ver dentro");
    if (n.flags & NF_LINK) return p + L"  ·  enlace a otra carpeta: no se sigue, su contenido cuenta en su destino";
    if (n.flags & NF_HARDLINK) return p + L"  ·  enlace duro: su tamaño ya cuenta en otro nombre del mismo fichero";
    if (n.flags & NF_META) return p + L"  ·  metafichero de NTFS";
    return p;
}

HWND CreateMainWindow(HINSTANCE inst, const std::wstring& target, const std::wstring& startMsg) {
    gWinBrush = CreateSolidBrush(kWin);
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = MainProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, L"IDI_APP");
    wc.hIconSm = (HICON)LoadImageW(inst, L"IDI_APP", IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kMainClass;
    RegisterClassExW(&wc);
    WNDCLASSEXW oc{sizeof(oc)};
    oc.lpfnWndProc = OverlayProc;
    oc.hInstance = inst;
    oc.hCursor = LoadCursorW(nullptr, IDC_APPSTARTING);
    oc.lpszClassName = kOverlayClass;
    RegisterClassExW(&oc);
    MapRegister(inst);

    // Tamaño inicial: el 84 % del área de trabajo del monitor del ratón
    POINT cur;
    GetCursorPos(&cur);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cur, MONITOR_DEFAULTTOPRIMARY), &mi);
    const RECT wa = mi.rcWork;
    const int ww = (wa.right - wa.left) * 84 / 100, wh = (wa.bottom - wa.top) * 86 / 100;
    HWND h = CreateWindowExW(WS_EX_CONTROLPARENT, kMainClass, L"MyFolderSize", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             wa.left + (wa.right - wa.left - ww) / 2, wa.top + (wa.bottom - wa.top - wh) / 2, ww, wh,
                             nullptr, nullptr, inst, nullptr);
    if (!h) return nullptr;
    g.hwnd = h;
    g.dpi = GetDpiForWindow(h);
    CreateFonts();
    InitIcons();

    auto button = [&](int id, const wchar_t* text, DWORD style) {
        return CreateWindowExW(0, WC_BUTTONW, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | style, 0, 0, 10, 10, h,
                               (HMENU)(INT_PTR)id, inst, nullptr);
    };
    g.combo = CreateWindowExW(0, WC_COMBOBOXW, nullptr, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                              0, 0, 10, 200, h, (HMENU)(INT_PTR)ID_COMBO, inst, nullptr);
    g.btnScan = button(ID_SCAN, L"Escanear", BS_DEFPUSHBUTTON);
    g.btnPick = button(ID_PICK, L"Elegir carpeta…", BS_PUSHBUTTON);
    g.btnCancel = button(ID_CANCEL, L"Cancelar", BS_PUSHBUTTON);
    g.btnClean = button(ID_CLEAN, L"Liberar espacio…", BS_PUSHBUTTON);
    g.btnElev = button(ID_ELEV, L"Reiniciar como admin", BS_PUSHBUTTON);
    Button_SetElevationRequiredState(g.btnElev, TRUE);
    g.btnMore = button(ID_MORE, L"\xE712", BS_PUSHBUTTON);
    UpdateCreate();
    {
        TOOLINFOW ti{sizeof(ti)};
        HWND tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, h, nullptr,
                                   inst, nullptr);
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd = h;
        ti.uId = (UINT_PTR)g.btnMore;
        ti.lpszText = (LPWSTR)L"Más opciones: actualizaciones, novedades, acerca de";
        SendMessageW(tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
        ti.uId = (UINT_PTR)g.btnUpdHide;
        ti.lpszText = (LPWSTR)L"Ocultar hasta la próxima versión";
        SendMessageW(tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }

    TreeCreate();
    g.map = MapCreate(h);
    ListsCreate();
    g.status = CreateWindowExW(0, STATUSCLASSNAMEW, nullptr, WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, h,
                               (HMENU)(INT_PTR)ID_STATUS, inst, nullptr);
    g.overlay = CreateWindowExW(0, kOverlayClass, nullptr, WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 10, 10, h, nullptr, inst, nullptr);
    g.overlayR = CreateWindowExW(0, kOverlayClass, nullptr, WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 10, 10, h, nullptr, inst, nullptr);
    SetWindowLongPtrW(g.overlayR, GWLP_USERDATA, 1);
    ApplyFonts();

    g.target = target;
    g.vol = GetVolInfo(VolumeRootOf(target));
    FillCombo();
    UpdateTitle();
    UpdateButtons();
    ShowTab(0);
    Layout();
    UpdateStatusBar();
    ShowWindow(h, SW_SHOWNORMAL);
    UpdateWindow(h);
    StartScan(target);
    if (!startMsg.empty()) SetStatus(startMsg);
    SetFocus(g.list);
    return h;
}
