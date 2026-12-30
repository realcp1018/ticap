# Package the same x64 binary that is distributed as the standalone EXE.
param(
    [string]$Executable = "$PSScriptRoot\..\..\bin\ticap.exe",
    [string]$Wix = 'wix'
)

$ErrorActionPreference = 'Stop'
$exe = Get-Item -LiteralPath $Executable
$version = $exe.VersionInfo.ProductVersion
if ($version -match '^\d{4}\.\d{2}\.\d{2}\.\d{6}$') {
    # MSI compares 8.8.16 bits. Keep timestamp builds in a separate upgrade family.
    $date = [datetime]::ParseExact($version, 'yyyy.MM.dd.HHmmss', [cultureinfo]::InvariantCulture)
    $seconds = ([datetimeoffset]$date).ToUnixTimeSeconds()
    $version = '{0}.{1}.{2}' -f ($seconds -shr 24), (($seconds -shr 16) -band 255), ($seconds -band 65535)
    $name = 'TiCap Dev (MSI)'
    $build = 'build-dev'
    $upgrade = 'BFD59EF6-DD04-42DF-9FFA-4D41F5133D72'
    $component = '872467A4-195B-480A-A490-7C437B1294D0'
} else {
    $name = 'TiCap (MSI)'
    $build = 'build'
    $upgrade = 'A0736B6B-DC50-4698-9A91-500572AD958E'
    $component = '368B4F16-3373-4FDD-BB4E-B9D956B6287B'
}

$output = Join-Path $exe.DirectoryName 'ticap-x64.msi'
$actions = Get-Item -LiteralPath "$($exe.DirectoryName)\$build\ticap_msi.dll"
& $Wix build "$PSScriptRoot\TiCap.wxs" -arch x64 -pdbtype none -out $output `
    -d "Actions=$($actions.FullName)" -d "AppVersion=$($exe.VersionInfo.ProductVersion)" `
    -d "Executable=$($exe.FullName)" -d "Name=$name" -d "Version=$version" `
    -d "UpgradeCode=$upgrade" -d "ComponentCode=$component"
if ($LASTEXITCODE) { throw 'WiX failed to build the MSI.' }
Write-Host "$name $version in $output"
