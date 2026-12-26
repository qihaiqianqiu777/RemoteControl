param(
    [string]$BuildDir = "build\Release",
    [string]$OutDir = "dist",
    [string]$QtBinDir = "",
    [string]$AppVersion = "2.2.0",
    [switch]$SkipInstaller
)

$ErrorActionPreference = "Stop"

$StageDir = Join-Path $OutDir "RemoteControl-windows-x64"
if (Test-Path $StageDir) { Remove-Item -Recurse -Force $StageDir }
New-Item -ItemType Directory -Path $StageDir -Force | Out-Null

$Executables = @("RemoteQtClient.exe", "RemoteServer.exe", "RemoteRelay.exe")
foreach ($exe in $Executables) {
    $src = Join-Path $BuildDir $exe
    if (-not (Test-Path $src)) {
        throw "Missing executable: $src (please build Release first)"
    }
    Copy-Item $src $StageDir
}

# 复制构建目录中的第三方 DLL（FFmpeg / x264 / OpenSSL 等）
Get-ChildItem -Path $BuildDir -Filter "*.dll" -ErrorAction SilentlyContinue | ForEach-Object {
    Copy-Item $_.FullName $StageDir -Force
}

if (Test-Path "config.example.ini") {
    Copy-Item "config.example.ini" (Join-Path $StageDir "config.example.ini")
}
if (Test-Path "README.md") {
    Copy-Item "README.md" (Join-Path $StageDir "README.md")
}

# 自动部署 Qt6 运行时依赖
$Windeployqt = "windeployqt.exe"
if ($QtBinDir -ne "" -and (Test-Path (Join-Path $QtBinDir "windeployqt.exe"))) {
    $Windeployqt = Join-Path $QtBinDir "windeployqt.exe"
}
& $Windeployqt --release --no-translations --no-opengl-sw (Join-Path $StageDir "RemoteQtClient.exe")

# 1. 生成便携版 ZIP
$ZipPath = Join-Path $OutDir "RemoteControl-windows-x64.zip"
if (Test-Path $ZipPath) { Remove-Item -Force $ZipPath }
Compress-Archive -Path "$StageDir\*" -DestinationPath $ZipPath
Write-Host "Portable Windows package created: $ZipPath"

# 2. 生成一键安装包 .exe（Inno Setup 6，默认优先安装到 D:\RemoteControl 等非 C 盘）
if (-not $SkipInstaller) {
    $IssScript = "installer\RemoteControl.iss"
    if (Test-Path $IssScript) {
        $IsccCandidates = @(
            (Get-Command "ISCC.exe" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -ErrorAction SilentlyContinue),
            "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
            "${env:ProgramFiles}\Inno Setup 6\ISCC.exe",
            "${env:LOCALAPPDATA}\Programs\Inno Setup 6\ISCC.exe"
        ) | Where-Object { $_ -and (Test-Path $_) }

        if ($IsccCandidates.Count -gt 0) {
            $IsccExe = $IsccCandidates[0]
            $AbsStage = (Resolve-Path $StageDir).Path
            $AbsOut = (Resolve-Path $OutDir).Path
            Write-Host "Building Windows installer via $IsccExe (version $AppVersion)..."
            & $IsccExe "/DMyAppVersion=$AppVersion" "/DStageDir=$AbsStage" "/DOutDir=$AbsOut" $IssScript
            if ($LASTEXITCODE -ne 0) {
                throw "ISCC.exe failed with exit code $LASTEXITCODE"
            }
            $SetupExe = Join-Path $OutDir "RemoteControl-windows-x64-setup.exe"
            Write-Host "Windows one-click installer created: $SetupExe"
        } else {
            Write-Warning "Inno Setup 6 (ISCC.exe) not found; skipped .exe installer build."
        }
    }
}
