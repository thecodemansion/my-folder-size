# Prepara el paquete MSIX de MyFolderSize para la Microsoft Store.
#   .\store.ps1                compila la versión de la Store y deja el paquete en build\msix\
#   .\store.ps1 -SinElevacion  igual, pero sin la capacidad allowElevation (si la Store no la aprueba)
# La identidad del paquete sale de msix\identidad.json y la versión, de project() en CMakeLists.txt.
# El paquete va sin firmar: al publicarlo, lo firma la Microsoft Store.
param([switch]$SinElevacion)
$root = $PSScriptRoot
Set-Location $root
try { [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch {}

function Stop-Store([string]$msg) {
    Write-Host "ERROR: $msg" -ForegroundColor Red
    exit 1
}

# 1. Versión e identidad
$cmake = Get-Content "$root\CMakeLists.txt" -Raw -Encoding UTF8
if ($cmake -notmatch 'project\(MyFolderSize\s+VERSION\s+(\d+\.\d+\.\d+)') { Stop-Store 'No encuentro la versión en CMakeLists.txt.' }
$ver = $Matches[1]
$pkgVer = "$ver.0"  # la Store exige que el cuarto número sea 0
$id = Get-Content "$root\msix\identidad.json" -Raw -Encoding UTF8 | ConvertFrom-Json
foreach ($k in 'Name', 'Publisher', 'PublisherDisplayName') {
    if (-not $id.$k) { Stop-Store "Falta $k en msix\identidad.json." }
}

# 2. La versión de la Store, en build\store: sin el actualizador de GitHub y sin pedir administrador al arrancar
if (-not (Test-Path "$root\build\store\CMakeCache.txt")) {
    cmake -S $root -B "$root\build\store" -G "Visual Studio 17 2022" -A x64 -DMFS_STORE=ON
    if ($LASTEXITCODE) { Stop-Store 'No se ha podido configurar build\store.' }
}
cmake --build "$root\build\store" --config Release --target MyFolderSize --parallel -- /nologo /v:minimal
if ($LASTEXITCODE) { Stop-Store 'La compilación ha fallado.' }
$exe = "$root\build\store\Release\MyFolderSize.exe"
$pv = (Get-Item $exe).VersionInfo.ProductVersion
if ($pv -ne $ver -and $pv -ne $pkgVer) { Stop-Store "El .exe dice que es la versión $pv y CMakeLists.txt dice $ver." }

# 3. makeappx y makepri, del SDK de Windows más nuevo que haya
$tool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.*\x64\makeappx.exe" -ErrorAction SilentlyContinue |
    Sort-Object { [version]$_.Directory.Parent.Name } | Select-Object -Last 1
if (-not $tool) { Stop-Store 'No encuentro makeappx.exe: hace falta el SDK de Windows.' }
$bin = $tool.DirectoryName

# 4. El contenido del paquete: el programa, los logos y el manifiesto con la identidad y la versión
$out = "$root\build\msix"
$lay = "$out\paquete"
if (Test-Path $out) { Remove-Item $out -Recurse -Force -ErrorAction Stop }
New-Item -ItemType Directory "$lay\Assets" -Force -ErrorAction Stop | Out-Null
Copy-Item $exe $lay -ErrorAction Stop
Copy-Item "$root\msix\Assets\*.png" "$lay\Assets" -ErrorAction Stop
$elev = if ($SinElevacion) { '' } else { "`n    <rescap:Capability Name=`"allowElevation`" />" }
$xml = (Get-Content "$root\msix\AppxManifest.xml" -Raw -Encoding UTF8).
    Replace('{{NAME}}', [Security.SecurityElement]::Escape($id.Name)).
    Replace('{{PUBLISHER}}', [Security.SecurityElement]::Escape($id.Publisher)).
    Replace('{{PUBLISHER_NAME}}', [Security.SecurityElement]::Escape($id.PublisherDisplayName)).
    Replace('{{VERSION}}', $pkgVer).
    Replace('{{ELEVATION}}', $elev)
[IO.File]::WriteAllText("$lay\AppxManifest.xml", $xml, (New-Object System.Text.UTF8Encoding($false)))

# 5. resources.pri (para que Windows elija el logo de cada tamaño) y el .msix
& "$bin\makepri.exe" createconfig /cf "$out\priconfig.xml" /dq es-ES /pv 10.0.0 /o | Out-Null
if ($LASTEXITCODE) { Stop-Store 'makepri createconfig ha fallado.' }
& "$bin\makepri.exe" new /pr $lay /cf "$out\priconfig.xml" /mn "$lay\AppxManifest.xml" /of "$lay\resources.pri" /o | Out-Null
if ($LASTEXITCODE) { Stop-Store 'makepri new ha fallado.' }
$msix = "$out\MyFolderSize_${pkgVer}_x64.msix"
& "$bin\makeappx.exe" pack /d $lay /p $msix /o | Out-Null
if ($LASTEXITCODE) { Stop-Store 'makeappx no ha podido crear el paquete (mira el manifiesto en build\msix\paquete).' }

$mb = '{0:N1} MB' -f ((Get-Item $msix).Length / 1MB)
Write-Host ''
Write-Host "Paquete: $msix  ($mb)" -ForegroundColor Cyan
Write-Host "  Identidad: $($id.Name) · $($id.Publisher)"
Write-Host "  Versión:   $pkgVer"
Write-Host "  Capacidades: runFullTrust$(if (-not $SinElevacion) { ', allowElevation' })"
if ($id.provisional) {
    Write-Host ''
    Write-Host 'Identidad de prueba: antes de subirlo a la Store, copia en msix\identidad.json los datos de Partner Center' -ForegroundColor Yellow
    Write-Host '(Administración del producto > Identidad del producto) y pon "provisional": false. Ver msix\TIENDA.md.' -ForegroundColor Yellow
}
