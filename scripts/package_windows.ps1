param(
    [string]$BuildDir = "build\Release",
    [string]$OutDir = "dist",
    [string]$QtBinDir = ""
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

$ZipPath = Join-Path $OutDir "RemoteControl-windows-x64.zip"
if (Test-Path $ZipPath) { Remove-Item -Force $ZipPath }
Compress-Archive -Path "$StageDir\*" -DestinationPath $ZipPath

Write-Host "Portable Windows package created: $ZipPath"
