param(
    [switch]$Install,
    [switch]$ForceConfig,
    [string]$VodkaPluginsDir = "C:\Users\kaoth\AppData\Local\VODKA\plugins"
)

$ErrorActionPreference = "Stop"

$Root = $PSScriptRoot
$BuildDir = Join-Path $Root "build"
$ObjDir = Join-Path $BuildDir "obj"
$MhObjDir = Join-Path $ObjDir "minhook"
$VcVars = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"

if (-not (Test-Path $VcVars)) {
    throw "vcvars64.bat introuvable: $VcVars"
}

New-Item -ItemType Directory -Force -Path $BuildDir, $ObjDir, $MhObjDir | Out-Null

# Run MSVC commands via a generated .bat file to avoid cmd.exe quote stripping with spaces in paths.
$BatPath = Join-Path $BuildDir "run_build.bat"
$AsiPath = Join-Path $BuildDir "cop-scanner-subtitles.asi"

$BatContent = @"
@echo off
call "$VcVars" >nul || exit /b 1
cd /d "$Root" || exit /b 1

echo === Compilation des tests unitaires ===
cl /nologo /std:c++20 /utf-8 /W4 /EHsc /MT /Isrc /Fobuild\obj\ /Febuild\test_core.exe tests\test_core.cpp src\text_sanitizer.cpp src\config.cpp src\dictionary.cpp src\subtitle_controller.cpp || exit /b 1

echo === Execution des tests unitaires ===
build\test_core.exe || exit /b 1

echo === Compilation de MinHook (x64) ===
cl /nologo /c /O2 /W3 /MT /Ithird_party\minhook\include /Ithird_party\minhook\src /Fobuild\obj\minhook\ third_party\minhook\src\buffer.c third_party\minhook\src\hook.c third_party\minhook\src\trampoline.c third_party\minhook\src\hde\hde64.c || exit /b 1

echo === Compilation de cop-scanner-subtitles.asi ===
cl /nologo /std:c++20 /utf-8 /O2 /W4 /EHsc /MT /LD /DUNICODE /D_UNICODE /Isrc /Ithird_party\minhook\include /Fobuild\obj\ /Febuild\cop-scanner-subtitles.asi src\text_sanitizer.cpp src\config.cpp src\dictionary.cpp src\subtitle_controller.cpp src\vicehook_api.cpp src\scanner_hooks.cpp src\dllmain.cpp build\obj\minhook\buffer.obj build\obj\minhook\hook.obj build\obj\minhook\trampoline.obj build\obj\minhook\hde64.obj /link /NOLOGO kernel32.lib || exit /b 1

echo === Verification des dependances DLL ===
dumpbin /NOLOGO /DEPENDENTS build\cop-scanner-subtitles.asi || exit /b 1
"@

Set-Content -Path $BatPath -Value $BatContent -Encoding Ascii
cmd /c "`"$BatPath`""
if ($LASTEXITCODE -ne 0) {
    throw "Échec du build (code $LASTEXITCODE)"
}

if ($Install) {
    Write-Host "=== Installation dans $VodkaPluginsDir ===" -ForegroundColor Cyan
    if (-not (Test-Path $VodkaPluginsDir)) {
        throw "Dossier VODKA plugins introuvable: $VodkaPluginsDir"
    }
    Copy-Item $AsiPath (Join-Path $VodkaPluginsDir "cop-scanner-subtitles.asi") -Force
    Copy-Item (Join-Path $Root "assets\cop-scanner-fr.json") (Join-Path $VodkaPluginsDir "cop-scanner-fr.json") -Force
    $DstIni = Join-Path $VodkaPluginsDir "cop-scanner-subtitles.ini"
    if ($ForceConfig -or -not (Test-Path $DstIni)) {
        Copy-Item (Join-Path $Root "assets\cop-scanner-subtitles.ini") $DstIni -Force
        Write-Host "Config copiée: $DstIni"
    } else {
        Write-Host "Config existante conservée: $DstIni (utiliser -ForceConfig pour écraser)"
    }
    Write-Host "Installé avec succès !" -ForegroundColor Green
}
