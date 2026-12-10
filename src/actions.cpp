// Acciones sobre un elemento: menú contextual, Explorador, papelera, borrar, reescanear, propiedades.
#include "ui.h"
#include "demo.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace {

const Node& N(uint32_t i) { return g.tree->nodes[i]; }

bool UnderOrphans(uint32_t i) {
    for (uint32_t q = i; q != NONE; q = N(q).parent)
        if (N(q).flags & NF_ORPHANS) return true;
    return false;
}
bool Virtual(uint32_t i) { return (N(i).flags & NF_UNACC) || UnderOrphans(i); }
bool NoShell(uint32_t i) { return Virtual(i) || (N(i).flags & NF_META); }
bool CanRescan(uint32_t i) { return !g.scanning && N(i).isDir() && !Virtual(i) && !(N(i).flags & NF_LINK); }

std::wstring DriveOf() { return g.tree ? VolumeRootOf(g.tree->rootPath).substr(0, 2) : L""; }

void CopyText(const std::wstring& s) {
    if (!OpenClipboard(g.hwnd)) return;
    EmptyClipboard();
    const size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hg) {
        memcpy(GlobalLock(hg), s.c_str(), bytes);
        GlobalUnlock(hg);
        if (!SetClipboardData(CF_UNICODETEXT, hg)) GlobalFree(hg);
    }
    CloseClipboard();
}

bool Confirm(uint32_t node, bool recycle) {
    const Node& n = N(node);
    std::wstring content = DisplayName(node) + L"\n" + g.tree->Path(node) + L"\n" + FmtSize(n.size);
    if (n.isDir()) content += L", " + FmtNum(n.files) + L" ficheros";
    const std::wstring note = recycle ? L"Seguirá ocupando espacio en " + DriveOf() + L" hasta que vacíes la papelera."
                                      : L"No se puede deshacer. Se liberarán " + FmtSize(n.alloc) + L" en " + DriveOf() + L".";
    TASKDIALOG_BUTTON btn{100, recycle ? L"Enviar a la papelera" : L"Eliminar"};
    TASKDIALOGCONFIG tc{sizeof(tc)};
    tc.hwndParent = g.hwnd;
    tc.hInstance = g.inst;
    tc.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    tc.pszWindowTitle = L"MyFolderSize";
    SHSTOCKICONINFO sii{sizeof(sii)};
    if (recycle && SUCCEEDED(SHGetStockIconInfo(SIID_RECYCLERFULL, SHGSI_ICON | SHGSI_LARGEICON, &sii))) {
        tc.dwFlags |= TDF_USE_HICON_MAIN;
        tc.hMainIcon = sii.hIcon;
    } else {
        tc.pszMainIcon = recycle ? TD_INFORMATION_ICON : TD_WARNING_ICON;
    }
    tc.pszMainInstruction = recycle ? L"¿Enviar a la papelera?" : L"¿Eliminar permanentemente?";
    tc.pszContent = content.c_str();
    tc.pszFooter = note.c_str();
    tc.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    tc.cButtons = 1;
    tc.pButtons = &btn;
    tc.nDefaultButton = recycle ? 100 : IDCANCEL;
    int pressed = 0;
    const HRESULT hr = TaskDialogIndirect(&tc, &pressed, nullptr, nullptr);
    if (sii.hIcon) DestroyIcon(sii.hIcon);
    return SUCCEEDED(hr) && pressed == 100;
}

void DeleteNode(uint32_t node, bool recycle) {
    if (!Confirm(node, recycle)) return;
    const std::wstring path = g.tree->Path(node), name = DisplayName(node);
    const uint64_t size = N(node).size, alloc = N(node).alloc;
    const bool isDir = N(node).isDir();

    HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    BOOL aborted = FALSE;
    HRESULT hr = E_FAIL;
    IFileOperation* op = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op)))) {
        DWORD flags = FOF_NOCONFIRMATION | FOF_NOCONFIRMMKDIR | FOFX_SHOWELEVATIONPROMPT;
        // FOF_WANTNUKEWARNING: si no cabe en la papelera, Windows avisa antes de borrarlo del todo
        if (recycle) flags |= FOFX_RECYCLEONDELETE | FOF_WANTNUKEWARNING | FOFX_ADDUNDORECORD;
        op->SetOperationFlags(flags);
        op->SetOwnerWindow(g.hwnd);
        IShellItem* item = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
            if (SUCCEEDED(op->DeleteItem(item, nullptr))) hr = op->PerformOperations();
            item->Release();
        }
        op->GetAnyOperationsAborted(&aborted);
        op->Release();
    }
    SetCursor(old);

    const DWORD attr = GetFileAttributesW(LongPath(path).c_str());
    const bool gone = attr == INVALID_FILE_ATTRIBUTES;
    if (gone) {
        g.tree->Remove(node);
        RefreshVolume();
        OnTreeChanged();
        SetStatus(recycle ? L"«" + name + L"» está en la papelera: sigue ocupando " + FmtSize(size) + L" hasta que la vacíes."
                          : L"Eliminado «" + name + L"». Liberados " + FmtSize(alloc) + L".");
        if (recycle && Live(g.tree->bin)) StartSubScan(g.tree->bin);
    } else if (aborted) {
        SetStatus(L"Cancelado: «" + name + L"» sigue en su sitio.");
        if (isDir) StartSubScan(node);
    } else {
        SetStatus(L"No se ha podido borrar «" + name + L"» del todo" + (FAILED(hr) ? L" (está en uso o sin permiso)." : L"."));
        if (isDir) StartSubScan(node);
    }
}

}  // namespace

bool CanRecycle(uint32_t node) {
#if MFS_DEMO
    if (node != NONE) return false;  // la demostración no borra nada
#endif
    if (!Live(node) || node == 0 || g.scanning) return false;
    if (N(node).flags & (NF_UNACC | NF_META | NF_DENIED | NF_LINK)) return false;
    if (Virtual(node)) return false;
    if (Live(g.tree->bin) && g.tree->IsUnder(node, g.tree->bin)) return false;
    return true;
}

bool CanDelete(uint32_t node) {
#if MFS_DEMO
    if (node != NONE) return false;
#endif
    if (!Live(node) || node == 0 || g.scanning) return false;
    if (N(node).flags & (NF_UNACC | NF_META | NF_DENIED)) return false;
    if (Virtual(node) || node == g.tree->bin) return false;
    return true;
}

void ShowNodeMenu(uint32_t node, POINT screen) {
    if (!Live(node)) return;
    const Node& n = N(node);
    HMENU m = CreatePopupMenu();
    auto add = [&](UINT id, const wchar_t* text, bool enabled) { AppendMenuW(m, MF_STRING | (enabled ? 0 : MF_GRAYED), id, text); };
    add(CMD_EXPLORER, L"Abrir en el Explorador", !NoShell(node));
    add(CMD_OPEN, L"Abrir\tIntro", !NoShell(node) && !(n.flags & NF_DENIED));
    add(CMD_COPY, L"Copiar ruta\tCtrl+C", !Virtual(node));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    add(CMD_RECYCLE, L"Enviar a la papelera\tSupr", CanRecycle(node));
    add(CMD_DELETE, L"Eliminar permanentemente…\tMayús+Supr", CanDelete(node));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    if ((n.flags & NF_DENIED) && !g.elevated) add(CMD_ELEVATE, L"Reiniciar como admin para ver dentro", true);
    else add(CMD_RESCAN, L"Reescanear esta carpeta", CanRescan(node));
    add(CMD_SHOWMAP, L"Mostrar en el mapa", true);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    add(CMD_PROPS, L"Propiedades\tAlt+Intro", !NoShell(node));
    const int cmd = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, g.hwnd, nullptr);
    DestroyMenu(m);
    if (cmd) RunCommand(cmd, node);
}

void RunCommand(int cmd, uint32_t node) {
    if (!Live(node)) return;
    const Node& n = N(node);
    const std::wstring path = g.tree->Path(node);
    switch (cmd) {
        case CMD_EXPLORER: {
            if (NoShell(node)) return;
            if (node == 0) {
                ShellExecuteW(g.hwnd, nullptr, path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return;
            }
            PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(path.c_str());
            if (pidl) {
                SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
                ILFree(pidl);
            } else {
                SetStatus(L"El Explorador no puede abrir esta ruta: " + path);
            }
            return;
        }
        case CMD_OPEN: {
            if (NoShell(node) || (n.flags & NF_DENIED)) return;
            const INT_PTR r = (INT_PTR)ShellExecuteW(g.hwnd, nullptr, path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (r <= 32) SetStatus(L"No se ha podido abrir «" + DisplayName(node) + L"».");
            return;
        }
        case CMD_COPY:
            if (Virtual(node)) return;
            CopyText(path);
            SetStatus(L"Ruta copiada: " + path);
            return;
        case CMD_RECYCLE:
            if (CanRecycle(node)) DeleteNode(node, true);
            return;
        case CMD_DELETE:
            if (CanDelete(node)) DeleteNode(node, false);
            return;
        case CMD_RESCAN:
            if (CanRescan(node)) StartSubScan(node);
            return;
        case CMD_SHOWMAP:
            ShowTab(0);
            SelectNode(node, true);
            MapZoomTo(node);
            return;
        case CMD_PROPS:
            if (!NoShell(node)) SHObjectProperties(g.hwnd, SHOP_FILEPATH, path.c_str(), nullptr);
            return;
        case CMD_ELEVATE:
            if (RelaunchElevated(g.target)) DestroyWindow(g.hwnd);
            else if (GetLastError() == ERROR_CANCELLED) SetStatus(L"Sigues en modo normal: las carpetas protegidas salen como «sin acceso».");
            return;
    }
}

void PickFolder() {
    if (g.scanning) return;
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return;
    DWORD o = 0;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    d->SetTitle(L"Elige la carpeta que quieres escanear");
    IShellItem* start = nullptr;
    if (!g.target.empty() && SUCCEEDED(SHCreateItemFromParsingName(g.target.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
        d->SetFolder(start);
        start->Release();
    }
    if (SUCCEEDED(d->Show(g.hwnd))) {
        IShellItem* r = nullptr;
        if (SUCCEEDED(d->GetResult(&r))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(r->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
                StartScan(p);
                CoTaskMemFree(p);
            }
            r->Release();
        }
    }
    d->Release();
}
