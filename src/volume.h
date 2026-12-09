// Utilidades de unidades y permisos.
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

struct VolInfo {
    std::wstring root;   // "C:\"
    std::wstring label;  // etiqueta del volumen
    std::wstring fs;     // "NTFS", "exFAT"…
    uint64_t total = 0, free = 0;
    UINT type = 0;       // DRIVE_FIXED…
    bool ok = false;
};

bool IsElevated();
bool EnableBackupPrivilege();
VolInfo GetVolInfo(const std::wstring& root);
std::vector<VolInfo> ListDrives();
bool IsDriveRoot(const std::wstring& p);
std::wstring VolumeRootOf(const std::wstring& p);   // "C:\carpeta" -> "C:\"
std::wstring NormalizeTarget(std::wstring p);       // ruta completa; "C:" -> "C:\"; sin barra final
std::wstring LongPath(const std::wstring& p);       // añade \\?\ para rutas largas
