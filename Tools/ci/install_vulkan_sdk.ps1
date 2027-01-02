# Installs the pinned LunarG Vulkan SDK on Windows (Docs/design/13-Testing.md section 13.8.2).
$ErrorActionPreference = 'Stop'
# The progress bar makes Invoke-WebRequest many times slower in Windows PowerShell.
$ProgressPreference = 'SilentlyContinue'

$version = ((Get-Content "$PSScriptRoot/versions.env") -match '^VULKAN_SDK_VERSION=') -replace '^VULKAN_SDK_VERSION=', ''
$file = "vulkansdk-windows-X64-$version.exe"
$installer = Join-Path ([System.IO.Path]::GetTempPath()) $file
$root = "C:\VulkanSDK\$version"

Invoke-WebRequest "https://sdk.lunarg.com/sdk/download/$version/windows/$file" -OutFile $installer -UseBasicParsing

$line = Get-Content "$PSScriptRoot/vulkan-sdk.sha256" | Where-Object { $_.EndsWith(" $file") }
if (-not $line) { throw "No checksum for '$file' in vulkan-sdk.sha256" }
$expected = ($line -split '\s+')[0]
$actual = (Get-FileHash $installer -Algorithm SHA256).Hash
if ($actual -ne $expected) { throw "Checksum mismatch for '$file': expected $expected, got $actual" }

$arguments = '--root', $root, '--accept-licenses', '--default-answer', '--confirm-command', 'install'
$process = Start-Process $installer -ArgumentList $arguments -Wait -PassThru
if ($process.ExitCode -ne 0) { throw "The Vulkan SDK installer exited with code $($process.ExitCode)" }

$loader = Get-ChildItem $root -Recurse -Filter vulkan-1.lib | Select-Object -First 1
if (-not $loader) { throw "No vulkan-1.lib under '$root'" }

$variables = "VULKAN_SDK=$root", "CMAKE_PREFIX_PATH=$root;$($loader.DirectoryName)"
if ($env:GITHUB_ENV) {
    $variables | Add-Content $env:GITHUB_ENV -Encoding utf8
    "$root\Bin" | Add-Content $env:GITHUB_PATH -Encoding utf8
}
else {
    $variables
    "PATH=$root\Bin;..."
}
