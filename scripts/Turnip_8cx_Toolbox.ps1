# Turnip-8cx 通用 GPU 驱动工具箱 (Snapdragon 8cx Gen 3 / Adreno 690)
$ErrorActionPreference = 'Stop'

$DriverRoot       = "C:\Program Files\Turnip"
$VulkanDir        = "$DriverRoot\vulkan"
$OpenGLArm64Dir   = "$DriverRoot\opengl\arm64"
$OpenGLArm64ECDir = "$DriverRoot\opengl\arm64ec"
$DxvkX64Dir       = "$DriverRoot\dxvk\x64"
$Vkd3dX64Dir      = "$DriverRoot\vkd3d\x64"
$CacheDir         = "$env:LOCALAPPDATA\Turnip\shader_cache"

$IcdArm64X = "$VulkanDir\turnip_icd.json"

function Show-Status {
    $cur = [Environment]::GetEnvironmentVariable("VK_DRIVER_FILES", "User")
    if (-not $cur) { $cur = [Environment]::GetEnvironmentVariable("VK_ICD_FILENAMES", "User") }
    $globalOn = ($cur -and $cur -eq $IcdArm64X)
    $cacheSizeMB = 0
    $cacheCount = 0
    if (Test-Path $CacheDir) {
        $files = Get-ChildItem $CacheDir -Recurse -File -ErrorAction SilentlyContinue
        $cacheCount = ($files | Measure-Object).Count
        $cacheSizeMB = [math]::Round((($files | Measure-Object -Property Length -Sum).Sum) / 1MB, 2)
    }
    Clear-Host
    Write-Host "============================================================" -ForegroundColor Cyan
    Write-Host "   Turnip-8cx 通用 GPU 驱动工具箱 (Adreno 690 / ARM64X)     " -ForegroundColor Cyan
    Write-Host "   Mesa 26.3.1 | Vulkan 1.3.363 | OpenGL 4.6 | DX9/11/12   " -ForegroundColor DarkCyan
    Write-Host "============================================================" -ForegroundColor Cyan
    if ($globalOn) {
        Write-Host " 全局 Vulkan 驱动 : [已开启] Turnip ARM64X (ARM64 + x64)" -ForegroundColor Green
    } elseif ($cur) {
        Write-Host " 全局 Vulkan 驱动 : [自定义] $cur" -ForegroundColor Yellow
    } else {
        Write-Host " 全局 Vulkan 驱动 : [未开启] 系统默认" -ForegroundColor Yellow
    }
    Write-Host " 驱动存放目录     : $DriverRoot"
    Write-Host " 磁盘着色器缓存   : $CacheDir ($cacheCount 个文件, $cacheSizeMB MB)"
    Write-Host "------------------------------------------------------------"
    Write-Host " [1] 开启全局用户级 Turnip Vulkan（ARM64X 单一混合驱动）"
    Write-Host " [2] 关闭全局 Turnip（一键恢复高通原厂默认）"
    Write-Host " [3] 隔离启动指定程序走 Turnip（不改全局环境 / 支持 Turbo 跑分）"
    Write-Host " [4] 给指定游戏/软件部署加速层（DX9 / DX11 / DX12 / OpenGL 4.6）"
    Write-Host " [5] 一键还原指定游戏/软件目录（移除注入 DLL 并恢复备份）"
    Write-Host " [6] 清理 Turnip 磁盘着色器缓存 ($cacheSizeMB MB)"
    Write-Host " [0] 退出"
    Write-Host "============================================================" -ForegroundColor Cyan
}

function Enable-GlobalTurnip {
    if (!(Test-Path -LiteralPath $IcdArm64X) -or !(Test-Path -LiteralPath "$VulkanDir\vulkan_freedreno.dll")) {
        Write-Host "缺少 Turnip ARM64X 驱动文件，请检查 $VulkanDir" -ForegroundColor Red
        return
    }
    [Environment]::SetEnvironmentVariable("VK_DRIVER_FILES", $IcdArm64X, "User")
    [Environment]::SetEnvironmentVariable("VK_ICD_FILENAMES", $IcdArm64X, "User")
    [Environment]::SetEnvironmentVariable("MESA_SHADER_CACHE_DIR", $CacheDir, "User")
    [Environment]::SetEnvironmentVariable("MESA_SHADER_CACHE_MAX_SIZE", "2G", "User")
    New-Item -ItemType Directory -Force -Path $CacheDir | Out-Null
    Write-Host "`n[OK] 已开启全局用户级 Turnip Vulkan (ARM64X) 与着色器缓存！" -ForegroundColor Green
    Write-Host "提示：新启动的 ARM64 / x64 程序会立即生效（不修改任何系统文件或内核驱动）。" -ForegroundColor Gray
}

function Disable-GlobalTurnip {
    [Environment]::SetEnvironmentVariable("VK_DRIVER_FILES", $null, "User")
    [Environment]::SetEnvironmentVariable("VK_ICD_FILENAMES", $null, "User")
    [Environment]::SetEnvironmentVariable("MESA_SHADER_CACHE_DIR", $null, "User")
    [Environment]::SetEnvironmentVariable("MESA_SHADER_CACHE_MAX_SIZE", $null, "User")
    Write-Host "`n[OK] 已关闭全局 Turnip，已恢复为高通系统原厂默认驱动。" -ForegroundColor Yellow
}

function Normalize-TargetDir([string]$raw) {
    $p = $raw.Trim().Trim('"').Trim("'")
    if (-not $p) { return $null }
    if (Test-Path $p -PathType Leaf) { $p = Split-Path $p -Parent }
    if (-not (Test-Path $p -PathType Container)) { return $null }
    return $p
}

function Launch-IsolatedTurnip {
    Write-Host "`n请拖入要用 Turnip 启动的程序 (.exe) 后回车：" -ForegroundColor Cyan
    $raw = Read-Host "程序路径"
    $exe = $raw.Trim().Trim('"').Trim("'")
    if (-not $exe -or -not (Test-Path $exe -PathType Leaf)) {
        Write-Host "[错误] 找不到程序：$raw" -ForegroundColor Red
        return
    }
    $extra = (Read-Host "附加启动参数（没有直接回车）").Trim()

    Write-Host "`n选择运行模式："
    Write-Host "  [A] 标准安全模式（默认推荐，兼容 Eden 模拟器及所有游戏）"
    Write-Host "  [B] 跑分 Turbo 模式（开启 TU_EARLY_PREAMBLE_PS=1 + TU_MUTABLE_UBWC=1，适合 3DMark，勿用于 Eden）"
    $mode = (Read-Host "模式 (A/B) [默认 A]").Trim().ToUpper()

    if (-not (Test-Path $IcdArm64X)) {
        Write-Host "[错误] 找不到 $IcdArm64X" -ForegroundColor Red
        return
    }

    $workDir = Split-Path $exe -Parent
    New-Item -ItemType Directory -Force -Path $CacheDir | Out-Null

    $prevDriver = $env:VK_DRIVER_FILES
    $prevIcd    = $env:VK_ICD_FILENAMES
    $prevCache  = $env:MESA_SHADER_CACHE_DIR
    $prevEp     = $env:TU_EARLY_PREAMBLE_PS
    $prevMut    = $env:TU_MUTABLE_UBWC

    try {
        $env:VK_DRIVER_FILES       = $IcdArm64X
        $env:VK_ICD_FILENAMES      = $IcdArm64X
        $env:MESA_SHADER_CACHE_DIR = $CacheDir
        if ($mode -eq "B") {
            $env:TU_EARLY_PREAMBLE_PS = "1"
            $env:TU_MUTABLE_UBWC      = "1"
            Write-Host "`n[启动] Turbo 模式 -> $exe" -ForegroundColor Yellow
        } else {
            Remove-Item Env:TU_EARLY_PREAMBLE_PS -ErrorAction SilentlyContinue
            Remove-Item Env:TU_MUTABLE_UBWC -ErrorAction SilentlyContinue
            Write-Host "`n[启动] 标准安全模式 -> $exe" -ForegroundColor Green
        }
        if ($extra) {
            Start-Process -FilePath $exe -ArgumentList $extra -WorkingDirectory $workDir | Out-Null
        } else {
            Start-Process -FilePath $exe -WorkingDirectory $workDir | Out-Null
        }
    } finally {
        $env:VK_DRIVER_FILES       = $prevDriver
        $env:VK_ICD_FILENAMES      = $prevIcd
        $env:MESA_SHADER_CACHE_DIR = $prevCache
        $env:TU_EARLY_PREAMBLE_PS  = $prevEp
        $env:TU_MUTABLE_UBWC       = $prevMut
    }
}

function Backup-IfExists([string]$dir, [string]$name) {
    $dst = Join-Path $dir $name
    $bakDir = Join-Path $dir "_turnip_backup"
    if (Test-Path $dst) {
        New-Item -ItemType Directory -Force -Path $bakDir | Out-Null
        $bakFile = Join-Path $bakDir $name
        if (-not (Test-Path $bakFile)) {
            Copy-Item $dst $bakFile -Force
        }
    }
}

function Deploy-ToFolder {
    Write-Host "`n请拖入目标游戏/软件的 .exe 或目录后回车：" -ForegroundColor Cyan
    $raw = Read-Host "路径"
    $dir = Normalize-TargetDir $raw
    if (-not $dir) {
        Write-Host "[错误] 路径不存在：$raw" -ForegroundColor Red
        return
    }
    Write-Host "`n选择要部署到 [$dir] 的图形加速层："
    Write-Host "  [A] DX9  (DXVK x64: d3d9.dll + dxvk.conf，替代 D3D9On12)"
    Write-Host "  [B] DX11 (DXVK x64: d3d11.dll + dxgi.dll + d3d10core.dll + dxvk.conf)"
    Write-Host "  [C] DX12 (vkd3d-proton x64: d3d12.dll + d3d12core.dll + dxgi.dll + dxvk.conf)"
    Write-Host "  [D] OpenGL 4.6 x64   (Mesa Zink ARM64EC: opengl32.dll + libgallium_wgl.dll)"
    Write-Host "  [E] OpenGL 4.6 ARM64 (Mesa Zink ARM64:   opengl32.dll + libgallium_wgl.dll)"
    Write-Host "  [注意] 有反作弊的网游请勿注入 DLL！" -ForegroundColor Yellow
    $m = (Read-Host "模式 (A/B/C/D/E)").Trim().ToUpper()

    $filesToCopy = @()
    switch ($m) {
        "A" { $filesToCopy += @("$DxvkX64Dir\d3d9.dll", "$DxvkX64Dir\dxvk.conf") }
        "B" { $filesToCopy += @("$DxvkX64Dir\d3d11.dll", "$DxvkX64Dir\dxgi.dll", "$DxvkX64Dir\d3d10core.dll", "$DxvkX64Dir\dxvk.conf") }
        "C" { $filesToCopy += @("$Vkd3dX64Dir\d3d12.dll", "$Vkd3dX64Dir\d3d12core.dll", "$DxvkX64Dir\dxgi.dll", "$DxvkX64Dir\dxvk.conf") }
        "D" { $filesToCopy += @("$OpenGLArm64ECDir\opengl32.dll", "$OpenGLArm64ECDir\libgallium_wgl.dll") }
        "E" { $filesToCopy += @("$OpenGLArm64Dir\opengl32.dll", "$OpenGLArm64Dir\libgallium_wgl.dll") }
        default {
            Write-Host "[取消] 无效选项。" -ForegroundColor Yellow
            return
        }
    }

    $manifest = Join-Path $dir "_turnip_deployed.txt"
    $deployed = New-Object System.Collections.Generic.HashSet[string]
    if (Test-Path $manifest) {
        Get-Content $manifest | ForEach-Object { if ($_.Trim()) { [void]$deployed.Add($_.Trim()) } }
    }
    foreach ($src in $filesToCopy) {
        if (-not (Test-Path $src)) {
            Write-Host "  [缺失] $src" -ForegroundColor Red
            continue
        }
        $name = Split-Path $src -Leaf
        Backup-IfExists $dir $name
        Copy-Item $src (Join-Path $dir $name) -Force
        [void]$deployed.Add($name)
        Write-Host "  + 已部署: $name" -ForegroundColor Green
    }
    Set-Content $manifest ($deployed | Sort-Object)
    Write-Host "`n[OK] 部署完成！" -ForegroundColor Green
}

function Restore-Folder {
    Write-Host "`n请拖入需要还原的游戏/软件 .exe 或目录后回车：" -ForegroundColor Cyan
    $raw = Read-Host "路径"
    $dir = Normalize-TargetDir $raw
    if (-not $dir) {
        Write-Host "[错误] 路径不存在：$raw" -ForegroundColor Red
        return
    }
    $manifest = Join-Path $dir "_turnip_deployed.txt"
    $bakDir = Join-Path $dir "_turnip_backup"
    $known = @("d3d9.dll","d3d10core.dll","d3d11.dll","d3d12.dll","d3d12core.dll","dxgi.dll","dxvk.conf","opengl32.dll","libgallium_wgl.dll")
    if (Test-Path $manifest) {
        $targets = Get-Content $manifest | Where-Object { $_.Trim() }
    } else {
        $targets = $known
    }
    foreach ($name in $targets) {
        $p = Join-Path $dir $name
        if (Test-Path $p) {
            Remove-Item $p -Force -ErrorAction SilentlyContinue
            Write-Host "  - 已移除: $name" -ForegroundColor Yellow
        }
        $bakFile = Join-Path $bakDir $name
        if (Test-Path $bakFile) {
            Move-Item $bakFile $p -Force
            Write-Host "  <- 已恢复原文件: $name" -ForegroundColor Green
        }
    }
    Remove-Item $manifest -Force -ErrorAction SilentlyContinue
    if ((Test-Path $bakDir) -and ((Get-ChildItem $bakDir -ErrorAction SilentlyContinue).Count -eq 0)) {
        Remove-Item $bakDir -Force -ErrorAction SilentlyContinue
    }
    Write-Host "`n[OK] 目录已还原！" -ForegroundColor Green
}

while ($true) {
    Show-Status
    $choice = (Read-Host "请输入编号").Trim()
    switch ($choice) {
        "1" { Enable-GlobalTurnip; Read-Host "`n按回车返回菜单" }
        "2" { Disable-GlobalTurnip; Read-Host "`n按回车返回菜单" }
        "3" { Launch-IsolatedTurnip; Read-Host "`n按回车返回菜单" }
        "4" { Deploy-ToFolder; Read-Host "`n按回车返回菜单" }
        "5" { Restore-Folder; Read-Host "`n按回车返回菜单" }
        "6" {
            if (Test-Path $CacheDir) {
                Remove-Item $CacheDir -Recurse -Force -ErrorAction SilentlyContinue
                New-Item -ItemType Directory -Force -Path $CacheDir | Out-Null
            }
            Write-Host "`n[OK] 已清空磁盘着色器缓存 ($CacheDir)。" -ForegroundColor Green
            Read-Host "`n按回车返回菜单"
        }
        "0" { return }
        default { }
    }
}
