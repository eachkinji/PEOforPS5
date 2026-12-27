# PEOforPS5 一键 WSL 交叉编译脚本
# 用法：在 Windows PowerShell 中运行 .\build_wsl.ps1
param(
    [string]$SdkPath = "/opt/ps5-payload-sdk",
    [string]$FruitBasketPath = "../FruitBasket",
    [switch]$Clean
)

$ErrorActionPreference = "Stop"
$peoVersion = (Select-String -LiteralPath (Join-Path $PSScriptRoot 'Makefile') -Pattern '^PEO_VERSION\s+\?= (\S+)').Matches[0].Groups[1].Value

# 1. 检测 WSL 可用性
$wslList = & wsl -l -q 2>&1
if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace(($wslList -join ""))) {
    Write-Host "[未检测到 WSL Linux 发行版]" -ForegroundColor Yellow
    Write-Host "请先在管理员 PowerShell 中运行以下命令安装 Ubuntu："
    Write-Host "  wsl --install -d Ubuntu"
    Write-Host "安装并初始化完成后，在 Ubuntu 中执行："
    Write-Host "  sudo apt update && sudo apt install -y clang lld llvm make python3 python3-pil python3-numpy git curl"
    Write-Host "  # 从 https://github.com/ps5-payload-dev/sdk/releases 下载 v0.50解压到 /opt/ps5-payload-sdk"
    Write-Host "  # 将 FruitBasket v0.3.7 检出到项目同级的 FruitBasket 目录，或指定 -FruitBasketPath"
    Write-Host "最后重新运行 .\build_wsl.ps1 即可生成 build\PEOforPS5_$peoVersion.elf。"
    exit 1
}

$winDir = $PSScriptRoot
Write-Host "[WSL 构建] $winDir | SDK $SdkPath" -ForegroundColor Cyan
if ($Clean) {
    & wsl --cd $winDir --exec make clean
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
& wsl --cd $winDir --exec make "PS5_PAYLOAD_SDK=$SdkPath" "FRUITBASKET_DIR=$FruitBasketPath" syntax-check loader-check all test phone-check
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

& wsl --cd $winDir --exec python3 tools/package_phone.py
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "[构建完成]" -ForegroundColor Green
Write-Host "  PS5 Payload: $winDir\build\PEOforPS5_$peoVersion.elf"
