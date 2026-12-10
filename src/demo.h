// Versión de demostración, solo para las capturas de la Microsoft Store (msix/capturas.ps1):
// enseña un disco C: inventado, siempre el mismo, en vez del disco de quien la ejecuta.
// No lee el disco, no enseña ningún dato del usuario y no borra nada.
// Se compila con «cmake --build build --config Release --target MyFolderSizeDemo».
#pragma once
#ifndef MFS_DEMO
#define MFS_DEMO 0
#endif

#if MFS_DEMO
#include "clean.h"
#include "model.h"
#include "volume.h"

std::unique_ptr<Tree> DemoScan(const std::wstring& target, ScanProgress& prog, std::wstring& err);  // en lugar de Scan
std::unique_ptr<Tree> DemoWalk(const std::wstring& path, ScanProgress& prog, std::wstring& err);    // en lugar de ScanWalk
VolInfo DemoVolInfo(const std::wstring& root);
std::vector<VolInfo> DemoDrives();
void DemoCatalog(std::vector<CleanItem>& v);   // las categorías del limpiador con las rutas del disco inventado
void DemoMeasure(CleanItem& it);
std::vector<CleanInfo> DemoInfos();
void DemoRun(CleanItem& it, CleanProgress& p); // simula la limpieza: no borra nada
#endif
