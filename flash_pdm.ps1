$ErrorActionPreference = "Continue"

foreach ($v in @('MSYSTEM','MINGW_PREFIX','MINGW_CHOST','MSYSCON')) {
    if (Test-Path "Env:$v") { Remove-Item "Env:$v" -ErrorAction SilentlyContinue }
}

$env:IDF_PATH = "D:\esp\t2"
$env:IDF_TOOLS_PATH = "D:\esp\espressif-tools"
$env:IDF_SKIP_CHECK_SUBMODULES = "1"

$py = "D:\esp\espressif-tools\python_env\idf6.1_py3.13_env\Scripts\python.exe"

Write-Output "=== STEP 1: activate ESP-IDF ==="
$raw = & $py "D:\esp\t2\tools\activate.py" --export 2>&1
$exportFile = ($raw | Where-Object { "$_" -match '\.ps1\s*$' } | Select-Object -Last 1)
if (-not $exportFile) {
    Write-Output "ACTIVATE FAILED"
    $raw | ForEach-Object { Write-Output $_ }
    exit 1
}
. "$exportFile".Trim()
Write-Output "IDF_PATH=$env:IDF_PATH"

Write-Output "=== STEP 2: check COM3 free ==="
try {
    $sp = New-Object System.IO.Ports.SerialPort "COM3",115200
    $sp.ReadTimeout = 500
    $sp.Open()
    $sp.Close()
    Write-Output "COM3 is available"
} catch {
    Write-Output "COM3 BUSY or missing: $($_.Exception.Message)"
    exit 2
}

Write-Output "=== STEP 3: flash ==="
Set-Location "D:\esp\xiaozhi"
$logPath = "D:\esp\xiaozhi\flash_pdm.log"
if (Test-Path $logPath) { Remove-Item $logPath -Force -ErrorAction SilentlyContinue }

idf.py -p COM3 flash *> $logPath
$code = $LASTEXITCODE
Write-Output "=== FLASH EXIT CODE: $code ==="
if (Test-Path $logPath) {
    Get-Content $logPath -Tail 30 -ErrorAction SilentlyContinue | ForEach-Object { Write-Output $_ }
}
exit $code
