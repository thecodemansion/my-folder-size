// Interfaz de las actualizaciones: el menú ⋯, el aviso de versión nueva bajo la barra y los diálogos.
#include "ui.h"
#include "update.h"
#include "version.h"
#include <shellapi.h>
#include <memory>
#include <thread>

namespace {

ReleaseInfo gNew;        // la versión nueva encontrada (gNew.ok si la hay)
bool gBar = false;       // aviso visible
bool gChecking = false;
HBRUSH gBarBrush;
constexpr COLORREF kBarBg = RGB(0xea, 0xf3, 0xfc);
const wchar_t* kRepoUrl = L"https://github.com/" MFS_REPO_W;
enum { MENU_CHECK = 1, MENU_NOTES, MENU_AUTO, MENU_ABOUT, MENU_UPDATE };
enum { BTN_GO = 100, BTN_CHECK, BTN_PAGE };

std::wstring BuildDate() {  // __DATE__ = «Dec  9 2026»
    static const char* mon = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char* d = __DATE__;
    int m = 1;
    for (int i = 0; i < 12; ++i)
        if (strncmp(d, mon + i * 3, 3) == 0) m = i + 1;
    wchar_t b[32];
    swprintf_s(b, L"%02d/%02d/%.4hs", atoi(d + 4), m, d + 7);
    return b;
}

HRESULT CALLBACK LinkCallback(HWND h, UINT n, WPARAM, LPARAM lp, LONG_PTR) {
    if (n == TDN_HYPERLINK_CLICKED) ShellExecuteW(h, L"open", (LPCWSTR)lp, nullptr, nullptr, SW_SHOWNORMAL);
    return S_OK;
}

struct Btn {
    int id;
    std::wstring text;
};

// Diálogo de tareas con el icono del programa (o uno de los de Windows) y botones propios.
int Ask(const std::wstring& main, const std::wstring& content, const std::wstring& footer, const std::vector<Btn>& btns,
        DWORD common, int def, PCWSTR stdIcon = nullptr) {
    std::vector<TASKDIALOG_BUTTON> tb;
    for (const Btn& b : btns) tb.push_back({b.id, b.text.c_str()});
    TASKDIALOGCONFIG tc{sizeof(tc)};
    tc.hwndParent = g.hwnd;
    tc.hInstance = g.inst;
    tc.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_ENABLE_HYPERLINKS;
    tc.pszWindowTitle = L"MyFolderSize";
    HICON ico = nullptr;
    if (stdIcon) {
        tc.pszMainIcon = stdIcon;
    } else {
        ico = (HICON)LoadImageW(g.inst, L"IDI_APP", IMAGE_ICON, S(32), S(32), 0);
        tc.dwFlags |= TDF_USE_HICON_MAIN;
        tc.hMainIcon = ico;
    }
    tc.pszMainInstruction = main.c_str();
    tc.pszContent = content.empty() ? nullptr : content.c_str();
    tc.pszFooter = footer.empty() ? nullptr : footer.c_str();
    tc.dwCommonButtons = common;
    tc.cButtons = (UINT)tb.size();
    tc.pButtons = tb.empty() ? nullptr : tb.data();
    tc.nDefaultButton = def;
    tc.pfCallback = LinkCallback;
    int pressed = IDCANCEL;
    if (FAILED(TaskDialogIndirect(&tc, &pressed, nullptr, nullptr))) pressed = IDCANCEL;
    if (ico) DestroyIcon(ico);
    return pressed;
}

// Las notas de la versión nueva, cortas: el diálogo no debe pasar de media pantalla.
std::wstring NewNotes() {
    std::wstring n = NotesToText(gNew.notes);
    if (n.empty()) return L"La versión no trae notas: están en su página de GitHub.";
    for (wchar_t& c : n)
        if (c == L'<') c = L'‹';  // que el texto de la versión no pueda meter enlaces en el diálogo
    size_t lines = 0, cut = std::wstring::npos;
    for (size_t i = 0; i < n.size(); ++i)
        if (n[i] == L'\n' && (++lines >= 14 || i > 1200)) {
            cut = i;
            break;
        }
    if (cut != std::wstring::npos) n = n.substr(0, cut) + L"\n…\nEl resto está en la página de la versión, en GitHub.";
    return n;
}

void Relayout() { SendMessageW(g.hwnd, WM_SIZE, 0, 0); }

void ShowBar(bool on) {
    if (gBar == on) return;
    gBar = on;
    for (HWND b : {g.btnUpdNotes, g.btnUpdGo, g.btnUpdHide}) ShowWindow(b, on ? SW_SHOW : SW_HIDE);
    Relayout();
}

// ---------- descargar e instalar ----------

struct RunCtx {
    std::shared_ptr<DownloadState> st;
    int result = 0;  // 0 cancelado, 1 descargado y comprobado, 2 error
    int phase = -1;
};

HRESULT CALLBACK RunCallback(HWND h, UINT n, WPARAM wp, LPARAM, LONG_PTR ref) {
    RunCtx& c = *(RunCtx*)ref;
    switch (n) {
        case TDN_CREATED:
            SendMessageW(h, TDM_SET_PROGRESS_BAR_RANGE, 0, MAKELPARAM(0, 1000));
            break;
        case TDN_TIMER: {
            const int ph = c.st->phase;
            if (ph == 0) {
                const uint64_t done = c.st->done, tot = c.st->total;
                const std::wstring t = L"MyFolderSize " + gNew.version + L"\n" + FmtSize(done) + (tot ? L" de " + FmtSize(tot) : L"");
                SendMessageW(h, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, (LPARAM)t.c_str());
                SendMessageW(h, TDM_SET_PROGRESS_BAR_POS, tot ? (WPARAM)(done * 850 / tot) : 0, 0);
            } else if (ph == 1 && c.phase != 1) {
                SendMessageW(h, TDM_SET_ELEMENT_TEXT, TDE_MAIN_INSTRUCTION, (LPARAM)L"Comprobando el fichero…");
                SendMessageW(h, TDM_SET_ELEMENT_TEXT, TDE_CONTENT,
                             (LPARAM)(L"MyFolderSize " + gNew.version + L"\nSe compara su huella SHA-256 con la publicada en GitHub.").c_str());
                SendMessageW(h, TDM_SET_PROGRESS_BAR_POS, 920, 0);
            } else if (ph == 2 && c.result == 0) {
                c.result = 1;
                SendMessageW(h, TDM_SET_ELEMENT_TEXT, TDE_MAIN_INSTRUCTION, (LPARAM)L"Instalando…");
                SendMessageW(h, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, (LPARAM)L"Se cambia el programa y se vuelve a abrir. Es un momento.");
                SendMessageW(h, TDM_SET_PROGRESS_BAR_POS, 1000, 0);
                SendMessageW(h, TDM_CLICK_BUTTON, IDCANCEL, 0);
            } else if (ph >= 3 && c.result == 0) {
                c.result = 2;
                SendMessageW(h, TDM_CLICK_BUTTON, IDCANCEL, 0);
            }
            c.phase = ph;
            break;
        }
        case TDN_BUTTON_CLICKED:
            if (wp == IDCANCEL && c.result == 0) c.st->cancel = true;
            break;
    }
    return S_OK;
}

void Failed(const std::wstring& what, const std::wstring& err) {
    std::vector<Btn> b;
    if (!gNew.pageUrl.empty()) b.push_back({BTN_PAGE, L"Abrir la página de la versión"});
    if (Ask(what, err, L"", b, TDCBF_CLOSE_BUTTON, IDCLOSE, TD_ERROR_ICON) == BTN_PAGE)
        ShellExecuteW(g.hwnd, L"open", gNew.pageUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void RunUpdate() {
    if (!gNew.ok) return;
    RunCtx ctx;
    ctx.st = std::make_shared<DownloadState>();
    {
        auto st = ctx.st;
        ReleaseInfo rel = gNew;
        std::thread([st, rel] { DownloadUpdate(rel, *st); }).detach();
    }
    const std::wstring content = L"MyFolderSize " + gNew.version + L"\n" + FmtSize(0) + L" de " + FmtSize(gNew.size);
    TASKDIALOGCONFIG tc{sizeof(tc)};
    tc.hwndParent = g.hwnd;
    tc.hInstance = g.inst;
    tc.dwFlags = TDF_SHOW_PROGRESS_BAR | TDF_CALLBACK_TIMER | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_ALLOW_DIALOG_CANCELLATION;
    tc.pszWindowTitle = L"MyFolderSize";
    HICON ico = (HICON)LoadImageW(g.inst, L"IDI_APP", IMAGE_ICON, S(32), S(32), 0);
    tc.dwFlags |= TDF_USE_HICON_MAIN;
    tc.hMainIcon = ico;
    tc.pszMainInstruction = L"Descargando la actualización…";
    tc.pszContent = content.c_str();
    tc.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    tc.pfCallback = RunCallback;
    tc.lpCallbackData = (LONG_PTR)&ctx;
    TaskDialogIndirect(&tc, nullptr, nullptr, nullptr);
    if (ico) DestroyIcon(ico);

    if (ctx.result == 0) {
        ctx.st->cancel = true;
        SetStatus(L"Actualización cancelada. Sigues con la " MFS_VERSION_W L".");
        return;
    }
    if (ctx.result == 2) {
        Failed(L"No se ha podido actualizar", ctx.st->err);
        return;
    }
    std::wstring err;
    if (!InstallUpdate(ctx.st->file, err)) {
        DeleteFileW(ctx.st->file.c_str());
        Failed(L"No se ha podido instalar la versión " + gNew.version, err);
        return;
    }
    std::wstring args = L"--updated --elevated";
    if (!g.target.empty()) {
        std::wstring t = g.target;
        if (t.back() == L'\\') t += L'\\';  // que la barra final no escape la comilla
        args += L" --scan \"" + t + L"\"";
    }
    if (!RelaunchUpdated(args)) {
        Ask(L"Ya tienes la versión " + gNew.version, L"No se ha podido volver a abrir sola: cierra esta ventana y ábrela otra vez.", L"", {},
            TDCBF_CLOSE_BUTTON, IDCLOSE, TD_INFORMATION_ICON);
        return;
    }
    DestroyWindow(g.hwnd);
}

void Offer() {
    if (!gNew.ok) return;
    std::wstring meta = (gNew.date.empty() ? L"" : L"Publicada el " + gNew.date + L" · ") + (gNew.size ? FmtSize(gNew.size) + L" · " : L"") +
                        L"tienes la " MFS_VERSION_W;
    const int r = Ask(L"MyFolderSize " + gNew.version + L" ya está disponible", meta + L"\n\n" + NewNotes(),
                      L"Se descarga de GitHub, se comprueba que es exactamente el fichero publicado y MyFolderSize se reinicia solo. "
                      L"No hay que instalar nada.",
                      {{BTN_GO, L"Actualizar y reiniciar"}, {IDCANCEL, L"Ahora no"}}, 0, BTN_GO);
    if (r == BTN_GO) RunUpdate();
}

void ShowNotesNew() {
    if (!gNew.ok) return;
    if (Ask(L"Novedades de la versión " + gNew.version, NewNotes(), L"", {{BTN_GO, L"Actualizar y reiniciar"}, {IDCANCEL, L"Ahora no"}}, 0,
            BTN_GO) == BTN_GO)
        RunUpdate();
}

void ShowNotesCurrent() {
    std::wstring n = ChangelogFor(MFS_VERSION_W);
    if (n.empty()) n = L"No hay notas de esta versión.";
    Ask(L"Novedades de la versión " MFS_VERSION_W, n, L"", {}, TDCBF_CLOSE_BUTTON, IDCLOSE);
}

void ShowAbout() {
    const std::wstring content = L"Analizador de espacio en disco para Windows, en C++ nativo.\n64 bits · compilado el " + BuildDate();
    const std::wstring footer = L"Código fuente y versiones: <a href=\"" + std::wstring(kRepoUrl) + L"\">github.com/" MFS_REPO_W L"</a>";
    if constexpr (MFS_STORE) {
        Ask(L"MyFolderSize " MFS_VERSION_W, content + L"\nVersión de la Microsoft Store: se actualiza desde la Store.", footer, {},
            TDCBF_CLOSE_BUTTON, IDCLOSE);
    } else if (Ask(L"MyFolderSize " MFS_VERSION_W, content, footer, {{BTN_CHECK, L"Buscar actualizaciones"}}, TDCBF_CLOSE_BUTTON,
                   IDCLOSE) == BTN_CHECK) {
        UpdateCheck(true);
    }
}

}  // namespace

// ---------- API ----------

void UpdateCreate() {
    gBarBrush = CreateSolidBrush(kBarBg);
    auto button = [](int id, const wchar_t* text) {
        return CreateWindowExW(0, WC_BUTTONW, text, WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS | BS_PUSHBUTTON, 0, 0, 10, 10, g.hwnd,
                               (HMENU)(INT_PTR)id, g.inst, nullptr);
    };
    g.btnUpdNotes = button(ID_UPD_NOTES, L"Novedades");
    g.btnUpdGo = button(ID_UPD_GO, L"Actualizar ahora");
    g.btnUpdHide = button(ID_UPD_HIDE, L"\xE711");
}

// En la versión de la Store no se hace nada de esto: de las actualizaciones se encarga la Store.
void UpdateStartup(bool justUpdated) {
    if constexpr (!MFS_STORE) {
        std::thread([] { CleanupOldExe(); }).detach();
        if (justUpdated) g.noteAfterScan = L"MyFolderSize se ha actualizado a la " MFS_VERSION_W L". Las novedades están en el menú ⋯.";
        if (!SettingAutoCheck()) return;
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        const uint64_t now = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime, last = SettingLastCheck();
        if (last && now >= last && now - last < 24ull * 3600 * 10000000) return;  // como mucho una vez al día
        UpdateCheck(false);
    }
}

void UpdateCheck(bool manual) {
    if constexpr (!MFS_STORE) {
        if (gChecking) return;
        gChecking = true;
        if (manual) SetStatus(L"Buscando actualizaciones…");
        HWND h = g.hwnd;
        std::thread([h, manual] {
            auto* r = new ReleaseInfo(FetchLatestRelease());
            if (!PostMessageW(h, WM_APP_UPDCHECK, manual, (LPARAM)r)) delete r;
        }).detach();
    }
}

void UpdateOnCheckDone(WPARAM manual, LPARAM lp) {
    std::unique_ptr<ReleaseInfo> r((ReleaseInfo*)lp);
    gChecking = false;
    if (r->ok || r->none) {
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        SetSettingLastCheck(((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime);
    }
    if (r->ok && CompareVersions(r->version, MFS_VERSION_W) > 0) {
        gNew = *r;
        if (manual) {
            SetSettingSkipVersion(L"");
            ShowBar(true);
            SetStatus(L"Hay una versión nueva: " + gNew.version + L".");
            Offer();
        } else if (SettingSkipVersion() != gNew.version) {
            ShowBar(true);
        }
        return;
    }
    if (!manual) return;
    if (r->ok || r->none) {
        SetStatus(L"MyFolderSize está al día: tienes la " MFS_VERSION_W L".");
        Ask(L"MyFolderSize está al día",
            r->none ? L"Tienes la versión " MFS_VERSION_W L". Todavía no hay ninguna versión publicada en GitHub."
                    : L"Tienes la versión " MFS_VERSION_W L", que es la última publicada.",
            L"", {}, TDCBF_OK_BUTTON, IDOK);
    } else {
        SetStatus(L"No se ha podido comprobar si hay actualizaciones.");
        Ask(L"No se ha podido comprobar si hay actualizaciones", L"Motivo: " + r->err + L".", L"", {}, TDCBF_CLOSE_BUTTON, IDCLOSE,
            TD_WARNING_ICON);
    }
}

void UpdateShowMenu() {
    HMENU m = CreatePopupMenu();
    if constexpr (MFS_STORE) {
        AppendMenuW(m, MF_STRING, MENU_NOTES, L"Novedades de la versión " MFS_VERSION_W);
    } else {
        if (gNew.ok) AppendMenuW(m, MF_STRING, MENU_UPDATE, (L"Actualizar a la versión " + gNew.version + L"…").c_str());
        AppendMenuW(m, MF_STRING | (gChecking ? MF_GRAYED : 0), MENU_CHECK, L"Buscar actualizaciones");
        AppendMenuW(m, MF_STRING, MENU_NOTES, L"Novedades de la versión " MFS_VERSION_W);
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING | (SettingAutoCheck() ? MF_CHECKED : 0), MENU_AUTO, L"Buscar actualizaciones al arrancar");
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, MENU_ABOUT, L"Acerca de MyFolderSize");
    RECT r;
    GetWindowRect(g.btnMore, &r);
    TPMPARAMS tp{sizeof(tp), r};
    const int cmd = (int)TrackPopupMenuEx(m, TPM_RIGHTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_VERTICAL, r.right, r.bottom, g.hwnd, &tp);
    DestroyMenu(m);
    switch (cmd) {
        case MENU_UPDATE: Offer(); break;
        case MENU_CHECK: UpdateCheck(true); break;
        case MENU_NOTES: ShowNotesCurrent(); break;
        case MENU_AUTO: {
            const bool on = !SettingAutoCheck();
            SetSettingAutoCheck(on);
            SetStatus(on ? L"Se buscarán actualizaciones al arrancar, como mucho una vez al día."
                         : L"Ya no se buscarán actualizaciones al arrancar. Puedes hacerlo a mano desde el menú ⋯.");
            break;
        }
        case MENU_ABOUT: ShowAbout(); break;
    }
}

void UpdateOnCommand(int id) {
    switch (id) {
        case ID_UPD_NOTES: ShowNotesNew(); break;
        case ID_UPD_GO: Offer(); break;
        case ID_UPD_HIDE:
            if (gNew.ok) SetSettingSkipVersion(gNew.version);
            ShowBar(false);
            SetStatus(L"No se volverá a avisar de la " + gNew.version + L". La tienes en el menú ⋯.");
            break;
    }
}

int UpdateBarH() { return gBar ? S(42) : 0; }

void UpdateLayoutBar(int y, int W) {
    if (!gBar) return;
    const int bh = S(28), by = y + (S(42) - bh) / 2;
    int x = W - S(10);
    auto place = [&](HWND b, int w) {
        x -= w;
        MoveWindow(b, x, by, w, bh, TRUE);
        x -= S(6);
    };
    auto width = [](HWND b) {
        wchar_t t[64];
        GetWindowTextW(b, t, 64);
        HDC dc = GetDC(b);
        const int w = TextWidth(dc, t, g.font);
        ReleaseDC(b, dc);
        return std::max(w + S(28), S(84));
    };
    place(g.btnUpdHide, S(32));
    place(g.btnUpdGo, width(g.btnUpdGo));
    place(g.btnUpdNotes, width(g.btnUpdNotes));
}

void UpdatePaintBar(HDC dc, int y, int W) {
    if (!gBar) return;
    const int h = S(42);
    Fill(dc, {0, y, W, y + h}, kBarBg);
    Fill(dc, {0, y + h - 1, W, y + h}, RGB(0xcf, 0xe2, 0xf6));
    // Círculo azul con la flecha de descarga
    const int d = S(20), cx = S(12), cy = y + (h - d) / 2;
    HBRUSH br = CreateSolidBrush(kAccent);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, cx, cy, cx + d + 1, cy + d + 1);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    PaintText(dc, L"\xE896", {cx, cy, cx + d, cy + d}, DT_CENTER | DT_VCENTER | DT_SINGLELINE, RGB(255, 255, 255), g.fontIcon);
    // Texto, con la versión en negrita, hasta los botones
    RECT nb;
    GetWindowRect(g.btnUpdNotes, &nb);
    MapWindowPoints(nullptr, g.hwnd, (POINT*)&nb, 2);
    int x = cx + d + S(10);
    const int right = nb.left - S(12);
    const std::wstring a = L"Hay una versión nueva de MyFolderSize: ", b = gNew.version, c = L". Tienes la " MFS_VERSION_W L".";
    for (auto [s, f] : {std::pair{a, g.font}, std::pair{b, g.fontBold}, std::pair{c, g.font}}) {
        if (x >= right) break;
        PaintText(dc, s, {x, y, right, y + h}, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, kInk, f);
        x += TextWidth(dc, s, f);
    }
}

HBRUSH UpdateBarBrush(HWND ctl) {
    return gBar && (ctl == g.btnUpdNotes || ctl == g.btnUpdGo || ctl == g.btnUpdHide) ? gBarBrush : nullptr;
}
