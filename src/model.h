// Modelo del árbol de ficheros: compacto, sin punteros, pensado para millones de entradas.
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

constexpr uint32_t NONE = 0xFFFFFFFFu;

enum : uint16_t {
    NF_DIR      = 1 << 0,
    NF_HIDDEN   = 1 << 1,
    NF_SYSTEM   = 1 << 2,
    NF_DENIED   = 1 << 3,   // carpeta que no se ha podido leer
    NF_LINK     = 1 << 4,   // junction / enlace simbólico de carpeta: no se sigue
    NF_META     = 1 << 5,   // metafichero de NTFS ($MFT, $LogFile, $Extend…)
    NF_UNACC    = 1 << 6,   // nodo sintético «Espacio no contabilizado»
    NF_HARDLINK = 1 << 7,   // otro nombre de un fichero ya contado (enlace duro)
    NF_DELETED  = 1 << 8,   // ya no está en el árbol (borrado o sustituido)
    NF_ORPHANS  = 1 << 9,   // nodo sintético «<huérfanos>»
    NF_OPEN     = 1 << 10,  // expandido en el árbol de la interfaz
};

struct Node {
    uint64_t size = 0;      // bytes lógicos (en carpetas, la suma)
    uint64_t alloc = 0;     // bytes en disco (en carpetas, la suma)
    uint64_t mtime = 0;     // FILETIME; en carpetas, la modificación más reciente de dentro
    uint32_t parent = NONE;
    uint32_t first = 0;     // primer hijo en Tree::kids
    uint32_t count = 0;     // número de hijos
    uint32_t nameOff = 0;
    uint32_t files = 0;     // ficheros que contiene (1 en un fichero)
    uint32_t dirs = 0;      // carpetas que contiene
    uint16_t nameLen = 0;
    uint16_t flags = 0;
    uint16_t ext = 0;       // id de extensión (0 = sin extensión)
    uint16_t pad = 0;
    bool isDir() const { return (flags & NF_DIR) != 0; }
};

enum class Cat : uint8_t { VDisk, Sys, Prog, Game, Video, Image, Audio, Arch, Code, Docs, Cache, Other, Count };
const wchar_t* CatName(Cat c);
COLORREF CatColor(Cat c);
Cat CatOfExt(std::wstring_view extLower);

enum class SortKey : uint8_t { Name, Size, Alloc, Pct, Files, Dirs, MTime };

struct ExtStat {
    uint16_t ext;
    uint64_t size, alloc;
    uint64_t files;
};

// Segundos desde un instante fijo (QueryPerformanceCounter), para medir fases.
inline double Now() {
    static const double f = [] {
        LARGE_INTEGER q;
        QueryPerformanceFrequency(&q);
        return double(q.QuadPart);
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) / f;
}
// Añade «nombre 1,23 s» a una lista de tiempos.
void AddTiming(std::wstring& timing, const wchar_t* name, double secs);

struct Tree {
    std::vector<Node> nodes;             // 0 = raíz
    std::vector<wchar_t> names;
    std::vector<uint32_t> kids;
    std::vector<std::wstring> extNames;  // id -> extensión en minúsculas sin punto
    std::vector<Cat> extCats;
    std::unordered_map<std::wstring, uint16_t> extIndex;

    std::wstring rootPath;               // "C:\" o "C:\carpeta"
    bool isVolume = false;               // escaneo de una unidad entera
    uint64_t volTotal = 0, volUsed = 0;
    uint32_t unacc = NONE;               // nodo «Espacio no contabilizado»
    uint32_t bin = NONE;                 // nodo $Recycle.Bin
    std::wstring method;                 // «MFT» o «Modo normal»
    double seconds = 0;
    std::wstring timing;                 // tiempos por fase, para medir

    Tree();
    uint32_t Add(uint32_t parent, std::wstring_view name, uint16_t flags);
    std::wstring_view Name(uint32_t i) const { return {names.data() + nodes[i].nameOff, nodes[i].nameLen}; }
    std::wstring Path(uint32_t i) const;
    std::span<const uint32_t> Children(uint32_t i) const { return {kids.data() + nodes[i].first, nodes[i].count}; }
    uint16_t InternExt(std::wstring_view fileName);
    uint16_t InternExtName(const std::wstring& extLower);
    Cat CatOf(uint32_t i) const;

    // Construye los hijos, suma de abajo arriba, ordena por tamaño y calcula lo no contabilizado.
    void Finalize();
    void SortAll(SortKey k, bool asc);
    void SortKids(uint32_t dir, SortKey k, bool asc);
    // Quita un nodo (borrado) restando su tamaño hacia arriba.
    void Remove(uint32_t i);
    // Sustituye el contenido de la carpeta dir por el de otro árbol escaneado de esa carpeta.
    void Graft(uint32_t dir, Tree&& sub);
    void UpdateUnaccounted();
    bool IsUnder(uint32_t i, uint32_t anc) const;

    std::vector<uint32_t> TopFiles(size_t n, int ext = -1) const;
    std::vector<ExtStat> ExtStats() const;
    uint64_t Items() const { return (uint64_t)nodes[0].files + nodes[0].dirs; }

private:
    void MarkDeleted(uint32_t i);
};

// Progreso compartido entre el hilo de escaneo y la interfaz
struct ScanProgress {
    std::atomic<uint64_t> done{0};      // bytes de MFT leídos, o elementos encontrados
    std::atomic<uint64_t> total{0};     // bytes de MFT totales (0 si no se sabe)
    std::atomic<uint64_t> items{0};
    std::atomic<int> phase{0};          // 0 leyendo, 1 montando el árbol
    std::atomic<bool> cancel{false};
    std::atomic<bool> mft{false};
    std::mutex mtx;
    std::wstring current;               // carpeta que se está leyendo (modo normal)
    void SetCurrent(const std::wstring& s) { std::lock_guard l(mtx); current = s; }
    std::wstring Current() { std::lock_guard l(mtx); return current; }
};

enum class ScanMode { Auto, Mft, Walk };

// Escanea una unidad ("C:\") o una carpeta. Elige MFT si se puede, si no recorre las carpetas.
std::unique_ptr<Tree> Scan(const std::wstring& target, ScanMode mode, ScanProgress& prog, std::wstring& err);
std::unique_ptr<Tree> ScanMft(const std::wstring& volRoot, ScanProgress& prog, std::wstring& err);
// Ajustes para medir (0 = automático): hilos de lectura de la MFT y tamaño de bloque en KB
extern int gMftThreads;
extern uint32_t gMftChunkKB;
std::unique_ptr<Tree> ScanWalk(const std::wstring& path, ScanProgress& prog, std::wstring& err, int threads = 0);
