# Builds dist\Sideswipe.exe and runs the tests.
#
#   powershell -File build.ps1            build and test
#   powershell -File build.ps1 -NoTest    build only
#
# Needs the Zig compiler, used here as a C compiler:  winget install zig.zig
param([switch]$NoTest)

$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

$zig = (Get-Command zig -ErrorAction SilentlyContinue | Select-Object -First 1).Source
if (-not $zig) {
    # winget puts zig here, but a shell opened before the install won't have it on PATH yet.
    $zig = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\zig.zig_*\zig-*\zig.exe" -ErrorAction SilentlyContinue |
        Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName
}
if (-not $zig) { throw 'Zig was not found. Install it with:  winget install zig.zig' }

function Invoke-Zig {
    & $zig @args
    if ($LASTEXITCODE -ne 0) { throw "zig $($args[0]) failed" }
}

New-Item -ItemType Directory -Force build, dist | Out-Null

$target = 'x86_64-windows-gnu'
$warnings = '-Wall', '-Wextra', '-Werror'
$sources = Get-ChildItem src\*.c | ForEach-Object { $_.FullName }

# Icon, version details and manifest.
Invoke-Zig rc /nologo /fo build\sideswipe.res res\sideswipe.rc

# If Sideswipe is running from dist, Windows won't let its file be replaced, but it can be
# renamed. The running copy carries on from the renamed file until you exit and start the new one.
Remove-Item dist\Sideswipe.old.exe -ErrorAction SilentlyContinue
if (Test-Path dist\Sideswipe.exe) {
    try { [IO.File]::Open("$PSScriptRoot\dist\Sideswipe.exe", 'Open', 'ReadWrite', 'None').Close() }
    catch {
        Move-Item dist\Sideswipe.exe dist\Sideswipe.old.exe -Force
        'Sideswipe is running: exit it from the tray and start dist\Sideswipe.exe to use this build.'
    }
}

# -Os and -s keep the exe small; the windows subsystem makes it a program with no console.
Invoke-Zig cc -target $target -std=c11 -Os -s -municode "-Wl,--subsystem,windows" @warnings `
    @sources build\sideswipe.res -o dist\Sideswipe.exe `
    -luser32 -lgdi32 -lshell32 -ladvapi32 -ldwmapi -lhid -lcomctl32
Remove-Item dist\Sideswipe.pdb -ErrorAction SilentlyContinue

$exe = Get-Item dist\Sideswipe.exe
"Built $($exe.FullName) ($([math]::Round($exe.Length / 1KB)) KB)"

if (-not $NoTest) {
    # The gesture and page-grouping logic have no Windows dependencies beyond a few types,
    # so the tests compile them directly and drive them with made-up input.
    $pure = Get-ChildItem src\gesture.c, src\strip.c, src\nav.c -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName }
    Invoke-Zig cc -target $target -std=c11 -O1 @warnings -Isrc tests\tests.c @pure -o build\tests.exe
    & build\tests.exe
    if ($LASTEXITCODE -ne 0) { throw 'Tests failed' }
}
