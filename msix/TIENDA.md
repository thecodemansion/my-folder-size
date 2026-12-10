# Publicar MyFolderSize en la Microsoft Store

El paquete es un MSIX que firma la propia Store, así que no hace falta comprar un certificado.

## La versión de la Store

`store.ps1` compila una variante del programa (`MFS_STORE`) que se diferencia de la de GitHub en tres cosas:

- **No busca actualizaciones en GitHub.** De eso se encarga la Store. El menú `⋯` solo tiene «Novedades» y «Acerca de».
- **No pide administrador al abrirse.** Microsoft no suele aprobar las apps que fuerzan la elevación al arrancar. La versión de la Store empieza en modo normal y el botón «Reiniciar como admin» pide permiso (UAC) cuando el usuario quiere el modo MFT.
- **Se relanza como administrador desde su entrada del menú Inicio** (`shell:AppsFolder\…!MyFolderSize`), para seguir dentro del paquete.

## Pasos

1. **Cuenta de desarrollador.** Entra en <https://storedeveloper.microsoft.com>, pulsa «Get started for free» y elige la cuenta individual, con una cuenta Microsoft personal. Para particulares es gratis. Piden verificar la identidad con el DNI y un selfie; hasta que termina, puedes preparar el envío pero no publicarlo.
2. **Reserva el nombre.** En Partner Center, ve a *Aplicaciones y juegos* → *Nueva aplicación* (MSIX o PWA) y escribe «MyFolderSize». Si está cogido, prueba otro; el nombre de la ficha puede ser distinto del nombre del programa.
3. **Copia la identidad del paquete.** Está en *Administración del producto* → *Identidad del producto*. Pon sus tres valores en [identidad.json](identidad.json) y cambia `"provisional"` a `false`:
   - `Package/Identity/Name` → `Name`
   - `Package/Identity/Publisher` → `Publisher` (empieza por `CN=`)
   - `Package/Properties/PublisherDisplayName` → `PublisherDisplayName`
4. **Crea el paquete.** Ejecuta `.\store.ps1`. Deja `build\msix\MyFolderSize_X.Y.Z.0_x64.msix`.
5. **Crea el envío** en Partner Center y rellena:
   - **Precios y disponibilidad:** gratis, en todos los mercados.
   - **Propiedades:**
     - Categoría: *Utilidades y herramientas*.
     - Política de privacidad: <https://thecodemansion.github.io/my-folder-size/privacidad.html>
     - Sitio web: <https://thecodemansion.github.io/my-folder-size/>
     - Contacto de soporte: `contacto@myaconsulting.tech`
   - **Clasificación por edades:** el cuestionario IARC. Es una utilidad sin contenido ni comunicación entre usuarios.
   - **Paquetes:** sube el `.msix`. Partner Center pedirá justificar las capacidades restringidas; los textos están más abajo.
   - **Ficha de la Store (español de España):** usa los textos y las capturas de abajo, en ese orden. La primera es la que sale en los resultados de búsqueda.
   - **Opciones de envío** → *Notas para la certificación:* el texto de abajo.
6. **Envíalo.** La certificación tarda hasta unos tres días laborables.

Para probar antes de publicar, en *Disponibilidad* puedes dejar la ficha oculta o limitada a un público privado. Así se instala desde la Store solo con el enlace.

## Textos de la ficha

**Descripción**

> MyFolderSize te enseña qué ocupa tu disco. Escanea la unidad entera y la ordena en un árbol de carpetas por tamaño y en un mapa de bloques: cada fichero es un rectángulo de su tamaño, coloreado por tipo, así que lo grande salta a la vista.
>
> Con permisos de administrador lee directamente la MFT de NTFS, el índice de todos los ficheros, y analiza millones de ficheros en segundos, incluidas las carpetas protegidas del sistema. Sin administrador recorre las carpetas con varios hilos.
>
> Además:
> • Los ficheros más grandes del disco o de una carpeta.
> • Cuánto ocupa cada tipo: vídeos, juegos, cachés, documentos…
> • Clic derecho para abrir, ver en el Explorador, copiar la ruta, enviar a la papelera o volver a escanear.
> • Un limpiador que solo vacía temporales, cachés y lo que Windows vuelve a crear, y que pide confirmación antes de borrar. Tus documentos, fotos y proyectos no se tocan.
>
> El análisis se hace en tu equipo: MyFolderSize no tiene cuentas, ni anuncios, ni estadísticas de uso.

**Características** (una por línea)

- Árbol de carpetas ordenado por tamaño, con espacio en disco, porcentaje, ficheros y fechas
- Mapa del disco (treemap) con colores por tipo de fichero y zoom
- Lectura directa de la MFT de NTFS con permisos de administrador
- Los 1000 ficheros más grandes y el desglose por tipo
- Limpiador de temporales y cachés que no toca tus ficheros
- Sin cuentas, sin anuncios y sin estadísticas de uso

**Palabras clave:** espacio en disco · analizador de disco · tamaño de carpetas · liberar espacio · limpiador · treemap · almacenamiento

**Novedades de esta versión:** las viñetas de la versión en [CHANGELOG.md](../CHANGELOG.md).

## Capturas

Están en [capturas/](capturas/), en PNG de 1920×1080 (la Store pide al menos 1366×768). Súbelas en este orden y pega en cada una su texto; la Store admite hasta 200 caracteres.

| Captura | Texto |
|---|---|
| `1-disco.png` | Todo el disco de un vistazo: las carpetas ordenadas por tamaño y un mapa en el que cada fichero es un bloque de su tamaño, coloreado por tipo. |
| `2-mapa.png` | Entra en cualquier carpeta del mapa y mira qué la llena. Con «Subir» o la ruta de arriba vuelves atrás. |
| `3-ficheros.png` | Los ficheros más grandes del disco, estén donde estén. Con doble clic los encuentras en el árbol. |
| `4-tipos.png` | Cuánto ocupa cada tipo de fichero: juegos, vídeos, discos virtuales, cachés… |
| `5-liberar.png` | Libera espacio sin riesgo: solo temporales, cachés y lo que Windows vuelve a crear. Tus ficheros no se tocan. |

No salen datos de nadie: es un disco inventado, el de una usuaria «Ana». Para rehacerlas (por ejemplo, después de cambiar la interfaz) ejecuta `.\msix\capturas.ps1`:

- Compila `MyFolderSizeDemo`, una versión de demostración (`MFS_DEMO`, en [src/demo.cpp](../src/demo.cpp)) que no lee el disco: enseña el inventado. Su limpiador simula la limpieza y no borra nada, y en el clic derecho no se puede enviar a la papelera ni eliminar.
- Abre el programa, lo maneja solo y deja las cinco PNG en `msix\capturas\`. Con `-SinCompilar` usa el `.exe` que ya haya.
- Mientras trabaja, no muevas ni cierres su ventana.

## Justificación de las capacidades restringidas

Partner Center la pide al subir el paquete. Va en inglés porque la leen los revisores de Microsoft.

**runFullTrust**

> MyFolderSize is a native Win32 (C++) desktop application packaged with MSIX. It needs full trust to enumerate the file system with the standard Win32 APIs, show the Windows shell context actions (open, reveal in Explorer, recycle, properties) and run its disk cleaner.

**allowElevation**

> MyFolderSize does not elevate on launch. It starts with standard user rights and scans by walking folders. Only when the user clicks "Reiniciar como admin" (Restart as administrator) does it ask for elevation through the normal UAC prompt. With administrator rights it reads the NTFS Master File Table directly (\\.\C: volume handle), which is the only way to size protected system folders and to scan millions of files in seconds. The optional disk cleaner also needs it to empty system temp folders, Windows Update downloads and old restore points, always after an explicit confirmation. Everything works without elevation, with reduced accuracy for protected folders.

## Notas para la certificación

> The app opens and scans drive C: in normal mode (no elevation). The "Reiniciar como admin" button restarts it elevated to read the NTFS MFT. The broom button opens the disk cleaner: it measures each category first and deletes nothing until the user confirms. The app has no accounts, ads, telemetry or network access in the Store version.

## Si no aprueban allowElevation

Ejecuta `.\store.ps1 -SinElevacion` y vuelve a enviar el paquete. Antes hay que comprobar qué hace el botón «Reiniciar como admin» sin esa capacidad. Si no funciona, conviene ocultarlo en la versión de la Store.

## Probar el paquete en tu equipo

Windows no instala sin firma un paquete que contenga un `.exe` de escritorio. Hay dos formas de probarlo antes de enviarlo, y las dos cambian ajustes de seguridad del sistema:

- **Modo de desarrollador** (*Configuración* → *Sistema* → *Para desarrolladores*). Después, `Add-AppxPackage -Register build\msix\paquete\AppxManifest.xml`.
- **Firmarlo con un certificado propio** y añadirlo a *Personas de confianza* del equipo, que pide administrador. Después, instalar el `.msix` con doble clic.

Para quitarlo: `Get-AppxPackage MyFolderSize* | Remove-AppxPackage`.
