<#
.SYNOPSIS
构建固件；可按名打开板测用的测试钩子，每个变体各用一个构建目录。

.EXAMPLE
./scripts/build-firmware.ps1 -Configuration Debug
./scripts/build-firmware.ps1 -Hook touch_fault=2
./scripts/build-firmware.ps1 -Hook flash_pressure,flash_pressure_free_floor=300,locator_miss
./scripts/build-firmware.ps1 -Hook page_turn -Variant b-page-turn
./scripts/build-firmware.ps1 -Hook touch_fault=2 -DryRun

.PARAMETER Hook
测试钩子，只允许 Debug。每项写 名字=值，只写名字等于 名字=1；名字是 CMakeLists.txt 里 MP3_HOOK_ 之后的部分
（小写，不分大小写，带 MP3_HOOK_ 前缀也行）。PowerShell 里直接用逗号分隔，不用加引号。
没点名的钩子一律把 CMakeLists.txt 里的默认值显式传给 cmake，缓存里残留的旧值不会漏进这一版。
名字不对时报错并列出全部可用名字。

.PARAMETER Variant
构建目录后缀，产物在 build/firmware-<Variant>/。默认没开钩子时是 debug / release，
否则是 debug-<名字><值>[-...]（例如 debug-touch_fault2）。组合很多、路径过长时用它换个短名。

.PARAMETER DryRun
只解析参数，打印变体、构建目录和传给 cmake 的 -D 列表，不调用 cmake。
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',

    [string[]]$Hook = @(),

    [ValidatePattern('^[A-Za-z0-9._-]+$')]
    [string]$Variant,

    [switch]$DryRun
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path -Path $PSScriptRoot -ChildPath 'build_helpers.ps1')

Complete-Utf8EntryScript -Action {
    $repositoryRoot = Get-RepositoryRoot -EntryScriptPath $PSCommandPath

    $definitions = Get-FirmwareHookDefinition -CMakeListsPath (Join-Path -Path $repositoryRoot -ChildPath 'CMakeLists.txt')
    $resolved = Resolve-FirmwareHookArgument -Definition $definitions -Hook $Hook
    if (-not $Variant) {
        $Variant = Get-FirmwareVariantName -Configuration $Configuration -NonDefault $resolved.NonDefault
    }

    $preset = "firmware-$($Configuration.ToLowerInvariant())"
    $buildDirectory = Join-Path -Path $repositoryRoot -ChildPath "build/firmware-$Variant"
    $hexPath = Join-Path -Path $buildDirectory -ChildPath 'mp3_project.hex'

    Write-NativeUtf8Line -Text "变体：$Variant"
    Write-NativeUtf8Line -Text "构建目录：$buildDirectory"
    Write-NativeUtf8Line -Text 'cmake 参数（全部钩子都显式写出）：'
    foreach ($cacheArgument in $resolved.CacheArguments) {
        Write-NativeUtf8Line -Text "  $cacheArgument"
    }
    if ($DryRun) {
        return
    }

    $cmake = Get-ExternalCommand -Name 'cmake'
    [void](Get-ExternalCommand -Name 'ninja')
    [void](Get-ExternalCommand -Name 'arm-none-eabi-gcc')
    [void](Get-ExternalCommand -Name 'arm-none-eabi-objcopy')

    Invoke-InDirectory -Path $repositoryRoot -Action {
        Invoke-ExternalCommand -CommandPath $cmake -Arguments (@('--preset', $preset, '-B', $buildDirectory) + $resolved.CacheArguments)
        Invoke-ExternalCommand -CommandPath $cmake -Arguments @('--build', $buildDirectory)
    }

    if (-not (Test-Path -LiteralPath $hexPath -PathType Leaf)) {
        throw "构建完成但没有找到 $hexPath。"
    }

    Write-NativeUtf8Line -Text "HEX: $hexPath"
}
