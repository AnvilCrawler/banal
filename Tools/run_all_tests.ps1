# Runs every test layer in CI order (Docs/design/13-Testing.md section 13.7.1).
param(
    [string]$Preset = 'debug',
    [switch]$SkipGpu,
    [switch]$SkipSlow,
    [switch]$KeepGoing
)
$ErrorActionPreference = 'Stop'

Set-Location (Join-Path $PSScriptRoot '..')
$build = "build/$Preset"
$editor = "$build/bin/BanalEditor.exe"
$summary = [System.Collections.Generic.List[object]]::new()

function Add-Result([string]$Name, [string]$Result, [string]$Duration) {
    $summary.Add([pscustomobject]@{ Step = $Name; Result = $Result; Duration = $Duration })
}

function Exit-WithSummary {
    $summary | Format-Table -AutoSize | Out-String | Write-Host
    if ($summary.Result -contains 'FAILED') { exit 1 }
    exit 0
}

# Native commands do not throw on failure by themselves.
function Invoke-Native([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "'$Program' exited with code $LASTEXITCODE" }
}

function Invoke-Step([string]$Name, [scriptblock]$Action) {
    Write-Host "==== $Name"
    $watch = [System.Diagnostics.Stopwatch]::StartNew()
    $result = 'PASSED'
    try { & $Action }
    catch {
        Write-Host $_
        $result = 'FAILED'
    }
    Add-Result $Name $result "$([int]$watch.Elapsed.TotalSeconds)s"
    if ($result -eq 'FAILED' -and -not $KeepGoing) { Exit-WithSummary }
}

# A layer without tests must not look as if it had passed.
function Invoke-Label([string]$Label) {
    $selection = @('--test-dir', $build, '-L', "^$Label`$")
    if ((& ctest @selection -N | Out-String) -match 'Total Tests: 0') {
        Add-Result $Label 'SKIPPED' 'no tests have this label yet'
        return
    }
    Invoke-Step $Label { Invoke-Native ctest ($selection + '--output-on-failure') }
}

Invoke-Step 'Build' {
    Invoke-Native cmake @('--preset', $Preset)
    Invoke-Native cmake @('--build', '--preset', $Preset)
}
Invoke-Step 'Static checks' {
    $data = (Resolve-Path 'Tests/Data').Path
    $sources = Get-ChildItem Banal, Editor, Runtime, Tools/BanalCTL, Tests -Recurse -File -Include *.h, *.cpp |
        Where-Object { -not $_.FullName.StartsWith($data) } | ForEach-Object { Resolve-Path -Relative $_.FullName }
    Invoke-Native clang-format (@('--dry-run', '--Werror') + $sources)
    Invoke-Native python @('Tools/check_includes.py')
    Invoke-Native python @('Tools/ci/check_test_labels.py', $build)
}
Invoke-Label 'Unit'
if ($SkipGpu) {
    foreach ($name in 'Gpu', 'Editor', 'Projects') { Add-Result $name 'SKIPPED' '-SkipGpu' }
}
else {
    Invoke-Label 'Gpu'
    Invoke-Label 'Editor'
    if ((Test-Path $editor) -and (& $editor --help | Out-String).Contains('--run-tests')) {
        Invoke-Step 'Projects' {
            Invoke-Native $editor @('--headless', '--project', 'Tests/Projects/FeatureTest/FeatureTest.bsproj', '--run-tests', '--coverage')
            foreach ($project in Get-ChildItem Tests/Projects/Samples -Recurse -Filter *.bsproj) {
                Invoke-Native $editor @('--headless', '--project', $project.FullName, '--run-tests')
            }
        }
    }
    else { Add-Result 'Projects' 'SKIPPED' 'BanalEditor has no --run-tests yet' }
}
if ($SkipSlow -or $SkipGpu) { Add-Result 'Slow' 'SKIPPED' '-SkipSlow or -SkipGpu' }
else { Invoke-Label 'Slow' }

Exit-WithSummary
