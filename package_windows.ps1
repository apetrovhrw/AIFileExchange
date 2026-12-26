[CmdletBinding()]
param (
    [Parameter(Mandatory)][string]$BinDirectory,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [ValidateSet('Auto', 'Debug', 'Release')][string]$Configuration = 'Auto',
    [string]$QtBin = 'C:\Qt\6.10.2\mingw_64\bin',
    [string]$CompilerBin = 'C:\Qt\Tools\mingw1310_64\bin'
)

$ErrorActionPreference = 'Stop'
$bin = (Resolve-Path -LiteralPath $BinDirectory).Path
$qt = (Resolve-Path -LiteralPath $QtBin).Path
$compiler = (Resolve-Path -LiteralPath $CompilerBin).Path
$deploy = Join-Path $qt 'windeployqt.exe'
if (-not (Test-Path -LiteralPath $deploy -PathType Leaf)) {
    throw "windeployqt.exe not found at $deploy"
}
$names = 'FileExchangeControl.exe', 'FileExchangeSession.exe', 'FileExchangeServer.exe', 'tunnel-client.exe'
foreach ($name in $names) {
    if (-not (Test-Path -LiteralPath (Join-Path $bin $name) -PathType Leaf)) {
        throw "Executable missing from build: $name"
    }
}
if ($Configuration -eq 'Auto') {
    $objdump = Join-Path $compiler 'objdump.exe'
    if (-not (Test-Path -LiteralPath $objdump -PathType Leaf)) {
        throw "objdump.exe not found at $objdump. Specify the linked Qt runtime configuration."
    }
    $imports = & $objdump -p (Join-Path $bin 'FileExchangeControl.exe')
    if ($LASTEXITCODE -ne 0) {
        throw "objdump failed with exit code $LASTEXITCODE"
    }
    if ($imports -match 'DLL Name:\s+Qt6Cored\.dll') {
        $Configuration = 'Debug'
    } elseif ($imports -match 'DLL Name:\s+Qt6Core\.dll') {
        $Configuration = 'Release'
    } else {
        throw 'Cannot identify the linked Qt Core library.'
    }
}
Write-Host "Qt runtime mode: $Configuration"
if (Test-Path -LiteralPath $OutputDirectory) {
    throw "Choose a new output folder. Already exists: $OutputDirectory"
}
$output = (New-Item -ItemType Directory -Path $OutputDirectory).FullName
foreach ($name in $names) {
    Copy-Item -LiteralPath (Join-Path $bin $name) -Destination $output
}
$originalPath = $env:Path
try {
    $env:Path = "$qt;$compiler;$originalPath"
    $mode = '--' + $Configuration.ToLowerInvariant()
    # The Widgets-only application has no OpenGL or Direct3D rendering requirement.
    # Do not bundle optional software OpenGL or the system D3D shader compiler.
    & $deploy $mode --compiler-runtime --no-opengl-sw --no-system-d3d-compiler --dir $output (Join-Path $output 'FileExchangeControl.exe')
    if ($LASTEXITCODE -ne 0) {
        throw "windeployqt failed with exit code $LASTEXITCODE. Inspect the output before using it."
    }
} finally {
    $env:Path = $originalPath
}

$platform = if ($Configuration -eq 'Debug') { 'qwindowsd.dll' } else { 'qwindows.dll' }
if (-not (Test-Path -LiteralPath (Join-Path $output "platforms\$platform") -PathType Leaf)) {
    throw 'Windows Qt platform plugin is missing. Check that the build and deployment configurations match.'
}
foreach ($optionalGraphics in @('opengl32sw.dll', 'D3Dcompiler_47.dll')) {
    if (Test-Path -LiteralPath (Join-Path $output $optionalGraphics)) {
        throw "Unexpected optional graphics dependency deployed: $optionalGraphics"
    }
}
$manifest = foreach ($file in (Get-ChildItem -LiteralPath $output -Recurse -File | Sort-Object FullName)) {
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $file.FullName).Hash.ToLowerInvariant()
    $relative = $file.FullName.Substring($output.Length + 1).Replace('\', '/')
    "$hash  $relative"
}
$manifest | Set-Content -LiteralPath (Join-Path $output 'SHA256SUMS.txt') -Encoding UTF8
Write-Host "Portable files and SHA-256 manifest created in $output"
