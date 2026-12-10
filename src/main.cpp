// Punto de entrada: argumentos, autoelevación, COM y bucle de mensajes.
#include "ui.h"
#include <objbase.h>
#include <shellapi.h>

App g;

namespace {

// ¿Merece la pena pedir administrador para este objetivo? Solo si se puede leer su MFT.
bool WantsMft(const std::wstring& target) {
    if (!IsDriveRoot(target)) return false;
    VolInfo vi = GetVolInfo(target);
    return vi.ok && _wcsicmp(vi.fs.c_str(), L"NTFS") == 0 && (vi.type == DRIVE_FIXED || vi.type == DRIVE_REMOVABLE);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring target;
    bool noAdmin = false, triedElev = false, updated = false;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--no-admin") noAdmin = true;
        else if (a == L"--elevated") triedElev = true;
        else if (a == L"--clean") g.openCleanAfterScan = true;  // abrir el limpiador al acabar el escaneo
        else if (a == L"--updated") updated = true;             // recién actualizado: lo dice al acabar el escaneo
        else if (a == L"--mode" && i + 1 < argc) {
            std::wstring m = argv[++i];
            g.forceMode = m == L"walk" ? ScanMode::Walk : m == L"mft" ? ScanMode::Mft : ScanMode::Auto;
        } else if (a == L"--scan" && i + 1 < argc) target = argv[++i];
        else if (!a.empty() && a[0] != L'-') target = a;
    }
    LocalFree(argv);

    if (target.empty()) {
        wchar_t sys[MAX_PATH] = L"C:\\";
        GetSystemWindowsDirectoryW(sys, MAX_PATH);
        target = std::wstring(sys, 2) + L"\\";
    }
    target = NormalizeTarget(target);

    g.elevated = IsElevated();
    std::wstring startMsg;
    // La versión de la Store no pide administrador al abrirse: empieza en modo normal y lo pide el botón «Reiniciar como admin»
    if constexpr (!MFS_STORE) {
        if (!g.elevated && !noAdmin && !triedElev && g.forceMode != ScanMode::Walk && WantsMft(target)) {
            if (RelaunchElevated(target, g.openCleanAfterScan ? L"--clean" : L"")) return 0;
            startMsg = GetLastError() == ERROR_CANCELLED
                           ? L"Sigues en modo normal: las carpetas protegidas salen como «sin acceso»."
                           : L"No se ha podido reiniciar como administrador: se escanea en modo normal.";
        }
    }
    if (g.elevated) EnableBackupPrivilege();

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES};
    InitCommonControlsEx(&icc);

    g.inst = inst;
    HWND hwnd = CreateMainWindow(inst, target, startMsg);
    if (!hwnd) return 1;
    UpdateStartup(updated);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        // El limpiador es modal: sus teclas (Tab, Intro, Esc) van a él y los atajos de la principal no se usan
        if (g.cleanWnd && IsDialogMessageW(g.cleanWnd, &msg)) continue;
        if (!g.cleanWnd && msg.message == WM_KEYDOWN) {
            const bool ctrl = GetKeyState(VK_CONTROL) < 0;
            if (msg.wParam == VK_F5) {
                SendMessageW(hwnd, WM_COMMAND, ID_SCAN, 0);
                continue;
            }
            if (msg.wParam == VK_ESCAPE && g.scanning) {
                SendMessageW(hwnd, WM_COMMAND, ID_CANCEL, 0);
                continue;
            }
            if (ctrl && msg.wParam == VK_TAB) {
                ShowTab((g.tab + (GetKeyState(VK_SHIFT) < 0 ? 2 : 1)) % 3);
                continue;
            }
            if (ctrl && msg.wParam >= '1' && msg.wParam <= '3') {
                ShowTab((int)(msg.wParam - '1'));
                continue;
            }
        }
        if (IsDialogMessageW(hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    // Un escaneo en curso tiene su propio estado (shared_ptr), pero se corta aquí sin esperar.
    CoUninitialize();
    ExitProcess(0);
}
