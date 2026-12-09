# Prepara una versión de MyFolderSize y, con -Publish, la publica en GitHub.
#   .\release.ps1            compila y deja en build\dist\ el .exe, su .sha256 y las notas. No publica nada.
#   .\release.ps1 -Publish   además crea la etiqueta vX.Y.Z, la sube y publica la release con GitHub CLI (gh).
# La versión sale de project() en CMakeLists.txt y las notas, de su apartado en CHANGELOG.md.
param([switch]$Publish)
$root = $PSScriptRoot
Set-Location $root
try { [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch {}

function Stop-Release([string]$msg) {
    Write-Host "ERROR: $msg" -ForegroundColor Red
    exit 1
}

# 1. Versión
$cmake = Get-Content "$root\CMakeLists.txt" -Raw -Encoding UTF8
if ($cmake -notmatch 'project\(MyFolderSize\s+VERSION\s+(\d+\.\d+\.\d+)') { Stop-Release 'No encuentro la versión en CMakeLists.txt.' }
$ver = $Matches[1]
$tag = "v$ver"

# 2. Notas: el apartado «## [X.Y.Z]» de CHANGELOG.md, hasta el siguiente «## »
$lines = @(Get-Content "$root\CHANGELOG.md" -Encoding UTF8)
$start = -1
for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match ('^## \[' + [regex]::Escape($ver) + '\]')) { $start = $i; break }
}
if ($start -lt 0) { Stop-Release "CHANGELOG.md no tiene el apartado «## [$ver] - fecha»." }
$end = $lines.Count
for ($i = $start + 1; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match '^## ') { $end = $i; break }
}
$notes = if ($end -gt $start + 1) { ($lines[($start + 1)..($end - 1)] -join "`n").Trim() } else { '' }
if (-not $notes) { Stop-Release "El apartado [$ver] de CHANGELOG.md está vacío." }

# 3. Compilar y comprobar que el .exe lleva esa versión
& "$root\build.ps1"
if ($LASTEXITCODE) { Stop-Release 'La compilación ha fallado.' }
$exe = "$root\build\Release\MyFolderSize.exe"
if (-not (Test-Path $exe)) { Stop-Release "No está $exe." }
$pv = (Get-Item $exe).VersionInfo.ProductVersion
if ($pv -ne $ver -and $pv -ne "$ver.0") {
    Stop-Release "El .exe dice que es la versión $pv y CMakeLists.txt dice $ver. Borra build\CMakeCache.txt y vuelve a probar."
}

$cli = "$root\build\Release\mfs.exe"
if (-not (Test-Path $cli)) { Stop-Release "No está $cli." }

# 4. build\dist: el programa, su huella, mfs.exe (la versión de consola) y las notas (UTF-8 sin BOM).
#    El actualizador elige el .exe que lleva «MyFolderSize» en el nombre, así que mfs.exe no le estorba.
$out = "$root\build\dist"
if (Test-Path $out) { Remove-Item $out -Recurse -Force -ErrorAction Stop }
New-Item -ItemType Directory $out -ErrorAction Stop | Out-Null
Copy-Item $exe, $cli $out -ErrorAction Stop
$hash = (Get-FileHash "$out\MyFolderSize.exe" -Algorithm SHA256).Hash.ToLowerInvariant()
$utf8 = New-Object System.Text.UTF8Encoding($false)
[IO.File]::WriteAllText("$out\MyFolderSize.exe.sha256", "$hash  MyFolderSize.exe`n", $utf8)
[IO.File]::WriteAllText("$out\notas.md", "$notes`n", $utf8)

$mb = '{0:N1} MB' -f ((Get-Item "$out\MyFolderSize.exe").Length / 1MB)
Write-Host ''
Write-Host "MyFolderSize $ver (etiqueta $tag)" -ForegroundColor Cyan
Write-Host "  $out\MyFolderSize.exe  ($mb)"
Write-Host "  SHA-256: $hash"
Write-Host "  $out\mfs.exe"
Write-Host ''
Write-Host 'Notas de la versión:' -ForegroundColor Cyan
Write-Host $notes
Write-Host ''

if (-not $Publish) {
    Write-Host 'No se ha publicado nada. Para publicarla: .\release.ps1 -Publish' -ForegroundColor Yellow
    exit 0
}

# 5. Publicar: el repositorio tiene que estar limpio y subido, y la etiqueta no puede existir
if (-not (Get-Command gh -ErrorAction SilentlyContinue)) { Stop-Release 'Falta GitHub CLI (gh): https://cli.github.com/' }
gh auth status *> $null
if ($LASTEXITCODE) { Stop-Release 'GitHub CLI no tiene la sesión iniciada: ejecuta «gh auth login».' }
if (git status --porcelain) { Stop-Release 'Hay cambios sin commit. Haz commit antes de publicar.' }
$branch = git rev-parse --abbrev-ref HEAD
$upstream = git rev-parse --abbrev-ref '@{u}' 2> $null
if ($LASTEXITCODE -or -not $upstream) { Stop-Release "La rama $branch no está subida: git push -u origin $branch" }
git fetch --quiet --tags origin
if ([int](git rev-list --count "$upstream..HEAD") -gt 0) { Stop-Release "La rama $branch tiene commits sin subir: haz git push antes." }
if (git tag --list $tag) { Stop-Release "La etiqueta $tag ya existe." }

git tag -a $tag -m "MyFolderSize $ver"
if ($LASTEXITCODE) { Stop-Release "No se ha podido crear la etiqueta $tag." }
git push origin $tag
if ($LASTEXITCODE) { Stop-Release "No se ha podido subir la etiqueta $tag." }
gh release create $tag "$out\MyFolderSize.exe" "$out\MyFolderSize.exe.sha256" "$out\mfs.exe" --verify-tag --title "MyFolderSize $ver" --notes-file "$out\notas.md"
if ($LASTEXITCODE) { Stop-Release "La etiqueta $tag está subida, pero la release no se ha creado. Créala a mano o con «gh release create $tag»." }
Write-Host "Publicada: https://github.com/thecodemansion/my-folder-size/releases/tag/$tag" -ForegroundColor Green
