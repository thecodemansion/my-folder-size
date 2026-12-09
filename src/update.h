// Versiones y actualizaciones: pregunta a GitHub por la última versión publicada, la descarga,
// comprueba su huella SHA-256 y cambia el programa. Solo se lee la página pública del repositorio.
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <string>

struct ReleaseInfo {
    bool ok = false;
    bool none = false;          // el repositorio todavía no tiene ninguna versión publicada
    std::wstring err;
    std::wstring version;       // «0.2.0», sin la v
    std::wstring date;          // «15/12/2026»
    std::wstring notes;         // el texto de la versión (markdown)
    std::wstring pageUrl;       // la página de la versión en GitHub
    std::wstring exeUrl, exeName, shaUrl;
    std::wstring sha256;        // huella en hexadecimal; si está vacía, se lee de shaUrl
    uint64_t size = 0;
};

struct DownloadState {
    std::atomic<uint64_t> done{0}, total{0};
    std::atomic<int> phase{0};  // 0 descargando, 1 comprobando, 2 listo, 3 error, 4 cancelado
    std::atomic<bool> cancel{false};
    std::wstring err;           // lo escribe el hilo antes de pasar a la fase 3
    std::wstring file;          // el programa nuevo, junto al que está en marcha
};

ReleaseInfo FetchLatestRelease();
int CompareVersions(const std::wstring& a, const std::wstring& b);  // <0, 0, >0
void DownloadUpdate(const ReleaseInfo& r, DownloadState& st);      // bloquea hasta acabar
bool InstallUpdate(const std::wstring& newFile, std::wstring& err); // el que está en marcha pasa a .old
bool RelaunchUpdated(const std::wstring& args);
void CleanupOldExe();                                               // borra el .old de la versión anterior
std::wstring ExePath();
std::wstring ChangelogFor(const std::wstring& version);             // del CHANGELOG.md que va dentro del exe
std::wstring NotesToText(const std::wstring& markdown);             // viñetas y texto plano

// Ajustes en HKCU\Software\MyFolderSize
bool SettingAutoCheck();
void SetSettingAutoCheck(bool on);
uint64_t SettingLastCheck();                                        // FILETIME
void SetSettingLastCheck(uint64_t ft);
std::wstring SettingSkipVersion();
void SetSettingSkipVersion(const std::wstring& v);
