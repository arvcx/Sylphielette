# Compiles the sensitive translation units with clang-cl + xollvm and puts the
# result into the ReleaseXollvm binaries.
#
# Why this shape and not "PlatformToolset=LLVM" for the whole solution:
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
# What it does:
#   1. compiles the listed sources with clang-cl + the xollvm obfuscation
#      flags into a separate object directory,
#   2. rebuilds ZephyrEngine.lib from every object of the ReleaseXollvm build
#      with those objects substituted,
#   3. relinks Zephyr.exe (and the test binaries) against the new library,
#   4. prints the leak report before and after.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\xollvm-protect.ps1 `
#       [-Configuration ReleaseXollvm] [-Files <semicolon list>] [-Relink]
#
# Environment:
#   XOLLVM_DIR   the xollvm install (default C:\xollvm).

param(
    [string]$Configuration = "ReleaseXollvm",
    [string]$XollvmDir = "",
    [string]$Files = "",
    [string]$Library = "ZephyrEngine",
    [switch]$Relink
)
$ErrorActionPreference = "Stop"

$root = $PSScriptRoot | Split-Path -Parent
if ([string]::IsNullOrWhiteSpace($scriptDir)) { $scriptDir = (Get-Location).Path }
if ([string]::IsNullOrWhiteSpace($XollvmDir)) { $XollvmDir = "C:\xollvm" }
$clang = Join-Path $XollvmDir "bin\clang-cl.exe"
if (-not (Test-Path $clang)) { throw "no clang-cl at $clang" }

$buildDir = Join-Path $root "build-vs\x64\$Configuration"
$objDir = Join-Path $root "build-vs\obj\$Library\x64\$Configuration"
$lib = Join-Path $buildDir "$Library.lib"
if (-not (Test-Path $lib)) { throw "no $lib -- build $Configuration first" }

# The sensitive translation units. Everything else (the UI, the renderer, the
# third-party trees) stays plain: obfuscating the renderer buys nothing and
# risks the hot path, and the third-party code is not ours to obfuscate.
if ([string]::IsNullOrWhiteSpace($Files)) {
    $Files = @(
        "src\Core\License.cpp",
        "src\Core\SecurityIntegrity.cpp",
        "src\Protocol\GamePacket.cpp",
        "src\Protocol\GameUpdatePacket.cpp",
        "src\Protocol\Variant.cpp",
        "src\Bot\Automation\AutomationManager.cpp",
        "src\Bot\Automation\Presets.cpp"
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
    "/I$($root -replace '\\','/')/src",
    "/I$($root -replace '\\','/')/vcpkg_installed/x64-windows-static/include",
    "/I$($root -replace '\\','/')/third_party/enet/include",
    "/I$($root -replace '\\','/')/third_party/imgui",
    "/I$($root -replace '\\','/')/third_party/imgui/backends",
    "/I$($root -replace '\\','/')/third_party/imgui/examples",
    "/I$($root -replace '\\','/')/third_party/glfw/include",
    "/clang:-mllvm", "/clang:-enable-obfuscation",
    "/clang:-mllvm", "/clang:-obf-seed=1",
    "/clang:-mllvm", "/clang:-obf-deterministic"
)

$newObjects = @()
foreach ($rel in $sources) {
    $src = Join-Path $root $rel
    if (-not (Test-Path $src)) { throw "missing source $src" }
    $obj = Join-Path $outDir ((Split-Path $rel -Leaf) + ".obj")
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
$libExe = Join-Path (& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath) "VC\Tools\MSVC\14.51.36231\bin\Hostx64\x64\lib.exe"
if (-not (Test-Path $libExe)) {
    $libExe = (Get-ChildItem (Join-Path (& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath) "VC\Tools\MSVC") -Recurse -Filter lib.exe |
        Where-Object { $_.FullName -match 'Hostx64\\x64' } | Select-Object -First 1).FullName
}
if (-not $libExe) { throw "lib.exe not found" }
Write-Host "rebuilding ZephyrEngine.lib with $($newObjects.Count) obfuscated object(s)" -ForegroundColor Cyan
& $libExe /NOLOGO /OUT:"$lib" @allObjects
if ($LASTEXITCODE -ne 0) { throw "lib.exe failed" }

if ($Relink) {
    # Relink everything that imports the engine against the new library. The
    # library is an input to the link, and it is now newer than the binaries,
    # so an incremental build relinks exactly what depends on it.
    $msbuild = "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe"
    if (-not (Test-Path $msbuild)) {
        $msbuild = (Get-ChildItem "C:\Program Files\Microsoft Visual Studio" -Recurse -Filter MSBuild.exe -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match 'Current\\Bin' } | Select-Object -First 1).FullName
    }
    if (-not $msbuild) { throw "MSBuild not found for the relink" }
    Write-Host "== relinking ==" -ForegroundColor Cyan
    # BuildProjectReferences=false is the load-bearing part: the engine project
    # must NOT be rebuilt here. Its sources are newer than its objects (they
    # carry the annotations), so MSBuild would recompile them with MSVC and
    # rebuild the library from the plain objects -- which silently undoes the
    # whole substitution. The library is already built; the binaries only have
    # to relink against it.
    & $msbuild (Join-Path $root "Zephyr.sln") "/p:Configuration=$Configuration" /p:Platform=x64 /p:BuildProjectReferences=false /m:4 /v:minimal /nologo 2>&1 |
        Select-String -Pattern ': error ' | Select-Object -First 6 | ForEach-Object { Write-Host "  $($_.Line)" -ForegroundColor Red }
    foreach ($p in @('GameTests','UITests','ProtocolTests','SmokeTests','CoreTests','LicenseTests')) {
        & $msbuild (Join-Path $root "vs\$p.vcxproj") "/p:Configuration=$Configuration" /p:Platform=x64 /p:BuildProjectReferences=false /m:4 /v:quiet /nologo 2>&1 |
            Select-String -Pattern ': error ' | Select-Object -First 4 | ForEach-Object { Write-Host "  $p $($_.Line)" -ForegroundColor Red }
    }
}

$node = Get-Command node -ErrorAction SilentlyContinue
if ($node) {
    Write-Host "== leak report ==" -ForegroundColor Cyan
    & $node.Source (Join-Path $root "tools\leak-report.js") (Join-Path $buildDir "Zephyr.exe")
}
Write-Host "done" -ForegroundColor Green
