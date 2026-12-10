# Genera los logos del paquete MSIX (msix\Assets) a partir del icono de 256 px (web\icono.png).
# Solo hace falta volver a ejecutarlo si cambia el icono: los PNG van en el repositorio.
Add-Type -AssemblyName System.Drawing
$root = Split-Path $PSScriptRoot -Parent
$src = [System.Drawing.Image]::FromFile("$root\web\icono.png")
$out = "$PSScriptRoot\Assets"
New-Item -ItemType Directory -Force $out | Out-Null
Get-ChildItem $out -Filter *.png | Remove-Item

# $frac: lado del icono respecto al alto del logo (1 = lo llena; los mosaicos lo llevan con aire alrededor)
function New-Logo([string]$name, [int]$w, [int]$h, [double]$frac) {
    $bmp = New-Object System.Drawing.Bitmap $w, $h, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)
    $s = [int][math]::Round($h * $frac)
    $rect = New-Object System.Drawing.Rectangle ([int](($w - $s) / 2)), ([int](($h - $s) / 2)), $s, $s
    $attr = New-Object System.Drawing.Imaging.ImageAttributes
    $attr.SetWrapMode([System.Drawing.Drawing2D.WrapMode]::TileFlipXY)  # sin halo en los bordes al reducir
    $g.DrawImage($src, $rect, 0, 0, $src.Width, $src.Height, [System.Drawing.GraphicsUnit]::Pixel, $attr)
    $g.Dispose()
    $bmp.Save("$out\$name", [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
}

foreach ($sc in 100, 200) {
    $k = $sc / 100
    New-Logo "Square44x44Logo.scale-$sc.png" (44 * $k) (44 * $k) 1
    New-Logo "Square150x150Logo.scale-$sc.png" (150 * $k) (150 * $k) 0.6
    New-Logo "Wide310x150Logo.scale-$sc.png" (310 * $k) (150 * $k) 0.6
    New-Logo "StoreLogo.scale-$sc.png" (50 * $k) (50 * $k) 1
}
# Barra de tareas, Inicio y Explorador: tamaños exactos, también sin la placa de color detrás (unplated)
foreach ($t in 16, 24, 32, 48, 256) {
    New-Logo "Square44x44Logo.targetsize-$t.png" $t $t 1
    New-Logo "Square44x44Logo.targetsize-${t}_altform-unplated.png" $t $t 1
}
$src.Dispose()
Get-ChildItem $out -Filter *.png | Format-Table Name, Length
