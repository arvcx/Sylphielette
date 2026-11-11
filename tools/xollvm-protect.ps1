# Builds the protected (ReleaseXollvm) binaries.
#
# Three things happen here, in this order:
#
#   1. String encryption. The source tree is copied to a shadow tree and every
#      string literal in it is rewritten into an encrypted blob that the
#      runtime decodes on demand (src/Core/EncryptedString.hpp). The git tree
#      keeps the plain literals, so the sources stay readable and the normal
#      Release build is untouched; only this build compiles the copy. The
#      shadow tree is what the whole build then compiles, so a literal that
#      lives in a header is encrypted in every translation unit that uses it.
#
#   2. Control-flow obfuscation. The sensitive translation units are compiled
#      a second time with clang-cl + xollvm and those objects replace the
#      plain ones in the static library.
#
#   3. Relink and measure.
#
# Why the hybrid toolset (clang-cl for a few files, MSVC for the rest):
#
#   * The Visual Studio "LLVM (clang-cl)" toolset component is not installed on
#     this machine and the installer needs elevation, which an unattended run
#     does not have. Without the toolset, MSBuild has no way to drive
#     clang-cl.
#   * Keeping the toolset on MSVC for everything else means the Release
#     hardening (Control Flow Guard, /GS, /sdl, ASLR, /Brepro, the MSVC STL,
#     the MSVC linker) is untouched, and clang-cl supports /guard:cf
#     (verified: `clang-cl /?` lists it and a /c /guard:cf compile succeeds),
#     so the obfuscated objects are CFG-instrumented too.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\xollvm-protect.ps1 `
#       [-Configuration ReleaseXollvm] [-Files <semicolon list>] `
#       [-Library ZephyrEngine] [-NoBuild] [-Relink] [-SkipEncrypt]
#
# Environment:
#   XOLLVM_DIR   the xollvm install (default C:\xollvm).

param(
    [string]$Configuration = "ReleaseXollvm",
    [string]$XollvmDir = "",
    [string]$Files = "",
    [string]$Library = "ZephyrEngine",
    [switch]$NoBuild,
    [switch]$Relink,
    [switch]$SkipEncrypt
)
$ErrorActionPreference = "Stop"

$root = $PSScriptRoot | Split-Path -Parent
if ([string]::IsNullOrWhiteSpace($XollvmDir)) { $XollvmDir = "C:\xollvm" }
$clang = Join-Path $XollvmDir "bin\clang-cl.exe"

$buildDir = Join-Path $root "build-vs\x64\$Configuration"
$objDir = Join-Path $root "build-vs\obj\$Library\x64\$Configuration"
$lib = Join-Path $buildDir "$Library.lib"

$msbuild = "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe"
if (-not (Test-Path $msbuild)) {
    $msbuild = (Get-ChildItem "C:\Program Files\Microsoft Visual Studio" -Recurse -Filter MSBuild.exe -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match 'Current\\Bin' } | Select-Object -First 1).FullName
}
if (-not $msbuild) { throw "MSBuild not found" }

# ---------------------------------------------------------------------------
# 1. The shadow tree: the sources with their string literals encrypted.
# ---------------------------------------------------------------------------
$shadowRootBase = Join-Path $root "build-vs\strcrypt"
$shadowBase = Join-Path $shadowRootBase "gen1"
$sourceRoot = Join-Path $root "src"
if (-not $SkipEncrypt) {
    $node = Get-Command node -ErrorAction SilentlyContinue
    if (-not $node) { throw "node is required to encrypt the string literals" }
    # A fresh generation directory every run. The previous one can still be
    # held open by a compiler process that has not shut down yet, and a
    # rewrite into a locked file fails on Windows; a new directory has no
    # locked files in it. The old generations are pruned at the end.
    $generation = 1
    while (Test-Path (Join-Path $shadowRootBase "gen$generation")) { $generation++ }
    $shadowBase = Join-Path $shadowRootBase "gen$generation"
    # The list comes from the filesystem, not from git: a file that is not
    # committed yet still has to reach the shadow tree (the runtime header is
    # the first example). The decoder itself is copied verbatim.
    $decoder = "src\Core\EncryptedString.hpp"
    $sources = Get-ChildItem (Join-Path $root "src") -Recurse -File -Include *.cpp,*.hpp |
        ForEach-Object { $_.FullName.Substring($root.Length + 1) } |
        Where-Object { $_ -ne $decoder } |
        Sort-Object
    if (-not $sources) { throw "no sources found under src" }
    Write-Host "== encrypting $($sources.Count) source file(s) into $shadowBase ==" -ForegroundColor Cyan
    & $node.Source (Join-Path $root "tools\encrypt-literals.js") --out $shadowBase --root $root --files ($sources -join ';')
    if ($LASTEXITCODE -ne 0) { throw "the literal encryption failed" }
    # The decoder goes into the shadow tree unchanged.
    $decoderOut = Join-Path $shadowBase $decoder
    New-Item -ItemType Directory -Force -Path (Split-Path $decoderOut -Parent) | Out-Null
    Copy-Item (Join-Path $root $decoder) $decoderOut -Force
    $sourceRoot = Join-Path $shadowBase "src"
    if (-not (Test-Path $sourceRoot)) { throw "no shadow tree at $sourceRoot" }
}
$sourceRootProperty = "/p:ZephyrSourceRoot=$sourceRoot"

# ---------------------------------------------------------------------------
# 2. Build the configuration from the shadow tree.
# ---------------------------------------------------------------------------
if (-not $NoBuild) {
    Write-Host "== building $Configuration from $sourceRoot ==" -ForegroundColor Cyan
    & $msbuild (Join-Path $root "Zephyr.sln") "/p:Configuration=$Configuration" /p:Platform=x64 $sourceRootProperty /m:4 /v:minimal /nologo 2>&1 |
        Select-String -Pattern ': error ' | Select-Object -First 8 | ForEach-Object { Write-Host "  $($_.Line)" -ForegroundColor Red }
    foreach ($p in @('GameTests','UITests','ProtocolTests','SmokeTests','CoreTests','LicenseTests')) {
        & $msbuild (Join-Path $root "vs\$p.vcxproj") "/p:Configuration=$Configuration" /p:Platform=x64 $sourceRootProperty /m:4 /v:minimal /nologo 2>&1 |
            Select-String -Pattern ': error ' | Select-Object -First 4 | ForEach-Object { Write-Host "  $p $($_.Line)" -ForegroundColor Red }
    }
}

# ---------------------------------------------------------------------------
# 3. The control-flow obfuscation of the sensitive translation units.
# ---------------------------------------------------------------------------
if (-not (Test-Path $clang)) { throw "no clang-cl at $clang" }
if (-not (Test-Path $lib)) { throw "no $lib -- build $Configuration first" }

# The sensitive translation units. Everything else (the renderer, the hot
# paths, the third-party trees) stays plain: obfuscating the renderer buys
# nothing and risks the hot path, and the third-party code is not ours to
# obfuscate.
if ([string]::IsNullOrWhiteSpace($Files)) {
    $Files = @(
        "src\Core\License.cpp",
        "src\Core\SecurityIntegrity.cpp",
        "src\Protocol\GameUpdatePacket.cpp",
        "src\Bot\Automation\Presets.cpp",
        "src\Bot\Automation\PlaceBreakTask.cpp",
        "src\Bot\Farming\FarmingEngine.cpp"
    ) -join ";"
}
$sources = $Files.Split(';') | Where-Object { -not [string]::IsNullOrWhiteSpace($_) }

$outDir = Join-Path $objDir "xollvm"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

# The flags. -enable-obfuscation runs the obfuscator inside the compile, and
# only functions carrying an `obf:` annotation are transformed. The seed makes
# the output reproducible, which is what /Brepro promises for the rest of the
# build.
$obfFlags = @(
    "/c",
    "/std:c++20", "/EHsc", "/MT", "/O2", "/guard:cf", "/Brepro",
    "/DWIN32", "/D_WINDOWS", "/DWINVER=0x0601", "/D_WIN32_WINNT=0x0601",
    "/DNTDDI_VERSION=NTDDI_WIN7", "/DNOMINMAX", "/DWIN32_LEAN_AND_MEAN",
    "/D_CRT_SECURE_NO_WARNINGS", "/D_WINSOCK_DEPRECATED_NO_WARNINGS",
    "/D_CRT_NONSTDC_NO_WARNINGS", "/DUNICODE", "/D_UNICODE", "/DNDEBUG",
    "/DOPENSSL_NO_FILENAMES",
    "/DZEPHYR_VERSION_MAJOR=0", "/DZEPHYR_VERSION_MINOR=1", "/DZEPHYR_VERSION_PATCH=0",
    "/I$($sourceRoot -replace '\\','/')",
    "/I$($root -replace '\\','/')/vcpkg_installed/x64-windows-static/include",
    "/I$($root -replace '\\','/')/third_party/enet/include",
    "/I$($root -replace '\\','/')/third_party/imgui",
    "/I$($root -replace '\\','/')/third_party/imgui/backends",
    "/I$($root -replace '\\','/')/third_party/glfw/include",
    "/clang:-mllvm", "/clang:-enable-obfuscation",
    "/clang:-mllvm", "/clang:-obf-seed=1",
    "/clang:-mllvm", "/clang:-obf-deterministic"
)

$newObjects = @()
foreach ($rel in $sources) {
    # The shadow tree holds the encrypted copy of the source. The paths in
    # $sources are relative to the repository root ("src\Core\License.cpp")
    # and the shadow tree mirrors it, so the copy is under the shadow base,
    # not under the source root (which is the include path).
    $src = Join-Path $shadowBase $rel
    if (-not (Test-Path $src)) { $src = Join-Path $root $rel }
    if (-not (Test-Path $src)) { throw "missing source $rel" }
    $obj = Join-Path $outDir ((Split-Path $rel -Leaf) + ".obj")
    # A stale object from an earlier run must not survive a failed compile:
    # the library would then carry an object built from an older source, and
    # the substitution would silently put the wrong code in the binary.
    if (Test-Path $obj) { Remove-Item $obj -Force }
    # The object is named after the source file so it cannot collide with the
    # MSVC object of the same translation unit (lib.exe replaces a member by
    # name, so the plain one has to be removed from the list, not overwritten).
    $clangArgs = $obfFlags + @($src, "/Fo$obj")
    Write-Host "obfuscating $rel" -ForegroundColor DarkGray
    # A native crash inside clang (the obfuscator's known failure mode) writes to
    # stderr, and with ErrorActionPreference=Stop that becomes a terminating
    # error that kills the whole run. The compile is therefore isolated: a crash
    # skips this file and the rest of the set still gets obfuscated.
    $compileOut = ""
    $compileCode = -1
    $previous = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        $compileOut = (& $clang @clangArgs 2>&1 | Out-String)
        $compileCode = $LASTEXITCODE
    } catch {
        $compileOut = $_.Exception.Message
        $compileCode = 1
    } finally {
        $ErrorActionPreference = $previous
    }
    if ($compileOut -match 'error|warning') {
        ($compileOut -split "`r?`n") | Where-Object { $_ -match 'error|warning' } | Select-Object -First 4 |
            ForEach-Object { Write-Host ("  " + $_.Trim()) -ForegroundColor Yellow }
    }
    if ($compileCode -ne 0) { Write-Host "  skipped (clang-cl failed or crashed)" -ForegroundColor Yellow; continue }
    if (-not (Test-Path $obj)) { Write-Host "  skipped (no object: the obfuscator crashed on this file)" -ForegroundColor Yellow; continue }
    $newObjects += $obj
}

# Rebuild the static library with the obfuscated objects substituted. lib.exe
# replaces a member with the same name, so the plain MSVC object of the same
# file is overwritten by the obfuscated one.
$allObjects = Get-ChildItem $objDir -Filter *.obj -Recurse |
    Where-Object { $_.FullName -notlike "$outDir*" } |
    ForEach-Object { $_.FullName }
foreach ($new in $newObjects) {
    # The MSVC object of the same translation unit is named after the source
    # without its extension ("AutomationManager.obj"), while clang's is named
    # after the file it was given ("AutomationManager.cpp.obj"). Both members
    # would otherwise end up in the library and the plain one would win the
    # symbol (LNK4006), which is the same as not obfuscating anything.
    $plainName = (Split-Path $new -Leaf) -replace '\.cpp\.obj$', '.obj'
    $plain = Join-Path $objDir $plainName
    if (Test-Path $plain) { $allObjects = $allObjects | Where-Object { $_ -ne $plain } }
    $allObjects += $new
}
$libExe = (Get-ChildItem (Join-Path (& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath) "VC\Tools\MSVC") -Recurse -Filter lib.exe |
    Where-Object { $_.FullName -match 'Hostx64\\x64' } | Sort-Object FullName | Select-Object -Last 1).FullName
if (-not $libExe) { throw "lib.exe not found" }
Write-Host "rebuilding $Library.lib with $($newObjects.Count) obfuscated object(s)" -ForegroundColor Cyan
# The library file is often still held by a linker that has not finished
# shutting down, and lib.exe cannot open a file that is locked. A stale
# linker is stopped and the write is retried.
Get-Process link -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
$libOk = $false
for ($attempt = 1; $attempt -le 6 -and -not $libOk; $attempt++) {
    & $libExe /NOLOGO /OUT:"$lib" @allObjects 2>&1 | Select-String -Pattern 'error|LNK' | Select-Object -First 3 | ForEach-Object { Write-Host "  $($_.Line)" -ForegroundColor Yellow }
    if ($LASTEXITCODE -eq 0) { $libOk = $true; break }
    Write-Host "  (the library is locked, retrying in 2s)" -ForegroundColor DarkGray
    Start-Sleep -Seconds 2
}
if (-not $libOk) { throw "lib.exe failed" }

if ($Relink) {
    Write-Host "== relinking ==" -ForegroundColor Cyan
    # BuildProjectReferences=false is the load-bearing part, and so is
    # building the application project instead of the solution: the solution
    # lists the engine project, and a solution build compiles it whatever
    # BuildProjectReferences says -- which would rebuild the library from the
    # plain objects and silently undo the whole substitution. The library is
    # already built; only the binaries have to relink against it.
    & $msbuild (Join-Path $root "vs\Zephyr.vcxproj") "/p:Configuration=$Configuration" /p:Platform=x64 /p:BuildProjectReferences=false $sourceRootProperty /m:4 /v:minimal /nologo 2>&1 |
        Select-String -Pattern ': error ' | Select-Object -First 6 | ForEach-Object { Write-Host "  $($_.Line)" -ForegroundColor Red }
    foreach ($p in @('GameTests','UITests','ProtocolTests','SmokeTests','CoreTests','LicenseTests')) {
        & $msbuild (Join-Path $root "vs\$p.vcxproj") "/p:Configuration=$Configuration" /p:Platform=x64 /p:BuildProjectReferences=false $sourceRootProperty /m:4 /v:quiet /nologo 2>&1 |
            Select-String -Pattern ': error ' | Select-Object -First 4 | ForEach-Object { Write-Host "  $p $($_.Line)" -ForegroundColor Red }
    }
}

$node = Get-Command node -ErrorAction SilentlyContinue
$leakOk = $true
if ($node) {
    Write-Host "== leak report ==" -ForegroundColor Cyan
    & $node.Source (Join-Path $root "tools\leak-report.js") (Join-Path $buildDir "Zephyr.exe")
    # The report exits 1 when the image still gives away too much, or when the
    # build tree path is in it. Either way this build is not a protected one.
    $leakOk = ($LASTEXITCODE -eq 0)
}

# The older shadow generations are pruned, and only the ones older than this
# run: a generation that is newer belongs to a run that is still going, and
# deleting it would pull the sources out from under that build. A compiler
# process can still hold a file in one of them, so the prune is best effort.
if (-not $SkipEncrypt -and (Test-Path $shadowRootBase)) {
    $thisGeneration = [int]([regex]::Match((Split-Path $shadowBase -Leaf), 'gen(\d+)').Groups[1].Value)
    Get-ChildItem $shadowRootBase -Directory | ForEach-Object {
        $match = [regex]::Match($_.Name, 'gen(\d+)')
        if (-not $match.Success) { return }
        if ([int]$match.Groups[1].Value -ge $thisGeneration) { return }
        try { Remove-Item $_.FullName -Recurse -Force -ErrorAction Stop }
        catch { Write-Host "  (could not prune $($_.Name))" -ForegroundColor DarkGray }
    }
}
Write-Host "done" -ForegroundColor Green
if (-not $leakOk) {
    Write-Host "the image still gives away too much: this build is not a protected one" -ForegroundColor Red
    exit 1
}
exit 0
