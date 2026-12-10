# Genera las imágenes de la ficha de la Store en msix\ficha\:
#   logo-300x300.png, logo-150x150.png, logo-71x71.png   el icono, a tamaño exacto
#   poster-1440x2160.png                                 arte de póster (la Store lo llama 9:16 y pide 720×1080 o 1440×2160)
#   caja-2160x2160.png                                   arte de caja 1:1
# Los logos se dibujan con formas (no se amplía web\icono.png). El póster y la caja son las páginas de msix\arte\,
# con recortes de las capturas de msix\capturas\: Edge, sin ventana, les hace la foto al tamaño exacto.
# Si cambian las capturas, ejecuta antes .\msix\capturas.ps1.
Add-Type -AssemblyName System.Drawing
$salida = Join-Path $PSScriptRoot 'ficha'
New-Item -ItemType Directory -Force $salida | Out-Null

function Col([int]$rgb) { [Drawing.Color]::FromArgb(255, ($rgb -shr 16) -band 255, ($rgb -shr 8) -band 255, $rgb -band 255) }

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

# El icono (medidas de web\icono.png, que es de 256 px): placa de pizarra y los tres bloques del mapa
function Icono($g, [float]$x, [float]$y, [float]$s) {
    $u = $s / 256
    $g.FillPath((New-Object Drawing.SolidBrush (Col 0x26303b)), (Redondo $x $y $s $s (45 * $u)))
    $g.FillRectangle((New-Object Drawing.SolidBrush (Col 0x1e88d1)), $x + 24.5 * $u, $y + 24.5 * $u, 107 * $u, 208 * $u)
    $g.FillRectangle((New-Object Drawing.SolidBrush (Col 0xe8742a)), $x + 141.5 * $u, $y + 24.5 * $u, 91 * $u, 114 * $u)
    $g.FillRectangle((New-Object Drawing.SolidBrush (Col 0x2e9d5b)), $x + 141.5 * $u, $y + 147.5 * $u, 91 * $u, 85 * $u)
}

function Lienzo([int]$w, [int]$h) {
    $b = New-Object Drawing.Bitmap $w, $h, ([Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [Drawing.Graphics]::FromImage($b)
    $g.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.CompositingQuality = [Drawing.Drawing2D.CompositingQuality]::HighQuality
    $g.Clear([Drawing.Color]::Transparent)
    return @{ B = $b; G = $g }
}

# Logo a tamaño exacto: se dibuja a 4× y se reduce, para que los bordes salgan limpios
function Logo([int]$lado) {
    $k = 4
    $grande = Lienzo ($lado * $k) ($lado * $k)
    Icono $grande.G 0 0 ($lado * $k)
    $grande.G.Dispose()
    $l = Lienzo $lado $lado
    $attr = New-Object Drawing.Imaging.ImageAttributes
    $attr.SetWrapMode([Drawing.Drawing2D.WrapMode]::TileFlipXY)
    $l.G.DrawImage($grande.B, (New-Object Drawing.Rectangle 0, 0, $lado, $lado), 0, 0, $grande.B.Width, $grande.B.Height, [Drawing.GraphicsUnit]::Pixel, $attr)
    $grande.B.Dispose()
    $l.G.Dispose()
    $l.B.Save((Join-Path $salida "logo-${lado}x${lado}.png"), [Drawing.Imaging.ImageFormat]::Png)
    $l.B.Dispose()
    "  logo-${lado}x${lado}.png"
}

# Foto de una página de msix\arte\ con Edge sin ventana, a escala 1 y al tamaño exacto
$edge = @("${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe", "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe") |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $edge) { throw 'No encuentro Microsoft Edge: hace falta para el póster y la caja.' }
$perfil = Join-Path $env:TEMP 'myfoldersize-arte'  # perfil aparte: no toca el Edge que tengas abierto
function Foto([string]$pagina, [int]$w, [int]$h, [string]$nombre) {
    $png = Join-Path $salida $nombre
    if (Test-Path $png) { Remove-Item $png }
    $url = ([Uri](Join-Path $PSScriptRoot "arte\$pagina")).AbsoluteUri
    Start-Process -FilePath $edge -Wait -NoNewWindow -RedirectStandardError (Join-Path $perfil 'edge.log') -ArgumentList @(
        '--headless=new', '--disable-gpu', '--hide-scrollbars', '--no-first-run', "--user-data-dir=`"$perfil`"",
        '--force-device-scale-factor=1', "--window-size=$w,$h", '--virtual-time-budget=3000', "--screenshot=`"$png`"", $url)
    if (-not (Test-Path $png)) { throw "Edge no ha creado $nombre." }
    $i = [Drawing.Image]::FromFile($png)
    $ok = $i.Width -eq $w -and $i.Height -eq $h
    $i.Dispose()
    if (-not $ok) { throw "$nombre no ha salido de ${w}×${h}." }
    "  $nombre"
}

"Imágenes de la ficha en $salida"
foreach ($lado in 300, 150, 71) { Logo $lado }
New-Item -ItemType Directory -Force $perfil | Out-Null
Foto 'poster.html' 1440 2160 'poster-1440x2160.png'
Foto 'caja.html' 2160 2160 'caja-2160x2160.png'
