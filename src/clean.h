// Limpiador de espacio: solo sitios conocidos que Windows o los programas vuelven a crear.
// Nunca toca ficheros del usuario. Lo grande que solo decide él sale aparte (CleanInfo) para verlo en el árbol.
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

enum class CleanKind : uint8_t { Files, RecycleBin, Hibernation, RestorePoints, ComponentStore };

struct CleanDir {
    std::wstring path;            // carpeta, o fichero si isFile
    std::wstring pattern = L"*";  // qué ficheros de la carpeta
    bool recurse = true;
    bool isFile = false;
};

struct CleanSource {
    std::wstring label;           // lo que se enseña en el detalle
    std::vector<CleanDir> dirs;
    uint64_t bytes = 0, files = 0, keep = 0;  // medido: lo que se borraría y lo que se deja por reciente
    bool denied = false;
};

struct CleanItem {
    std::wstring id, name, desc, rule;  // en rule, «{keep}» se sustituye por lo que se deja
    int group = 0;                      // 0 «se vuelve a crear solo», 1 «revisa antes de marcarlo»
    CleanKind kind = CleanKind::Files;
    bool admin = false;                 // necesita administrador
    bool sizeLater = false;             // cuánto libera se sabe al acabar (DISM)
    bool estimate = false;              // el tamaño es una estimación
    double minAgeHours = 0;             // solo ficheros más viejos que esto
    std::wstring inUse;                 // «Chrome abierto»…
    std::vector<CleanSource> src;

    // medido
    uint64_t bytes = 0, files = 0, keep = 0;
    bool denied = false, measured = false;
    // resultado de limpiar
    uint64_t freed = 0, skipped = 0, skippedBytes = 0;
    std::wstring error;
};

// Cosas grandes que no se borran desde el limpiador: se enseñan para que el usuario decida.
struct CleanInfo {
    std::wstring name, desc, path;
    uint64_t bytes = 0, files = 0;
    bool isDir = false;
};

struct CleanProgress {
    std::atomic<uint64_t> bytes{0};     // liberado en la categoría que se está limpiando
    std::atomic<uint64_t> files{0};
};

std::wstring SystemDriveRoot();                  // "C:\"
std::vector<CleanItem> CleanCatalog();           // las categorías, con sus rutas ya resueltas
void CleanMeasure(CleanItem& it, bool elevated); // calcula lo que se borraría (no borra nada)
std::vector<CleanInfo> CleanInfos();             // discos virtuales, emuladores, instaladores, Windows.old
void CleanRun(CleanItem& it, CleanProgress& p);  // borra de verdad; lo que esté en uso se salta
uint64_t FreeBytes(const std::wstring& root);
