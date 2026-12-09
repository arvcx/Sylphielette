@echo off
rem ===========================================================================
rem  Builds the protected release: the ReleaseXollvm configuration with the
rem  string literals encrypted and the sensitive code obfuscated.
rem
rem  The order is fixed and it is not a preference:
rem
rem    1. build + protect (tools\xollvm-protect.ps1)
rem         the strings are encrypted, the tree is compiled from the rewritten
rem         copy, and the sensitive translation units are compiled a second
rem         time with clang-cl + xollvm and put into the library
rem    2. the six test suites
rem         a binary that has not passed them is not shipped, whatever else
rem         went right
rem    3. sign + manifest
rem         the signature goes on the protected image (the protector rewrites
rem         it, so a signature from before the protection is worthless), and
rem         the manifest hashes the bytes that are actually shipped
rem
rem  Usage:
rem    tools\build-release-olllvm.bat
rem
rem  Environment:
rem    ARVC_PFX_PASSWORD     the certificate password; without it the build
rem                           stops after the tests and nothing is signed
rem    ARVC_RELEASE_KEY      the release private key PEM (manifest signing)
rem    XOLLVM_DIR            the xollvm install (default C:\xollvm)
rem    ZEPHYR_BLA_CLI        optional path to bla-agents 3.7.0 dist\cli.js
rem    ZEPHYR_BLA_OUTPUT     new output path for the unsigned BLA candidate
rem ===========================================================================

setlocal EnableExtensions
set "ROOT=%~dp0.."
pushd "%ROOT%"

set "CONFIG=ReleaseXollvm"
set "BUILDDIR=build-vs\x64\%CONFIG%"
set "EXE=%ROOT%\%BUILDDIR%\Zephyr.exe"
if "%XOLLVM_DIR%"=="" set "XOLLVM_DIR=C:\xollvm"

echo.
echo == Zephyr protected release (%CONFIG%) ==
echo.

rem --------------------------------------------------------------------------
rem 0. Preconditions. A missing tool is reported here, not three steps later.
rem --------------------------------------------------------------------------
set "FAILED=0"

if not exist "%ProgramFiles%\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" (
    echo [x] MSBuild not found. Expected Visual Studio 18 Community.
    set "FAILED=1"
)
if not exist "%XOLLVM_DIR%\bin\clang-cl.exe" (
    echo [x] clang-cl not found at "%XOLLVM_DIR%\bin\clang-cl.exe".
    echo     Set XOLLVM_DIR, or install the xollvm toolchain.
    set "FAILED=1"
)
where node >nul 2>&1
if errorlevel 1 (
    echo [x] node not found. It is required: the literal encryption and the
    echo     leak report are node scripts.
    set "FAILED=1"
)
if "%FAILED%"=="1" goto :failed

rem --------------------------------------------------------------------------
rem 1. Build and protect.
rem --------------------------------------------------------------------------
echo [1/3] building and protecting ^(encrypt, obfuscate, relink^)...
powershell -ExecutionPolicy Bypass -File "tools\xollvm-protect.ps1" -Configuration %CONFIG% -Relink
if errorlevel 1 (
    echo [x] the build or the protection failed. Nothing below was run.
    goto :failed
)
if not exist "%EXE%" (
    echo [x] no executable at "%EXE%".
    goto :failed
)

rem --------------------------------------------------------------------------
rem 2. The six suites, on the protected binaries. A suite that fails stops
rem    the run: the plan does not allow a binary that has not passed them.
rem --------------------------------------------------------------------------
echo.
echo [2/3] running the six test suites...
set "SUITES=GameTests UITests ProtocolTests SmokeTests CoreTests LicenseTests"
if not exist "build-vs\logs" mkdir "build-vs\logs"
for %%S in (%SUITES%) do (
    echo     %%S...
    "%BUILDDIR%\%%S.exe" > "build-vs\logs\%%S.log" 2>&1
    if errorlevel 1 (
        echo [x] %%S exited with an error. The run stops here.
        type "build-vs\logs\%%S.log"
        goto :failed
    )
    findstr /R /X /C:"[1-9][0-9]* passed, 0 failed" "build-vs\logs\%%S.log" >nul
    if errorlevel 1 (
        echo [x] %%S did not pass. The run stops here: a binary that has not
        echo     passed the suites is not shipped.
        type "build-vs\logs\%%S.log"
        goto :failed
    )
)
echo     all six suites passed.

rem BLA changes the executable after the suites ran. Never sign it here:
rem the exact candidate still needs an independent runtime test.
if defined ZEPHYR_BLA_CLI (
    if not defined ZEPHYR_BLA_OUTPUT (
        echo [x] Set ZEPHYR_BLA_OUTPUT to a new candidate path.
        goto :failed
    )
    powershell -NoProfile -ExecutionPolicy Bypass -File "tools\bla-candidate.ps1" -BlaCli "%ZEPHYR_BLA_CLI%" -InputExe "%EXE%" -Output "%ZEPHYR_BLA_OUTPUT%"
    if errorlevel 1 goto :failed
    echo BLA candidate created. Runtime test the candidate before signing.
    popd
    if /I not "%~1"=="--no-pause" pause
    exit /b 0
)

rem --------------------------------------------------------------------------
rem 3. Sign and stage the manifest. Both keys come from the environment; the
rem    password is never stored in this repository.
rem --------------------------------------------------------------------------
echo.
if "%ARVC_PFX_PASSWORD%"=="" (
    echo [3/3] SKIPPED: ARVC_PFX_PASSWORD is not set.
    echo.
    echo     The build is ready and tested:
    echo       %EXE%
    echo     but it is NOT signed, so it is not a production release. Set
    echo     ARVC_PFX_PASSWORD ^(and ARVC_RELEASE_KEY for the manifest^) and
    echo     run this again, or use tools\sign-zephyr.ps1 and
    echo     tools\make-release.ps1 by hand.
    echo.
    popd
    if /I not "%~1"=="--no-pause" pause
    exit /b 0
)

echo [3/3] signing and staging the release inventory...
powershell -ExecutionPolicy Bypass -File "tools\make-release.ps1" -Exe "%EXE%" -OutDir "dist\protected"
if errorlevel 1 (
    echo [x] signing or the manifest failed. This is NOT a production release.
    goto :failed
)

echo.
echo == done ==
echo     %EXE%
echo     dist\protected\release-manifest.json
echo     dist\protected\RELEASE-INVENTORY.txt
echo.
popd
if /I not "%~1"=="--no-pause" pause
exit /b 0

:failed
echo.
echo == FAILED ==
popd
if /I not "%~1"=="--no-pause" pause
exit /b 1
