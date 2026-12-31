# Exercise two per-user development packages, optionally upgrading and uninstalling a running copy.
param([Parameter(Mandatory)][string]$PreviousMsi, [switch]$Running)

$ErrorActionPreference = 'Stop'
$installer = New-Object -ComObject WindowsInstaller.Installer
$name = 'TiCap Dev (MSI)'
$folder = Join-Path $env:LOCALAPPDATA $name
$exe = Join-Path $folder 'ticap.exe'
$menu = Join-Path ([Environment]::GetFolderPath('Programs')) "$name.lnk"
$startup = Join-Path ([Environment]::GetFolderPath('Startup')) "$name.lnk"
$registration = 'HKCU:\Software\TiCap.MSI'
$upgrade = '{BFD59EF6-DD04-42DF-9FFA-4D41F5133D72}'
$build = Get-Item -LiteralPath "$PSScriptRoot\..\bin"
$app = $null

# Check only the development MSI's registration and files, including its optional Startup link.
function Test-TiCapDevMsiPresent {
    return @($installer.RelatedProducts($upgrade)).Count -or (Test-Path -LiteralPath $folder) -or
        (Test-Path -LiteralPath $menu) -or (Test-Path -LiteralPath $startup) -or
        (Get-ItemProperty -LiteralPath $registration -ErrorAction SilentlyContinue).$name
}

if (Test-TiCapDevMsiPresent) {
    throw 'Remove the existing TiCap Dev MSI before running this test.'
}
if ($Running -and (Get-Process -Name ticap -ErrorAction SilentlyContinue)) {
    throw 'Quit TiCap before testing a running MSI installation.'
}

$packages = foreach ($path in $PreviousMsi, "$build\ticap-x64.msi") {
    $properties = @{ Path = (Get-Item -LiteralPath $path).FullName }
    $db = $installer.OpenDatabase($properties.Path, 0)
    $query = $db.OpenView('SELECT Property, Value FROM Property')
    $null = $query.Execute()
    while ($row = $query.Fetch()) { $properties[$row.StringData(1)] = $row.StringData(2) }
    $null = $query.Close()
    if ($properties.ProductName -ne $name -or $properties.UpgradeCode -ne $upgrade -or
        $installer.ProductState($properties.ProductCode) -ne -1) { throw 'Expected an uninstalled TiCap Dev MSI.' }
    $properties
}
if ([version]$packages[0].ProductVersion -ge [version]$packages[1].ProductVersion) {
    throw 'Use an older development MSI for the first installation.'
}

try {
    foreach ($package in $packages) {
        $process = Start-Process msiexec.exe -ArgumentList "/i `"$($package.Path)`" /qn /norestart" -WindowStyle Hidden -Wait -PassThru
        if ($process.ExitCode) { throw "MSI installation failed with $($process.ExitCode)." }
        if ($app -and !$app.WaitForExit(1000)) { throw 'Upgrade left the previous MSI process running.' }
        if ($installer.ProductState($package.ProductCode) -ne 5 -or
            $installer.ProductInfo($package.ProductCode, 'InstalledProductName') -ne $name -or
            (Get-ItemPropertyValue -LiteralPath $registration -Name $name) -ne $exe -or
            (New-Object -ComObject WScript.Shell).CreateShortcut($menu).TargetPath -ne $exe -or
            !(Test-Path -LiteralPath $exe)) { throw 'Unexpected MSI registration or Start menu target.' }
        Write-Host "Installed $name $($package.ProductVersion)"
        if ($package -eq $packages[0]) {
            Copy-Item -LiteralPath $menu -Destination $startup
        } elseif ($installer.ProductState($packages[0].ProductCode) -eq 5 -or !(Test-Path -LiteralPath $startup)) {
            throw 'Upgrade left the previous product installed or lost the Startup shortcut.'
        }
        if ($Running) {
            $app = Start-Process -FilePath $exe -ArgumentList '--tray' -WindowStyle Hidden -PassThru
            if (!$app.WaitForInputIdle(5000) -or $app.HasExited) { throw 'MSI tray instance did not start.' }
        }
    }
    if (![Linq.Enumerable]::SequenceEqual([IO.File]::ReadAllBytes($exe),
            [IO.File]::ReadAllBytes("$build\ticap.exe"))) { throw 'Installed EXE differs from the build.' }
} finally {
    foreach ($package in $packages) {
        if ($installer.ProductState($package.ProductCode) -eq 5) {
            $process = Start-Process msiexec.exe -ArgumentList "/x $($package.ProductCode) /qn /norestart" -WindowStyle Hidden -Wait -PassThru
            if ($process.ExitCode) { throw "MSI uninstall failed with $($process.ExitCode)." }
        }
    }
}
if ($app -and !$app.WaitForExit(1000)) { throw 'Uninstall left the MSI process running.' }
if (Test-TiCapDevMsiPresent) {
    throw 'Uninstall left files or registration behind.'
}
Write-Host 'Upgrade and uninstall verified. Registration, folder and shortcuts removed.'
