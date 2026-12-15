Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# 自测：固件版本头 cmake/fw_version.cmake 把钩子清单写进 FW_HOOKS_STRING（启动行 `BOOT: FW … hooks=…`）。
# 接缝：以 `cmake -P` 运行真实脚本到临时目录；另核对根 CMakeLists.txt 把 MP3_HOOK_* 缓存变量拼成清单并传入 -DHOOKS。
$repositoryRoot = Split-Path -Path $PSScriptRoot -Parent
$script = Join-Path -Path $repositoryRoot -ChildPath 'cmake/fw_version.cmake'
$cmake = (Get-Command -Name cmake -ErrorAction Stop).Source
$sandbox = Join-Path -Path ([System.IO.Path]::GetTempPath()) -ChildPath ('fw-version-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $sandbox | Out-Null

function Get-GeneratedHeader {
    param([string[]]$ExtraArgument)
    $output = Join-Path -Path $sandbox -ChildPath ([Guid]::NewGuid().ToString('N') + '/fw_version.h')
    & $cmake "-DSOURCE_DIR=$repositoryRoot" "-DOUTPUT=$output" '-DBUILD_TYPE=Debug' @ExtraArgument '-P' $script | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "cmake -P fw_version.cmake 失败，退出码 $LASTEXITCODE。" }
    return (Get-Content -LiteralPath $output -Raw)
}

function Assert-HeaderContains {
    param([string]$Header, [string]$Expected, [string]$Message)
    if (-not $Header.Contains($Expected)) { throw "$Message 期望含 '$Expected'，实际：`n$Header" }
}

try {
    $none = Get-GeneratedHeader -ExtraArgument @()
    Assert-HeaderContains -Header $none -Expected '#define FW_HOOKS_STRING "none"' -Message '未传 HOOKS 必须是 none。'
    Assert-HeaderContains -Header $none -Expected '#define FW_BUILD_TYPE_STRING "Debug"' -Message '构建类型仍须写入。'
    Assert-HeaderContains -Header $none -Expected '#define FW_VERSION_STRING "' -Message '版本串仍须写入。'

    $empty = Get-GeneratedHeader -ExtraArgument @('-DHOOKS=')
    Assert-HeaderContains -Header $empty -Expected '#define FW_HOOKS_STRING "none"' -Message 'HOOKS 为空必须是 none。'

    $touch1 = Get-GeneratedHeader -ExtraArgument @('-DHOOKS=touch_fault:1')
    $touch2 = Get-GeneratedHeader -ExtraArgument @('-DHOOKS=touch_fault:2')
    Assert-HeaderContains -Header $touch1 -Expected '#define FW_HOOKS_STRING "touch_fault:1"' -Message '单钩子原样写入。'
    if ($touch1 -eq $touch2) { throw '同一提交、不同钩子值的两份头必须不同（启动行靠它区分固件）。' }

    $many = Get-GeneratedHeader -ExtraArgument @('-DHOOKS=flash_pressure:1+floor=300+mib=16,touch_fault:2')
    Assert-HeaderContains -Header $many -Expected '#define FW_HOOKS_STRING "flash_pressure:1+floor=300+mib=16,touch_fault:2"' -Message '多钩子清单原样写入。'

    $rootCmake = [System.IO.File]::ReadAllText((Join-Path $repositoryRoot 'CMakeLists.txt'), [System.Text.Encoding]::UTF8)
    if ($rootCmake -notmatch '-DHOOKS=\$\{MP3_HOOKS_STRING\}') { throw '根 CMakeLists.txt 的 fw_version 目标必须传 -DHOOKS=${MP3_HOOKS_STRING}。' }
    # 每个 MP3_HOOK_* 缓存变量（不含两个调参）都要出现在清单拼装里，新增钩子漏登记会在这里报错。
    $hookVariables = [regex]::Matches($rootCmake, '(?m)^set\((MP3_HOOK_[A-Z0-9_]+) .* CACHE STRING') | ForEach-Object { $_.Groups[1].Value } |
        Where-Object { $_ -notmatch '_(FREE_FLOOR|FILE_MIB)$' }
    if (@($hookVariables).Count -lt 6) { throw "识别到的钩子缓存变量过少：$($hookVariables -join ',')。" }
    foreach ($variable in $hookVariables) {
        if ($rootCmake -notmatch ('"[a-z_]+\|' + $variable + '"')) { throw "$variable 没有登记进启动行的钩子清单（根 CMakeLists.txt 的 MP3_HOOK_ENTRY）。" }
    }
}
finally {
    Remove-Item -LiteralPath $sandbox -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Output 'fw_version 钩子清单自测通过。'
$global:LASTEXITCODE = 0
