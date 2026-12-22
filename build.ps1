param(
    [switch]$Install,
    [switch]$ForceConfig,
    [switch]$Package,
    [ValidateSet("fr", "en", "zh-cn")]
    [string]$Lang = "fr",
    [string]$Version = "1.0.1",
    [string]$VodkaPluginsDir = "C:\Users\kaoth\AppData\Local\VODKA\plugins"
)

$ErrorActionPreference = "Stop"

$Root = $PSScriptRoot
$BuildDir = Join-Path $Root "build"
$ObjDir = Join-Path $BuildDir "obj"
$MhObjDir = Join-Path $ObjDir "minhook"
$DistDir = Join-Path $Root "dist"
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
    Write-Host "=== Installation ($Lang) dans $VodkaPluginsDir ===" -ForegroundColor Cyan
    if (-not (Test-Path $VodkaPluginsDir)) {
        throw "Dossier VODKA plugins introuvable: $VodkaPluginsDir"
    }
    $SrcDict = Join-Path $Root "assets\cop-scanner-$Lang.json"
    $SrcIni = Join-Path $Root "assets\$Lang\cop-scanner-subtitles.ini"
    Copy-Item $AsiPath (Join-Path $VodkaPluginsDir "cop-scanner-subtitles.asi") -Force
    Copy-Item $SrcDict (Join-Path $VodkaPluginsDir "cop-scanner-$Lang.json") -Force
    $DstIni = Join-Path $VodkaPluginsDir "cop-scanner-subtitles.ini"
    if ($ForceConfig -or -not (Test-Path $DstIni)) {
        Copy-Item $SrcIni $DstIni -Force
        Write-Host "Config copiée ($Lang): $DstIni"
    } else {
        Write-Host "Config existante conservée: $DstIni (utiliser -ForceConfig pour écraser)"
    }
    Write-Host "Installé avec succès !" -ForegroundColor Green
}

if ($Package) {
    Write-Host "=== Packaging v$Version (EN + FR + ZH-CN) ===" -ForegroundColor Cyan
    New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

    $InstallText = @{
        en = @"
GTA 6 Cop Scanner Subtitles v$Version (English Edition)
=====================================================

Requirements:
- GTA 6 (1.0.2.1) running on VODKA + VISE 0.9.0

Installation:
1. Copy these 3 files into your VODKA plugins folder
   (usually %LOCALAPPDATA%\VODKA\plugins\):
   - cop-scanner-subtitles.asi
   - cop-scanner-en.json
   - cop-scanner-subtitles.ini
2. Launch GTA 6 and activate the Cop Scanner app on your phone.

Notes:
- This English edition uses live RAM passthrough (no translation needed).
- Official mission/cutscene dialogue always keeps priority.
- Distant NPC police radios are filtered out by default (only_when_audible = true).
- To translate into another language, see TRANSLATING.md on GitHub.
"@
        fr = @"
GTA 6 Cop Scanner Subtitles v$Version (Édition Française)
=======================================================

Prérequis :
- GTA 6 (1.0.2.1) sur VODKA + VISE 0.9.0

Installation :
1. Copiez ces 3 fichiers dans le dossier plugins de VODKA
   (en général %LOCALAPPDATA%\VODKA\plugins\) :
   - cop-scanner-subtitles.asi
   - cop-scanner-fr.json
   - cop-scanner-subtitles.ini
2. Lancez GTA 6 et activez l'application Cop Scanner sur votre téléphone.

Notes :
- Traduction complète FR (Dispatch, Commentary & VCPD Helicopter).
- Les dialogues officiels de mission gardent toujours la priorité.
- Les radios PNJ lointaines sont filtrées par défaut (only_when_audible = true).
- Pour contribuer une autre langue, consultez TRANSLATING.md sur GitHub.
"@
        "zh-cn" = @"
GTA 6 Cop Scanner Subtitles v$Version (简体中文版)
=================================================

环境要求：
- GTA 6 (1.0.2.1)，运行于 VODKA + VISE 0.9.0

安装步骤：
1. 将以下 3 个文件复制到 VODKA 的 plugins 目录
   （通常位于 %LOCALAPPDATA%\VODKA\plugins\）：
   - cop-scanner-subtitles.asi
   - cop-scanner-zh-cn.json
   - cop-scanner-subtitles.ini
2. 启动 GTA 6，并在手机中打开 Cop Scanner 应用。

说明：
- 完整简体中文词典（Dispatch、Commentary 与 VCPD Helicopter）。
- 必须将 GTA 6 游戏语言设为中文以加载 CJK 字体包，否则 EFIGS 字体会显示方块（□□□）。
- 过场动画与活动中的官方字幕始终优先。
- 默认过滤听不见的远处 NPC 警用无线电（only_when_audible = true）。
"@
    }

    foreach ($Edition in @("en", "fr", "zh-cn")) {
        $Tag = $Edition.ToUpper()
        $Stage = Join-Path $BuildDir "pkg_$Edition"
        $ZipPath = Join-Path $DistDir "cop-scanner-subtitles-v$Version-$Tag.zip"
        if (Test-Path $Stage) { Remove-Item $Stage -Recurse -Force }
        if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }
        New-Item -ItemType Directory -Force -Path $Stage | Out-Null

        Copy-Item $AsiPath (Join-Path $Stage "cop-scanner-subtitles.asi") -Force
        Copy-Item (Join-Path $Root "assets\cop-scanner-$Edition.json") (Join-Path $Stage "cop-scanner-$Edition.json") -Force
        Copy-Item (Join-Path $Root "assets\$Edition\cop-scanner-subtitles.ini") (Join-Path $Stage "cop-scanner-subtitles.ini") -Force
        Copy-Item (Join-Path $Root "LICENSE") (Join-Path $Stage "LICENSE") -Force
        Set-Content -Path (Join-Path $Stage "INSTALL.txt") -Value $InstallText[$Edition] -Encoding UTF8

        Compress-Archive -Path (Join-Path $Stage "*") -DestinationPath $ZipPath -CompressionLevel Optimal
        Write-Host "Archive créée: $ZipPath" -ForegroundColor Green
    }
}
