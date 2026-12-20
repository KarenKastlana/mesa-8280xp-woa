param(
    [Parameter(Mandatory)][string]$MesaSrc,
    [Parameter(Mandatory)][string]$BuildRoot,
    [string]$VsDevCmd = "$env:ProgramFiles\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat",
    [string]$LlvmBin = "$env:ProgramFiles\LLVM\bin",
    [string]$PythonExe = "python.exe",
    [string]$ToolsPath = "",
    [int]$Jobs = 6,
    [ValidateSet('gsl', 'wddm')][string]$Backend = 'gsl'
)

$ErrorActionPreference = 'Stop'
$MesaSrc = (Resolve-Path -LiteralPath $MesaSrc).Path
$BuildRoot = (New-Item -ItemType Directory -Force -Path $BuildRoot).FullName
$PythonExe = (Get-Command $PythonExe -CommandType Application | Select-Object -First 1).Source
$ToolsPath = "$(Split-Path $PythonExe -Parent);$ToolsPath"
$RepoRoot   = Split-Path $PSScriptRoot -Parent
$Arm64Ini   = Join-Path $RepoRoot "build-config\arm64-msvc.ini"
$Arm64EcIni = Join-Path $RepoRoot "build-config\arm64ec-msvc.ini"
$Arm64Dir   = Join-Path $BuildRoot "turnip-msvc-arm64"
$Arm64EcDir = Join-Path $BuildRoot "turnip-msvc-arm64ec"
$OutDir     = Join-Path $BuildRoot "turnip-arm64x"

$Backend = $Backend.ToLowerInvariant()
$MesonOpts = "-Dbuildtype=release -Dwrap_mode=nodownload -Dplatforms=windows -Dgallium-drivers= -Dvulkan-drivers=freedreno -Dfreedreno-kmds=$Backend -Dglx=disabled -Degl=disabled -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Dllvm=disabled -Dzstd=disabled -Dxmlconfig=disabled -Dexpat=disabled -Dzlib=enabled -Dshader-cache=enabled -Dbuild-tests=false"

# A cached Meson configuration retains its original KMD across builds.
foreach ($dir in @($Arm64Dir, $Arm64EcDir)) {
    if (Test-Path -LiteralPath "$dir\build.ninja") {
        $options = Get-Content -LiteralPath "$dir\meson-info\intro-buildoptions.json" -Raw | ConvertFrom-Json
        $configured = ($options | Where-Object name -eq 'freedreno-kmds').value
        if (($configured -join ',') -cne $Backend) {
            throw "Cached KMD differs from $Backend. Use a separate BuildRoot."
        }
    }
}

function Run-VsCmd([string]$inner) {
    $full = "call `"$VsDevCmd`" arm64 && set `"PATH=$LlvmBin;$ToolsPath;%PATH%`" && $inner"
    cmd.exe /d /c $full
    if ($LASTEXITCODE -ne 0) { throw "Command failed with exit code $LASTEXITCODE" }
}

# 1. Configure & build ARM64 (MSVC clang-cl)
if (-not (Test-Path "$Arm64Dir\build.ninja")) {
    Run-VsCmd "`"$PythonExe`" -m mesonbuild.mesonmain setup `"$Arm64Dir`" `"$MesaSrc`" --native-file `"$Arm64Ini`" $MesonOpts"
}
Run-VsCmd "ninja -C `"$Arm64Dir`" -j $Jobs src/freedreno/vulkan/vulkan_freedreno.dll"

# 2. Configure & build ARM64EC (MSVC clang-cl) + fix Meson /MACHINE:arm -> /MACHINE:arm64ec
if (-not (Test-Path "$Arm64EcDir\build.ninja")) {
    Run-VsCmd "`"$PythonExe`" -m mesonbuild.mesonmain setup `"$Arm64EcDir`" `"$MesaSrc`" --native-file `"$Arm64EcIni`" $MesonOpts"
}
$bn = Join-Path $Arm64EcDir "build.ninja"
$txt = [System.IO.File]::ReadAllText($bn)
$txt = $txt -replace '/MACHINE:arm\b', '/MACHINE:arm64ec'
$txt = $txt -replace '/machine:arm\b', '/machine:arm64ec'
[System.IO.File]::WriteAllText($bn, $txt)
Run-VsCmd "ninja -C `"$Arm64EcDir`" -j $Jobs src/freedreno/vulkan/vulkan_freedreno.dll"

# 3. Generate full link response files & link single ARM64X hybrid DLL
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
Run-VsCmd "`"$PythonExe`" `"$PSScriptRoot\gen_arm64x.py`" `"$BuildRoot`""
Write-Host "Built $OutDir\vulkan_freedreno.dll and turnip_icd.json"
