<#
  upload_alkometer.ps1
  Installerer det nødvendige (første gang), kompilerer alkometer.ino til Raspberry Pi Pico W
  og lægger .uf2-filen over på Picoen.

  Kør:  powershell -ExecutionPolicy Bypass -File .\upload_alkometer.ps1
        powershell -ExecutionPolicy Bypass -File .\upload_alkometer.ps1 -Ino "C:\sti\til\alkometer.ino"

  Parametre:
    -Ino         Sti til .ino-filen. Standard: alkometer.ino ved siden af scriptet, ellers i Overførsler.
    -KunKompiler Kompilér kun, upload ikke.
#>
param(
    [string]$Ino,
    [switch]$KunKompiler
)

# Bemærk: ingen global 'Stop', da Windows PowerShell 5.1 ellers gør stderr fra arduino-cli til fejl.
$Fqbn   = 'rp2040:rp2040:rpipicow'
$CoreUrl = 'https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json'

function Trin($tekst) { Write-Host "`n== $tekst" -ForegroundColor Cyan }
function Invoke-Cli {
    param([Parameter(ValueFromRemainingArguments = $true)][string[]]$Argumenter)
    & arduino-cli @Argumenter
    if ($LASTEXITCODE -ne 0) { throw "arduino-cli $($Argumenter -join ' ') fejlede (kode $LASTEXITCODE)" }
}

# ---------- Find .ino-filen ----------
if (-not $Ino) {
    $kandidater = @(
        (Join-Path $PSScriptRoot 'alkometer.ino'),
        (Join-Path $HOME 'Downloads\alkometer.ino')
    )
    $Ino = $kandidater | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $Ino -or -not (Test-Path $Ino)) {
    throw "Kan ikke finde alkometer.ino. Læg den ved siden af scriptet eller brug -Ino `"sti\til\filen.ino`"."
}
$Ino = (Resolve-Path $Ino).Path
Write-Host "Bruger sketch: $Ino"

# ---------- arduino-cli ----------
Trin 'Tjekker arduino-cli'
if (-not (Get-Command arduino-cli -ErrorAction SilentlyContinue)) {
    Write-Host 'arduino-cli mangler, installerer via winget ...'
    winget install --id ArduinoSA.CLI -e --accept-source-agreements --accept-package-agreements
    if ($LASTEXITCODE -ne 0) { throw 'winget kunne ikke installere arduino-cli.' }
    $env:Path = [Environment]::GetEnvironmentVariable('Path','Machine') + ';' +
                [Environment]::GetEnvironmentVariable('Path','User')
    if (-not (Get-Command arduino-cli -ErrorAction SilentlyContinue)) {
        throw 'arduino-cli er installeret, men findes ikke på PATH. Åbn et nyt PowerShell-vindue og kør scriptet igen.'
    }
}
Write-Host (arduino-cli version)

# ---------- RP2040-kerne ----------
Trin 'Tjekker RP2040-kernen'
if (-not (arduino-cli config dump 2>$null | Select-String -SimpleMatch $CoreUrl)) {
    arduino-cli config init 2>$null | Out-Null   # fejler stille, hvis config allerede findes
    Invoke-Cli config add board_manager.additional_urls $CoreUrl
}
$kerner = arduino-cli core list 2>$null
if (-not ($kerner | Select-String '^rp2040:rp2040')) {
    Write-Host 'Installerer rp2040:rp2040 (kan tage et par minutter) ...'
    Invoke-Cli core update-index
    Invoke-Cli core install rp2040:rp2040
} else {
    Write-Host 'rp2040:rp2040 er installeret.'
}

# ---------- Biblioteker ----------
Trin 'Tjekker biblioteker'
$libs = arduino-cli lib list 2>$null
foreach ($lib in 'Adafruit SSD1306', 'Adafruit GFX Library') {
    if ($libs | Select-String -SimpleMatch $lib) { Write-Host "$lib er installeret." }
    else { Invoke-Cli lib install $lib }
}

# ---------- Sketch-mappe ----------
# Arduino kræver, at .ino ligger i en mappe med samme navn.
$navn   = [IO.Path]::GetFileNameWithoutExtension($Ino)
$sketch = Join-Path $HOME "Documents\Arduino\$navn"
New-Item -ItemType Directory -Force $sketch -ErrorAction Stop | Out-Null
$maal = Join-Path $sketch "$navn.ino"
if ($Ino -ne $maal) { Copy-Item $Ino $maal -Force -ErrorAction Stop }

# ---------- Kompilér ----------
Trin "Kompilerer til $Fqbn"
$build = Join-Path $sketch 'build'
Invoke-Cli compile --fqbn $Fqbn --output-dir $build $sketch
$uf2 = Join-Path $build "$navn.ino.uf2"
if (-not (Test-Path $uf2)) { throw "Fandt ikke $uf2 efter kompilering." }
Write-Host "UF2: $uf2"

if ($KunKompiler) { Write-Host "`nFærdig (kun kompileret)." -ForegroundColor Green; return }

# ---------- Upload ----------
Trin 'Upload'
Write-Host 'Hold BOOTSEL nede, sæt Picoen i USB, og slip knappen.' -ForegroundColor Yellow
Write-Host 'Venter på drevet RPI-RP2 (Ctrl+C for at afbryde) ...'
do {
    Start-Sleep -Milliseconds 500
    $vol = Get-Volume -ErrorAction SilentlyContinue | Where-Object FileSystemLabel -eq 'RPI-RP2' | Select-Object -First 1
} until ($vol -and $vol.DriveLetter)

Start-Sleep 1
Copy-Item $uf2 "$($vol.DriveLetter):\" -Force -ErrorAction Stop
Write-Host "`nUploadet til $($vol.DriveLetter):. Picoen genstarter og starter opvarmningen." -ForegroundColor Green
Write-Host 'Forbind telefonen til Wi-Fi "Alkometer" og åbn den IP, der står på skærmen.'
