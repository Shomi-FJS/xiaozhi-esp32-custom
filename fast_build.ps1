$ErrorActionPreference = "Continue"

foreach ($v in @('MSYSTEM','MINGW_PREFIX','MINGW_CHOST','MSYSCON')) {
    if (Test-Path "Env:$v") { Remove-Item "Env:$v" -ErrorAction SilentlyContinue }
}

$env:IDF_PATH = "D:\esp\t2"
$env:IDF_TOOLS_PATH = "D:\esp\espressif-tools"
$env:IDF_SKIP_CHECK_SUBMODULES = "1"

$py = "D:\esp\espressif-tools\python_env\idf6.1_py3.13_env\Scripts\python.exe"

$raw = & $py "D:\esp\t2\tools\activate.py" --export 2>&1
$exportFile = ($raw | Where-Object { "$_" -match '\.ps1\s*$' } | Select-Object -Last 1)
if (-not $exportFile) {
    Write-Output "ACTIVATE FAILED"
    $raw | ForEach-Object { Write-Output $_ }
    exit 1
}
. "$exportFile".Trim()

Set-Location "D:\esp\xiaozhi"

$t0 = Get-Date
Write-Output "=== ninja direct build (skip cmake reconfigure, -j2 to avoid OOM) ==="
ninja -C build -j 2 2>&1 | Select-Object -Last 15
$code = $LASTEXITCODE
$sec = [math]::Round(((Get-Date) - $t0).TotalSeconds, 1)
Write-Output "=== NINJA EXIT: $code in ${sec}s ==="
exit $code
