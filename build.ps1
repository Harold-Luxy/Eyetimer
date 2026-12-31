param(
    [string]$OutDir = '',
    [switch]$SkipTests
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $root 'dist'
}
if (-not [System.IO.Path]::IsPathRooted($OutDir)) {
    $OutDir = Join-Path $root $OutDir
}
$OutDir = [System.IO.Path]::GetFullPath($OutDir).TrimEnd('\')
if (-not (Test-Path -LiteralPath $OutDir)) {
    New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
}

$exe = Join-Path $OutDir 'EyeTimer.exe'
$running = Get-Process -Name EyeTimer -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -and ($_.Path -ieq $exe) }
if ($running) {
    Write-Host ('ERROR: EyeTimer is running from ' + $exe + '; exit it before rebuilding.')
    exit 5
}

if (-not $SkipTests) {
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tests\run-tests.ps1')
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

$versionPath = Join-Path $root 'VERSION'
if (-not (Test-Path -LiteralPath $versionPath)) {
    Write-Host 'ERROR: VERSION file not found.'
    exit 4
}
$versionText = (Get-Content -LiteralPath $versionPath -Raw -Encoding UTF8).Trim()
if ($versionText -notmatch '^[Vv]?(\d+)\.(\d+)\.(\d+)(?:\.(\d+))?$') {
    Write-Host ('ERROR: invalid VERSION content: ' + $versionText)
    exit 4
}
$major = [int]$Matches[1]
$minor = [int]$Matches[2]
$patch = [int]$Matches[3]
$build = if ($Matches.Count -gt 4 -and $Matches[4]) { [int]$Matches[4] } else { 0 }
$fileVersion = '{0}.{1}.{2}.{3}' -f $major, $minor, $patch, $build
$productVersion = '{0}.{1}.{2}' -f $major, $minor, $patch

$vs = $null
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path -LiteralPath $vswhere) {
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Select-Object -First 1
    if ($vs) { $vs = $vs.Trim() }
}
if (-not $vs) {
    $candidates = @(
        'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools',
        'C:\Program Files\Microsoft Visual Studio\2022\BuildTools',
        'C:\Program Files\Microsoft Visual Studio\2022\Community',
        'C:\Program Files (x86)\Microsoft Visual Studio\2022\Community'
    )
    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath (Join-Path $candidate 'VC\Auxiliary\Build\vcvars64.bat')) {
            $vs = $candidate
            break
        }
    }
}
if (-not $vs) {
    Write-Host 'ERROR: Visual Studio C++ Build Tools not found.'
    exit 2
}
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path -LiteralPath $vcvars)) {
    Write-Host ('ERROR: vcvars64.bat not found under ' + $vs)
    exit 2
}

$srcDir = Join-Path $root 'src'
$objDir = Join-Path $root 'obj\native'
if (Test-Path -LiteralPath $objDir) {
    Remove-Item -LiteralPath $objDir -Recurse -Force
}
New-Item -ItemType Directory -Path $objDir -Force | Out-Null

$versionRc = Join-Path $objDir 'version.rc'
$versionRcText = @"
1 VERSIONINFO
FILEVERSION $major,$minor,$patch,$build
PRODUCTVERSION $major,$minor,$patch,$build
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS 0x40004L
FILETYPE 0x1L
FILESUBTYPE 0x0L
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904B0"
    BEGIN
      VALUE "CompanyName", "Harold-Luxy"
      VALUE "FileDescription", "EyeTimer"
      VALUE "FileVersion", "$fileVersion"
      VALUE "InternalName", "EyeTimer"
      VALUE "LegalCopyright", "MIT License"
      VALUE "OriginalFilename", "EyeTimer.exe"
      VALUE "ProductName", "EyeTimer"
      VALUE "ProductVersion", "$productVersion"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x0409, 1200
  END
END
"@
[System.IO.File]::WriteAllText($versionRc, $versionRcText, [System.Text.Encoding]::ASCII)

$appRes = Join-Path $objDir 'app.res'
$versionRes = Join-Path $objDir 'version.res'
$sources = @('main.cpp', 'config.cpp', 'display.cpp', 'eye_timer_core.cpp', 'log.cpp', 'render.cpp')
$sourceList = ($sources | ForEach-Object { '"' + (Join-Path $srcDir $_) + '"' }) -join ' '
$cmdFile = Join-Path $objDir 'build-last.cmd'
$lines = @(
    '@echo off',
    'setlocal',
    ('call "' + $vcvars + '" >nul 2>&1'),
    'if errorlevel 1 exit /b 3',
    ('pushd "' + $srcDir + '"'),
    ('rc /nologo /fo "' + $appRes + '" "app.rc"'),
    'set "RCERR=%ERRORLEVEL%"',
    'popd',
    'if not "%RCERR%"=="0" exit /b %RCERR%',
    ('rc /nologo /fo "' + $versionRes + '" "' + $versionRc + '"'),
    'if errorlevel 1 exit /b 4',
    ('cl /nologo /utf-8 /std:c++17 /O2 /MT /W3 /EHsc /Gy /DUNICODE /D_UNICODE /DNOMINMAX /I"' + $srcDir + '" /I"' + $objDir + '" ' + $sourceList + ' "' + $appRes + '" "' + $versionRes + '" /Fo"' + $objDir + '\\" /Fe"' + $exe + '" /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /OPT:REF /OPT:ICF gdiplus.lib shcore.lib shell32.lib user32.lib gdi32.lib advapi32.lib comctl32.lib wtsapi32.lib'),
    'exit /b %ERRORLEVEL%'
)
[System.IO.File]::WriteAllLines($cmdFile, [string[]]$lines, [System.Text.Encoding]::ASCII)
& cmd.exe /d /c ('"' + $cmdFile + '"')
$exitCode = $LASTEXITCODE
if ($exitCode -ne 0) {
    Write-Host ('Build failed (exit ' + $exitCode + '). Command file: ' + $cmdFile)
    exit $exitCode
}
if (-not (Test-Path -LiteralPath $exe)) {
    Write-Host 'Build finished but EyeTimer.exe was not created.'
    exit 3
}

$outConfig = Join-Path $OutDir 'config.json'
$defaultConfig = Join-Path $root 'config.json'
if (-not (Test-Path -LiteralPath $outConfig) -and (Test-Path -LiteralPath $defaultConfig)) {
    Copy-Item -LiteralPath $defaultConfig -Destination $outConfig -Force
}

Write-Host ('== EyeTimer ' + $versionText + ' built ==')
Get-Item -LiteralPath $exe | Select-Object FullName, Length, LastWriteTime
Get-Item -LiteralPath $outConfig -ErrorAction SilentlyContinue | Select-Object FullName, Length, LastWriteTime
exit 0
