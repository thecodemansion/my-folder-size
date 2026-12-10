// Estado compartido y funciones de la interfaz Win32.
#pragma once
#include "format.h"
#include "model.h"
#include "volume.h"
#include <commctrl.h>
#include <memory>
#include <string>
#include <vector>

// Compilación para la Microsoft Store (cmake -DMFS_STORE=ON, ver store.ps1): la Store instala y actualiza
// el programa, así que no se busca nada en GitHub ni se pide administrador al arrancar.
#ifndef MFS_STORE
#define MFS_STORE 0
#endif

constexpr UINT WM_APP_SCANDONE = WM_APP + 1;  // lParam = ScanResult*
constexpr UINT WM_APP_SUBDONE = WM_APP + 2;   // lParam = SubResult*
constexpr UINT WM_APP_UPDCHECK = WM_APP + 3;  // wParam = a mano, lParam = ReleaseInfo* (update.h)

enum CtrlId { ID_COMBO = 100, ID_SCAN, ID_PICK, ID_CANCEL, ID_ELEV, ID_TREE, ID_TOP, ID_TYPES, ID_STATUS, ID_MAP, ID_CLEAN, ID_MORE, ID_UPD_NOTES, ID_UPD_GO, ID_UPD_HIDE };
enum MenuCmd { CMD_EXPLORER = 1, CMD_OPEN, CMD_COPY, CMD_RECYCLE, CMD_DELETE, CMD_RESCAN, CMD_SHOWMAP, CMD_PROPS, CMD_ELEVATE };

struct ScanResult {
    std::unique_ptr<Tree> tree;
    std::wstring err, target;
    bool cancelled = false;
};
struct SubResult {
    std::unique_ptr<Tree> tree;
    uint32_t node = NONE;
    uint64_t gen = 0;
    std::wstring err;
};
struct Row {
    uint32_t node;
    uint16_t depth;
};

struct App {
    HINSTANCE inst{};
    HWND hwnd{}, combo{}, btnScan{}, btnPick{}, btnCancel{}, btnElev{}, btnClean{}, btnMore{};
    HWND btnUpdNotes{}, btnUpdGo{}, btnUpdHide{};  // aviso de versión nueva
    HWND cleanWnd{};                               // ventana del limpiador, si está abierta
    HICON broom{};
    HWND list{}, map{}, topList{}, typeList{}, status{}, overlay{}, overlayR{};
    HFONT font{}, fontBold{}, fontItalic{}, fontBig{}, fontIcon{}, fontIconBig{};
    UINT dpi = 96;
    bool elevated = false;
    ScanMode forceMode = ScanMode::Auto;

    std::unique_ptr<Tree> tree;
    uint64_t gen = 0;
    std::wstring target;
    VolInfo vol;
    std::vector<VolInfo> drives;

    bool scanning = false;
    std::shared_ptr<ScanProgress> prog;
    std::wstring scanTarget;
    ULONGLONG scanTick = 0;
    uint64_t estItems = 0;
    bool subScanning = false;
    std::vector<uint32_t> subQueue;

    std::vector<Row> rows;
    uint32_t sel = NONE;
    int hot = -1, topHot = -1, typeHot = -1;
    SortKey sortKey = SortKey::Size;
    bool sortAsc = false;
    bool settingSel = false;

    double splitFrac = 0.57;
    bool dragging = false;
    int tab = 0;
    RECT rcSplit{}, rcTabs[3]{}, rcBar{}, rcChipX{}, rcPill{};

    std::vector<uint32_t> top;
    int topExt = -1;
    std::vector<ExtStat> types;

    HIMAGELIST sysIml{};
    int icoW = 16, icoH = 16;
    int iconFolder = 0, iconFile = 0, iconDrive = -1;
    std::vector<int> extIcon;
    std::wstring statusMsg;
    bool openCleanAfterScan = false;  // --clean: abrir el limpiador al acabar el primer escaneo
    std::wstring noteAfterScan;       // se añade al mensaje de fin del escaneo
    std::wstring subDoneMsg;          // se enseña al acabar los reescaneos en cola (en vez de uno por carpeta)
};
extern App g;

inline int S(int v) { return MulDiv(v, (int)g.dpi, 96); }
inline uint64_t Metric(const Node& n) { return g.sortKey == SortKey::Alloc ? n.alloc : n.size; }
inline bool Live(uint32_t i) { return g.tree && i < g.tree->nodes.size() && !(g.tree->nodes[i].flags & NF_DELETED); }

constexpr COLORREF kInk = RGB(0x1b, 0x1b, 0x1b);
constexpr COLORREF kSub = RGB(0x5c, 0x5c, 0x5c);
constexpr COLORREF kAccent = RGB(0x00, 0x67, 0xc0);
constexpr COLORREF kWin = RGB(0xf3, 0xf3, 0xf3);
constexpr COLORREF kLine = RGB(0xe8, 0xe8, 0xe8);
constexpr COLORREF kLine2 = RGB(0xd4, 0xd4, 0xd4);
constexpr COLORREF kHover = RGB(0xe5, 0xf3, 0xff);
constexpr COLORREF kSel = RGB(0xcc, 0xe8, 0xff);
constexpr COLORREF kSelBorder = RGB(0x99, 0xd1, 0xff);

// ui_main.cpp
HWND CreateMainWindow(HINSTANCE inst, const std::wstring& target, const std::wstring& startMsg);
void StartScan(const std::wstring& target);
void StartSubScan(uint32_t node);
void OnTreeChanged();
void SetStatus(const std::wstring& msg);
void UpdateStatusBar();
void RefreshVolume();
void SelectNode(uint32_t node, bool reveal);
void ShowTab(int t);
bool RelaunchElevated(const std::wstring& target, const std::wstring& extra = L"");
int IconFor(uint32_t node);
std::wstring Explain(uint32_t node);
std::wstring DisplayName(uint32_t node);
void Fill(HDC dc, const RECT& r, COLORREF c);
void Frame(HDC dc, const RECT& r, COLORREF c);
void PaintText(HDC dc, const std::wstring& s, RECT rc, UINT fmt, COLORREF color, HFONT font = nullptr);
int TextWidth(HDC dc, const std::wstring& s, HFONT font);

// ui_clean.cpp
void CleanOpen();

// ui_update.cpp
void UpdateCreate();
void UpdateStartup(bool justUpdated);
void UpdateCheck(bool manual);
void UpdateOnCheckDone(WPARAM manual, LPARAM result);
void UpdateShowMenu();
void UpdateOnCommand(int id);
int UpdateBarH();
void UpdateLayoutBar(int y, int width);
void UpdatePaintBar(HDC dc, int y, int width);
HBRUSH UpdateBarBrush(HWND ctl);

// ui_tree.cpp
void TreeCreate();
void TreeLayoutColumns();
void TreeRebuildRows();
void TreeSyncSelection(bool ensureVisible);
LRESULT TreeNotify(NMHDR* nm);
void TreeDrawItem(const DRAWITEMSTRUCT* d);
uint32_t TreeNodeAt(POINT screen);
void PaintRowBg(HDC dc, HWND lv, const RECT& rc, bool selected, bool hot);
void PaintBar(HDC dc, RECT rc, double frac, bool red);
void PaintIcon(HDC dc, int x, int y, uint32_t node);
void InstallListHooks(HWND lv, int* hot);
void FitColumns(HWND lv, const std::vector<int>& fixed, const std::vector<int>& flex);
HWND MakeList(int id, const std::vector<std::pair<const wchar_t*, bool>>& cols);
void NudgeRowHeight(HWND lv);
uint32_t FocusNodeOf(HWND lv);

// ui_treemap.cpp
void MapRegister(HINSTANCE inst);
HWND MapCreate(HWND parent);
void MapReset();
void MapRefresh();
void MapSelChanged();
void MapZoomTo(uint32_t node);
void MapDpiChanged();

// ui_lists.cpp
void ListsCreate();
void ListsLayoutColumns();
void ListsRefresh();
void ListsRefreshTop();
LRESULT ListsNotify(NMHDR* nm);
void ListsDrawItem(const DRAWITEMSTRUCT* d);
uint32_t ListsNodeAt(HWND lv, POINT screen);
std::wstring ExtLabel(uint16_t ext);

// actions.cpp
void ShowNodeMenu(uint32_t node, POINT screen);
void RunCommand(int cmd, uint32_t node);
void PickFolder();
bool CanRecycle(uint32_t node);
bool CanDelete(uint32_t node);
