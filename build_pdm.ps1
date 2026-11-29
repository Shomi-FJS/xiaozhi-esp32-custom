$ErrorActionPreference = "Continue"

foreach ($v in @('MSYSTEM','MINGW_PREFIX','MINGW_CHOST','MSYSCON')) {
    if (Test-Path "Env:$v") {
        Remove-Item "Env:$v" -ErrorAction SilentlyContinue
    }
}

$env:IDF_PATH = "D:\esp\t2"
$env:IDF_TOOLS_PATH = "D:\esp\espressif-tools"
$env:IDF_SKIP_CHECK_SUBMODULES = "1"
$env:GIT_TERMINAL_PROMPT = "0"
$py = "D:\esp\espressif-tools\python_env\idf6.1_py3.13_env\Scripts\python.exe"

Write-Output "=== STEP 1: activate.py ==="
$raw = & $py "D:\esp\t2\tools\activate.py" --export 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Output "ACTIVATE FAILED exit=$LASTEXITCODE"
    $raw | ForEach-Object { Write-Output $_ }
    exit 1
}
$exportFile = ($raw | Where-Object { "$_" -match '\.ps1\s*$' } | Select-Object -Last 1)
if (-not $exportFile) {
    Write-Output "ERROR: export script path not found"
    $raw | ForEach-Object { Write-Output $_ }
    exit 1
}
$exportFile = "$exportFile".Trim()
Write-Output "export script: $exportFile"
. $exportFile

Write-Output "=== STEP 2: environment check ==="
Write-Output "IDF_PATH=$env:IDF_PATH"
$idfCmd = Get-Command idf.py -ErrorAction SilentlyContinue
Write-Output "idf.py=$($idfCmd.Source)"
$gcc = Get-Command xtensa-esp32s3-elf-gcc -ErrorAction SilentlyContinue
Write-Output "gcc=$($gcc.Source)"

if (-not $idfCmd) {
    Write-Output "ERROR: idf.py not in PATH"
    exit 1
}

Write-Output "=== STEP 3: idf.py build ==="
Set-Location "D:\esp\xiaozhi"
$logPath = "D:\esp\xiaozhi\build_pdm.log"
if (Test-Path $logPath) { Remove-Item $logPath -Force -ErrorAction SilentlyContinue }

# single-stream redirection to avoid Tee-Object pipe deadlock
idf.py build *> $logPath
$code = $LASTEXITCODE
Write-Output "=== BUILD EXIT CODE: $code ==="
if (Test-Path $logPath) {
    $tail = Get-Content $logPath -Tail 12 -ErrorAction SilentlyContinue
    $tail | ForEach-Object { Write-Output $_ }
}
exit $code
