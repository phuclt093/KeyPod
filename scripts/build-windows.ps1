param(
  [string]$Version = ""
)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
if (-not $Version) {
  $VerFile = Join-Path $Root "VERSION"
  if (Test-Path $VerFile) { $Version = (Get-Content $VerFile -TotalCount 1).Trim() } else { $Version = "1.0.12" }
}
$Build = Join-Path $Root "build-win"
$Dist = Join-Path $Root "dist"
New-Item -ItemType Directory -Force -Path $Dist | Out-Null

Write-Host "==> 1. Đang build KeyPod.exe v$Version (Portable Win32, không cần runtime ngoài)..."
cmake -S $Root -B $Build -DCMAKE_BUILD_TYPE=Release "-DKEYPOD_APP_VERSION=$Version"
cmake --build $Build --config Release
ctest --test-dir $Build -C Release --output-on-failure

$Exe = Join-Path $Build "Release\KeyPod.exe"
if (-not (Test-Path $Exe)) { $Exe = Join-Path $Build "KeyPod.exe" }
Copy-Item $Exe (Join-Path $Dist "KeyPod-Portable-$Version.exe") -Force
Write-Host "    [OK] Bản chạy ngay (Portable): $Dist\KeyPod-Portable-$Version.exe"

# 2. Tạo bộ cài nhấp đúp GUI bằng Inno Setup (nếu đã cài Inno Setup)
$Iscc = Get-Command iscc -ErrorAction SilentlyContinue
if (-not $Iscc) {
  $Candidates = @(
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "${env:ProgramFiles}\Inno Setup 6\ISCC.exe",
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
  )
  foreach ($c in $Candidates) {
    if (Test-Path $c) { $Iscc = $c; break }
  }
} else {
  $Iscc = $Iscc.Source
}

if ($Iscc) {
  Write-Host "==> 2. Đang đóng gói bộ cài nhấp đúp GUI (Inno Setup)..."
  $Iss = Join-Path $Root "packaging\windows\KeyPod.iss"
  & $Iscc "/DAppVersion=$Version" $Iss
  Write-Host "    [OK] Bộ cài nhấp đúp: $Dist\KeyPod-Setup-$Version.exe"
} else {
  Write-Host "==> Lưu ý: Chưa cài Inno Setup 6 nên chỉ tạo bản Portable."
  Write-Host "    Cài Inno Setup (winget install JRSoftware.InnoSetup) rồi chạy lại script này để tạo KeyPod-Setup-$Version.exe."
}
