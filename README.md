# MyFolderSize

Analizador de espacio en disco para Windows: enseña en qué se te va el disco y te ayuda a recuperar sitio sin riesgos.

Es un único `.exe` de C++ nativo (Win32). No hay que instalarlo ni necesita .NET ni redistribuibles.

Web: <https://thecodemansion.github.io/my-folder-size/>

## Qué hace

- **Árbol de carpetas** ordenado por tamaño, con columnas de tamaño, espacio en disco, porcentaje del padre, número de ficheros y carpetas, y fecha de modificación.
- **Mapa** (treemap): cada fichero es un rectángulo de su tamaño, coloreado por tipo. Con doble clic entras en una carpeta.
- **Ficheros más grandes**: los 1000 mayores del disco o de la carpeta.
- **Por tipo**: cuánto ocupan los vídeos, las imágenes o los `.zip`. Con doble clic en un tipo ves sus ficheros más grandes.
- **Clic derecho** sobre cualquier elemento: abrirlo, verlo en el Explorador o en el mapa, copiar la ruta, enviarlo a la papelera o eliminarlo, ver sus propiedades o volver a escanear esa carpeta.
- **Limpiador de espacio** (botón de la escoba): borra lo que se puede borrar sin perder nada tuyo. Está explicado más abajo.
- **Avisos de versión nueva** y actualización desde GitHub con un clic.

## Descarga

Descarga `MyFolderSize.exe` desde la página de [Releases](https://github.com/thecodemansion/my-folder-size/releases/latest) y ábrelo. No se instala nada.

- Funciona en Windows 10 y Windows 11 de 64 bits.
- El programa no está firmado, así que Windows SmartScreen puede avisar la primera vez. Pulsa «Más información» y luego «Ejecutar de todas formas».
- Junto al `.exe` va `MyFolderSize.exe.sha256` con su huella SHA-256. Puedes comprobarla con `Get-FileHash MyFolderSize.exe` en PowerShell.
- `mfs.exe` es la versión de consola, para scripts. Es opcional: lo tienes en [Línea de comandos](#línea-de-comandos).

## Modo administrador o modo normal

Al abrirlo, el programa pide permisos de administrador (UAC). Con ellos lee directamente la **MFT** de NTFS, el índice de todos los ficheros del disco, y escanea la unidad entera en segundos, incluidas las carpetas protegidas del sistema.

Si dices que no, sigue en **modo normal**: recorre las carpetas con varios hilos. Es más lento y las carpetas a las que tu usuario no tiene acceso salen como «sin acceso». Puedes pasar a administrador en cualquier momento con el botón «Reiniciar como admin».

Para no pedir nunca permisos, ábrelo con `--no-admin`.

Las unidades que no son NTFS (USB en FAT32 o exFAT, unidades de red) y las carpetas sueltas se escanean siempre en modo normal.

## El limpiador

El limpiador no borra ficheros por tipo ni por tamaño. Solo trabaja en sitios concretos que se pueden vaciar sin perder datos tuyos. Antes de hacer nada mide cuánto ocupa cada uno y, al pulsar «Limpiar», enseña un resumen y pide confirmación.

**Se vuelve a crear solo.** Estas categorías se marcan solas:

| Categoría | Qué borra |
|---|---|
| Temporales de tu usuario | La carpeta `%TEMP%`. Se dejan los ficheros de las últimas 24 horas. |
| Temporales de Windows | `C:\Windows\Temp`. También deja los de las últimas 24 horas. |
| Descargas de Windows Update | Las actualizaciones ya instaladas y la caché de Optimización de distribución. El historial se queda. |
| Volcados de programas que se colgaron | Ficheros `.dmp` e informes de error de tus programas. |
| Informes de fallos del sistema | Volcados del núcleo, `MEMORY.DMP` e informes de errores de Windows. |
| Caché de los navegadores | Solo las carpetas de caché de cada perfil de Chrome, Edge, Brave, Vivaldi y Firefox. No toca historial, contraseñas ni sesiones. Si el navegador está abierto, avisa. |
| Caché de sombreadores | NVIDIA, AMD, Intel, DirectX y Steam. Los juegos pueden dar algún tirón al principio mientras la rehacen. |
| Miniaturas del Explorador | Las vistas previas de fotos y vídeos. |

**Revisa antes de marcarlo.** Estas categorías hay que marcarlas a mano:

| Categoría | Qué hace |
|---|---|
| Vaciar la papelera | Lo que hay en ella deja de poder recuperarse. |
| Cachés de programación | Las cachés globales de npm, Yarn, Gradle, Unity, NuGet, pip, Go… Tus proyectos no se tocan, pero la próxima compilación tardará más. |
| Desactivar la hibernación | Es lo mismo que `powercfg /h off`. Borra `hiberfil.sys` y se pierden «Hibernar» y el inicio rápido. Se vuelve a activar con `powercfg /h on`. |
| Puntos de restauración antiguos | Se queda el más reciente. La cifra es una estimación. |
| Componentes viejos de Windows | Es lo mismo que `DISM /Online /Cleanup-Image /StartComponentCleanup`. Tarda unos minutos y después ya no se pueden desinstalar las actualizaciones instaladas. |

Reglas que se cumplen siempre:

- Los ficheros en uso se saltan sin dar error.
- No se siguen ni se borran enlaces simbólicos ni uniones (*junctions*).
- Las categorías marcadas como «Necesita admin» solo se pueden limpiar en modo administrador.
- Al terminar, el árbol se actualiza con lo que se ha liberado.

**Para revisar a mano.** El limpiador también señala cosas grandes que no borra nunca, porque solo tú sabes si te sobran:

- Carpetas `Library` de proyectos de Unity y carpetas `node_modules`.
- Editores viejos de Unity.
- Discos virtuales de Docker y WSL, que no encogen solos aunque borres cosas dentro.
- Emuladores de Android.
- Instaladores e imágenes ISO en Descargas.
- La carpeta `Windows.old`.

Para ver cuánto liberaría sin abrir la ventana: `mfs.exe --clean`. Ese comando no borra nada.

## Actualizaciones

Al arrancar, como mucho una vez al día, el programa pregunta a GitHub si hay una versión nueva. Si la hay, aparece una barra con las novedades y el botón «Actualizar ahora».

- **Qué se envía:** solo una petición HTTPS a la API pública de GitHub (`api.github.com/repos/thecodemansion/my-folder-size/releases/latest`), con el nombre y la versión del programa en el User-Agent. No se envía nada de tu disco ni de tu equipo.
- **Cómo se instala:** descarga el nuevo `.exe` y comprueba su huella SHA-256. Si no coincide, no instala nada. Después cambia el programa por el nuevo y lo vuelve a abrir.
- **Cómo se desactiva:** en el menú `⋯` (arriba a la derecha), desmarca «Buscar actualizaciones al arrancar». Desde ese mismo menú puedes buscar actualizaciones cuando quieras.
- Si cierras la barra con la ✕, no vuelve a avisar de esa versión.

Los ajustes se guardan en `HKEY_CURRENT_USER\Software\MyFolderSize`.

## Línea de comandos

`MyFolderSize.exe` (con ventana):

```
MyFolderSize.exe [unidad o carpeta]
  --scan <ruta>          lo que se escanea al abrir (por defecto, la unidad de Windows)
  --mode auto|mft|walk   forzar la lectura de la MFT o el recorrido de carpetas
  --no-admin             no pedir permisos de administrador
  --clean                abrir el limpiador al acabar el escaneo
```

`mfs.exe` (consola, para scripts y pruebas):

```
mfs [--mode auto|mft|walk] [--top N] [--threads N] [--chunk KB] <unidad o carpeta>
mfs --clean      cuánto liberaría el limpiador (no borra nada)
mfs --version
```

## Compilar

Hace falta **Visual Studio 2022** con la carga de trabajo «Desarrollo para el escritorio con C++». Esa carga ya trae MSVC, el SDK de Windows y CMake.

```powershell
.\build.ps1          # Release: build\Release\MyFolderSize.exe y mfs.exe
.\build.ps1 -Debug   # Debug
```

El `.exe` se compila con el CRT estático (`/MT`), así que funciona en cualquier Windows 10 u 11 sin instalar nada más.

## Publicar una versión

1. Cambia la versión en `CMakeLists.txt`: `project(MyFolderSize VERSION x.y.z …)`.
2. Añade su apartado en `CHANGELOG.md`: `## [x.y.z] - AAAA-MM-DD` y debajo las novedades. Ese texto sale en GitHub y en la ventana de novedades del programa.
3. Ejecuta `.\release.ps1`. Compila, comprueba la versión del `.exe` y deja en `build\dist\` los dos `.exe`, la huella y las notas, pero no publica nada.
4. Si todo está bien, ejecuta `.\release.ps1 -Publish`. Crea la etiqueta `vx.y.z`, la sube y publica la release en GitHub con los dos `.exe` y la huella. Hace falta [GitHub CLI](https://cli.github.com/) con la sesión iniciada.

El actualizador busca en cada release un `.exe` con «MyFolderSize» en el nombre y su huella SHA-256: el campo `digest` que pone GitHub o, si falta, el fichero `.sha256`. Sin huella no actualiza.

## Microsoft Store

`.\store.ps1` compila la versión de la Store (`-DMFS_STORE=ON`, en `build\store`) y crea el paquete MSIX en `build\msix\`. Esa versión no busca actualizaciones en GitHub, porque las instala la Store, y no pide administrador al abrirse: lo pide el botón «Reiniciar como admin».

La identidad del paquete está en `msix\identidad.json`. Los pasos en Partner Center, los textos de la ficha y la justificación de las capacidades están en [msix/TIENDA.md](msix/TIENDA.md).

Las capturas de la ficha se hacen con `.\msix\capturas.ps1`, que usa una versión de demostración con un disco inventado (`MyFolderSizeDemo`) para que no salga ningún dato real.

## Estructura del código

| Fichero | Qué hace |
|---|---|
| `src/main.cpp` | Arranque, argumentos, elevación y bucle de mensajes |
| `src/model.*` | Árbol compacto en memoria: tamaños, ordenación, top de ficheros y tipos |
| `src/scan_mft.cpp` | Lectura directa de la MFT de NTFS (modo administrador) |
| `src/scan_walk.cpp` | Recorrido de carpetas con varios hilos (modo normal) |
| `src/volume.*` | Datos de las unidades |
| `src/clean.*` | Limpiador: categorías, medición y borrado |
| `src/update.*` | Consulta a GitHub, descarga, comprobación SHA-256 e instalación |
| `src/ui_main.cpp` | Ventana principal, barra de herramientas y barra de estado |
| `src/ui_tree.cpp` | Árbol de carpetas (ListView virtual) |
| `src/ui_treemap.cpp` | Mapa |
| `src/ui_lists.cpp` | Pestañas «Ficheros más grandes» y «Por tipo» |
| `src/ui_clean.cpp` | Ventana del limpiador |
| `src/ui_update.cpp` | Barra y ventanas de actualización, menú `⋯` y «Acerca de» |
| `src/actions.cpp` | Acciones del clic derecho |
| `src/format.*` | Formato de tamaños y números |
| `src/cli.cpp` | `mfs.exe`, la versión de consola |
| `src/demo.*` | Disco inventado de la versión de demostración (`MFS_DEMO`), para las capturas |
| `mockup/index.html` | Maqueta HTML de la interfaz |
| `web/` | La web del programa. Se publica sola en GitHub Pages al cambiar en `main` (`.github/workflows/pages.yml`) |
| `msix/` | Paquete de la Microsoft Store: plantilla del manifiesto, identidad, logos (`logos.ps1` los genera), capturas de la ficha (`capturas.ps1` las genera), logotipos y arte de la ficha (`arte.ps1` los genera) y guía de publicación |
| `store.ps1` | Crea el paquete MSIX |
