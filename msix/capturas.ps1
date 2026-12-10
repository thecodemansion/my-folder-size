# Capturas de la ficha de la Microsoft Store (1920×1080) hechas con la versión de demostración:
# un disco C: inventado (src/demo.cpp), sin ninguna ruta ni fichero de quien las hace.
# Compila MyFolderSizeDemo, la abre, la maneja con mensajes de ventana (no mueve el ratón ni pulsa teclas
# de verdad) y guarda los PNG en msix\capturas. Las leyendas de cada captura están en msix\TIENDA.md.
#   .\msix\capturas.ps1               compila y hace las capturas
#   .\msix\capturas.ps1 -SinCompilar  usa el MyFolderSizeDemo.exe que ya haya
param([switch]$SinCompilar)
$ErrorActionPreference = 'Stop'
$raiz = Split-Path -Parent $PSScriptRoot
$build = Join-Path $raiz 'build'
$exe = Join-Path $build 'Release\MyFolderSizeDemo.exe'
$salida = Join-Path $PSScriptRoot 'capturas'

if (-not $SinCompilar) {
    if (-not (Test-Path (Join-Path $build 'CMakeCache.txt'))) {
        cmake -S $raiz -B $build -G 'Visual Studio 17 2022' -A x64 | Out-Null
        if ($LASTEXITCODE) { throw 'No se ha podido configurar CMake.' }
    }
    cmake --build $build --config Release --target MyFolderSizeDemo | Out-Null
    if ($LASTEXITCODE) { throw 'No compila MyFolderSizeDemo.' }
}
if (-not (Test-Path $exe)) { throw "No está $exe" }
New-Item -ItemType Directory -Force $salida | Out-Null

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public static class Ventanas {
  public struct RECT { public int L, T, R, B; }
  public struct POINT { public int X, Y; }
  delegate bool EnumProc(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr p);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr h, int a, out RECT r, int size);
  [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ScreenToClient(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  [DllImport("user32.dll")] public static extern IntPtr SetProcessDpiAwarenessContext(IntPtr c);
  static string Clase(IntPtr h) { var b = new StringBuilder(256); GetClassName(h, b, 256); return b.ToString(); }
  // Ventana de primer nivel visible del proceso con esa clase
  public static IntPtr Ventana(uint pid, string cls) {
    IntPtr r = IntPtr.Zero;
    EnumWindows((h, p) => { uint q; GetWindowThreadProcessId(h, out q); if (q == pid && IsWindowVisible(h) && Clase(h) == cls) { r = h; return false; } return true; }, IntPtr.Zero);
    return r;
  }
  // Lo que se ve de la ventana, sin los bordes invisibles de Windows 11
  public static RECT Marco(IntPtr h) { RECT r; if (DwmGetWindowAttribute(h, 9, out r, 16) != 0) GetWindowRect(h, out r); return r; }
}
"@
[Ventanas]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null  # coordenadas en píxeles reales

$WM_KEYDOWN = 0x100; $WM_COMMAND = 0x111
$VK_RETURN = 0x0D; $VK_BACK = 0x08; $VK_RIGHT = 0x27
$ID_CANCEL = 103; $ID_TREE = 105; $ID_TOP = 106; $ID_TYPES = 107; $ID_MAP = 109; $ID_CLEAN = 110
$ANCHO = 1920; $ALTO = 1080
$VENTANA_W = 1712; $VENTANA_H = 963  # la ventana principal, a tamaño real (sin escalar) dentro del lienzo

function Esperar([scriptblock]$cond, [int]$seg, [string]$que) {
    $fin = (Get-Date).AddSeconds($seg)
    while (-not (& $cond)) {
        if ((Get-Date) -gt $fin) { throw "No llega: $que" }
        Start-Sleep -Milliseconds 200
    }
}
function Tecla([IntPtr]$h, [int]$vk) {
    [Ventanas]::PostMessage($h, $WM_KEYDOWN, [IntPtr]$vk, [IntPtr]0) | Out-Null
    Start-Sleep -Milliseconds 400
}
# Filas del árbol (LVM_GETITEMCOUNT) y la seleccionada (LVM_GETNEXTITEM con LVNI_SELECTED)
function Filas { [int][Ventanas]::SendMessage($tree, 0x1004, [IntPtr]0, [IntPtr]0) }
function Seleccionada { [int][Ventanas]::SendMessage($tree, 0x100C, [IntPtr](-1), [IntPtr]2) }
# Cambia de pestaña. Las pestañas las pinta la ventana principal a la derecha del árbol: se hace clic a lo
# largo de su fila hasta que se ve la lista de esa pestaña (no depende de la letra ni del tamaño de pantalla)
function Pestana([int]$i) {
    $objetivo = [Ventanas]::GetDlgItem($main, @($ID_MAP, $ID_TOP, $ID_TYPES)[$i])
    $esc = [Ventanas]::GetDpiForWindow($main) / 96.0
    $r = New-Object Ventanas+RECT
    [Ventanas]::GetWindowRect($tree, [ref]$r) | Out-Null
    $pt = New-Object Ventanas+POINT
    $pt.X = $r.R; $pt.Y = $r.T
    [Ventanas]::ScreenToClient($main, [ref]$pt) | Out-Null
    $y = $pt.Y + [int](20 * $esc)
    for ($dx = 20; $dx -le 400; $dx += 12) {
        if ([Ventanas]::IsWindowVisible($objetivo)) { Start-Sleep -Milliseconds 500; return }
        $l = [IntPtr](($y -shl 16) -bor ($pt.X + [int]($dx * $esc)))
        [Ventanas]::PostMessage($main, 0x201, [IntPtr]1, $l) | Out-Null  # WM_LBUTTONDOWN
        [Ventanas]::PostMessage($main, 0x202, [IntPtr]0, $l) | Out-Null  # WM_LBUTTONUP
        Start-Sleep -Milliseconds 150
    }
    if (-not [Ventanas]::IsWindowVisible($objetivo)) { throw "No se ha podido abrir la pestaña $i." }
}

# Captura de una ventana: la imagen de lo que se ve y su posición en la pantalla
function Capturar([IntPtr]$h) {
    $w = New-Object Ventanas+RECT
    [Ventanas]::GetWindowRect($h, [ref]$w) | Out-Null
    $m = [Ventanas]::Marco($h)
    $todo = New-Object Drawing.Bitmap ($w.R - $w.L), ($w.B - $w.T)
    $g = [Drawing.Graphics]::FromImage($todo)
    $dc = $g.GetHdc()
    [Ventanas]::PrintWindow($h, $dc, 2) | Out-Null  # PW_RENDERFULLCONTENT
    $g.ReleaseHdc($dc)
    $g.Dispose()
    $rc = New-Object Drawing.Rectangle ($m.L - $w.L), ($m.T - $w.T), ($m.R - $m.L), ($m.B - $m.T)
    $img = $todo.Clone($rc, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $todo.Dispose()
    return @{ Img = $img; X = $m.L; Y = $m.T }
}

function Redondo([float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
    $p = New-Object Drawing.Drawing2D.GraphicsPath
    $d = 2 * $r
    $p.AddArc($x, $y, $d, $d, 180, 90)
    $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
    $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $p.CloseFigure()
    return $p
}

# Lienzo de 1920×1080 en la pizarra de la marca; la primera ventana va centrada y las demás donde estaban respecto a ella
function Componer([object[]]$capas, [string]$nombre) {
    $lienzo = New-Object Drawing.Bitmap $ANCHO, $ALTO
    $g = [Drawing.Graphics]::FromImage($lienzo)
    $g.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::Half
    $fondo = New-Object Drawing.Drawing2D.LinearGradientBrush (New-Object Drawing.Point 0, 0), (New-Object Drawing.Point $ANCHO, $ALTO),
        ([Drawing.Color]::FromArgb(0x2b, 0x37, 0x46)), ([Drawing.Color]::FromArgb(0x16, 0x1d, 0x26))
    $g.FillRectangle($fondo, 0, 0, $ANCHO, $ALTO)
    $base = $capas[0]
    $ox = [int](($ANCHO - $base.Img.Width) / 2) - $base.X
    $oy = [int](($ALTO - $base.Img.Height) / 2) - $base.Y
    foreach ($c in $capas) {
        $x = $c.X + $ox; $y = $c.Y + $oy; $w = $c.Img.Width; $h = $c.Img.Height
        # sombra suave: capas casi transparentes cada vez más grandes
        $sombra = New-Object Drawing.SolidBrush ([Drawing.Color]::FromArgb(9, 0, 0, 0))
        for ($i = 30; $i -ge 2; $i -= 2) { $g.FillPath($sombra, (Redondo ($x - $i) ($y - $i + 16) ($w + 2 * $i) ($h + 2 * $i) (10 + $i))) }
        # la ventana, con las esquinas redondeadas de Windows 11
        $tex = New-Object Drawing.TextureBrush $c.Img, ([Drawing.Drawing2D.WrapMode]::Clamp)
        $tex.TranslateTransform($x, $y)
        $marco = Redondo $x $y $w $h 10
        $g.FillPath($tex, $marco)
        $g.DrawPath((New-Object Drawing.Pen ([Drawing.Color]::FromArgb(90, 0, 0, 0)), 1), $marco)
        $tex.Dispose()
    }
    $g.Dispose()
    $f = Join-Path $salida $nombre
    $lienzo.Save($f, [Drawing.Imaging.ImageFormat]::Png)
    $lienzo.Dispose()
    "  $nombre"
}

Get-Process MyFolderSizeDemo -ErrorAction SilentlyContinue | Stop-Process -Force
$p = Start-Process -FilePath $exe -PassThru
try {
    $pid32 = [uint32]$p.Id
    Esperar { [Ventanas]::Ventana($pid32, 'MyFolderSizeMain') -ne [IntPtr]::Zero } 20 'la ventana principal'
    $main = [Ventanas]::Ventana($pid32, 'MyFolderSizeMain')
    $tree = [Ventanas]::GetDlgItem($main, $ID_TREE)
    $map = [Ventanas]::GetDlgItem($main, $ID_MAP)
    # Escaneo terminado: el árbol tiene filas y «Cancelar» está desactivado
    Esperar { (Filas) -gt 5 -and (Seleccionada) -eq 0 -and -not [Ventanas]::IsWindowEnabled([Ventanas]::GetDlgItem($main, $ID_CANCEL)) } 30 'el final del escaneo'
    Start-Sleep -Milliseconds 800

    # Tamaño exacto de lo que se ve de la ventana
    $w = New-Object Ventanas+RECT
    [Ventanas]::GetWindowRect($main, [ref]$w) | Out-Null
    $m = [Ventanas]::Marco($main)
    $bordeW = ($w.R - $w.L) - ($m.R - $m.L); $bordeH = ($w.B - $w.T) - ($m.B - $m.T)
    [Ventanas]::SetWindowPos($main, [IntPtr]::Zero, $w.L, $w.T, $VENTANA_W + $bordeW, $VENTANA_H + $bordeH, 0x14) | Out-Null  # SWP_NOZORDER | SWP_NOACTIVATE
    Start-Sleep -Milliseconds 800

    "Capturas en $salida"
    # 1. Árbol con Users\Ana abierto y el mapa de todo el disco. En el árbol, → abre la carpeta y,
    # si ya está abierta, baja a la primera de dentro: C:\ → Users → (abrir) → Ana (fila 2) → (abrir)
    $filas0 = Filas
    for ($i = 0; $i -lt 8 -and -not ((Seleccionada) -eq 2 -and (Filas) -gt $filas0 + 8); $i++) { Tecla $tree $VK_RIGHT }
    if ((Seleccionada) -ne 2) { throw 'No se ha podido abrir Users\Ana en el árbol.' }
    Start-Sleep -Milliseconds 500
    Componer @(Capturar $main) '1-disco.png'

    # 2. El mapa entra en la carpeta seleccionada (Intro)
    Tecla $map $VK_RETURN
    Start-Sleep -Milliseconds 600
    Componer @(Capturar $main) '2-mapa.png'
    Tecla $map $VK_BACK

    # 3 y 4. Pestañas «Ficheros más grandes» y «Por tipo»
    Pestana 1
    Componer @(Capturar $main) '3-ficheros.png'
    Pestana 2
    Componer @(Capturar $main) '4-tipos.png'
    Pestana 0

    # 5. Liberar espacio, encima de la ventana principal, cuando ha terminado de medir
    [Ventanas]::PostMessage($main, $WM_COMMAND, [IntPtr]$ID_CLEAN, [IntPtr]0) | Out-Null
    Esperar { [Ventanas]::Ventana($pid32, 'MyFolderSizeClean') -ne [IntPtr]::Zero } 10 'la ventana de liberar espacio'
    Start-Sleep -Seconds 3
    $clean = [Ventanas]::Ventana($pid32, 'MyFolderSizeClean')
    Componer @((Capturar $main), (Capturar $clean)) '5-liberar.png'
} finally {
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
}
