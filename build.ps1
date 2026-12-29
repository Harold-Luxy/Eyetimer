$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

Write-Host '== tests =='
dotnet run --project (Join-Path $root 'tests\EyeTimer.Tests\EyeTimer.Tests.csproj') -c Release
if ($LASTEXITCODE -ne 0) { throw 'tests failed' }

Write-Host '== publish =='
$dist = Join-Path $root 'dist'
$distConfig = Join-Path $dist 'config.json'
$savedConfig = $null
if (Test-Path -LiteralPath $distConfig) {
    $savedConfig = [System.IO.File]::ReadAllBytes($distConfig)
}
if (Test-Path -LiteralPath $dist) {
    $resolved = (Resolve-Path -LiteralPath $dist).Path
    $expected = [System.IO.Path]::GetFullPath($dist)
    if ($resolved -ne $expected) { throw "unexpected dist path: $resolved" }
    Remove-Item -LiteralPath $dist -Recurse -Force
}

dotnet publish (Join-Path $root 'src\EyeTimer\EyeTimer.csproj') `
    -c Release -r win-x64 --self-contained false `
    -p:PublishSingleFile=true -p:EnableSingleFileAnalyzer=false `
    -p:DebugType=None -p:DebugSymbols=false `
    -o $dist
if ($LASTEXITCODE -ne 0) { throw 'publish failed' }

if ($null -ne $savedConfig) {
    [System.IO.File]::WriteAllBytes($distConfig, $savedConfig)
} else {
    Copy-Item -LiteralPath (Join-Path $root 'config.json') -Destination $distConfig -Force
}

Write-Host ('== version: ' + (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw).Trim() + ' ==')
Write-Host '== done =='
Get-ChildItem -LiteralPath $dist | Select-Object Name, Length