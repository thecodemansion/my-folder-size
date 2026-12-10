cmake_minimum_required(VERSION 3.20)
# La versión del programa se cambia aquí y en CHANGELOG.md (ver release.ps1)
project(MyFolderSize VERSION 0.1.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# CRT estático: el .exe no necesita ningún redistribuible de Visual C++
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
add_compile_options(/W4 /utf-8 /permissive- /MP /EHsc /Zc:__cplusplus)
add_compile_options("$<$<CONFIG:Release>:/O2;/Oi;/Gy;/GL>")
add_link_options("$<$<CONFIG:Release>:/LTCG;/OPT:REF;/OPT:ICF>")

configure_file(src/version.h.in ${CMAKE_BINARY_DIR}/generated/version.h @ONLY)

# Núcleo: modelo, escáneres y limpiador, compartido por la ventana y la línea de comandos
set(MFS_CORE_SRC
  src/model.cpp
  src/format.cpp
  src/volume.cpp
  src/scan_mft.cpp
  src/scan_walk.cpp
  src/clean.cpp
)
set(MFS_CORE_LIBS shlwapi shell32 ole32 oleaut32 wbemuuid advapi32)
add_library(mfscore STATIC ${MFS_CORE_SRC})
target_include_directories(mfscore PUBLIC src ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(mfscore PUBLIC ${MFS_CORE_LIBS})

# Programa con ventana
set(MFS_UI_SRC
  src/main.cpp
  src/ui_main.cpp
  src/ui_tree.cpp
  src/ui_treemap.cpp
  src/ui_lists.cpp
  src/ui_clean.cpp
  src/ui_update.cpp
  src/update.cpp
  src/actions.cpp
  app.rc
  app.manifest
)
set(MFS_UI_LIBS comctl32 uxtheme msimg32 winhttp bcrypt)
add_executable(MyFolderSize WIN32 ${MFS_UI_SRC})
target_link_libraries(MyFolderSize PRIVATE mfscore ${MFS_UI_LIBS})

# Compilación para la Microsoft Store (store.ps1 la hace en build\store): sin el actualizador de GitHub
# y sin pedir administrador al arrancar
option(MFS_STORE "Compilar la versión de la Microsoft Store" OFF)
if(MFS_STORE)
  target_compile_definitions(MyFolderSize PRIVATE MFS_STORE=1)
endif()

# Línea de comandos para pruebas y medidas: mfs.exe
add_executable(mfs src/cli.cpp)
target_link_libraries(mfs PRIVATE mfscore)

# Versión de demostración para las capturas de la Store (msix/capturas.ps1): enseña un disco inventado,
# no lee el disco de verdad ni borra nada. No se compila con el resto: --target MyFolderSizeDemo
add_executable(MyFolderSizeDemo WIN32 EXCLUDE_FROM_ALL ${MFS_CORE_SRC} ${MFS_UI_SRC} src/demo.cpp)
target_include_directories(MyFolderSizeDemo PRIVATE src ${CMAKE_BINARY_DIR}/generated)
target_compile_definitions(MyFolderSizeDemo PRIVATE MFS_DEMO=1 MFS_STORE=1)
# Los ganchos de la demostración dejan sin usar el código de detrás
target_compile_options(MyFolderSizeDemo PRIVATE /wd4702)
target_link_libraries(MyFolderSizeDemo PRIVATE ${MFS_CORE_LIBS} ${MFS_UI_LIBS})
