Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# build-firmware.ps1 的测试钩子参数映射：-Hook 到 -D 列表、变体名、未知名字报错。
# 不调用 cmake（-DryRun 在查找工具之前返回），也不构建固件。
. (Join-Path $PSScriptRoot 'build_helpers.ps1')

function Assert-True {
    param([bool]$Condition, [string]$Message)
    if (-not $Condition) { throw $Message }
}

function Assert-Throws {
    param([scriptblock]$Action, [string]$Pattern, [string]$Message)
    $threw = $false
    try { & $Action } catch { $threw = $true; Assert-True ($_.Exception.Message -match $Pattern) "$Message：错误文本不含 '$Pattern'：$($_.Exception.Message)" }
    Assert-True $threw "$Message：没有报错"
}

$repositoryRoot = Split-Path -Path $PSScriptRoot -Parent
$cmakeLists = Join-Path $repositoryRoot 'CMakeLists.txt'

# 1. 清单来自真实 CMakeLists.txt：每个出现过的 MP3_HOOK_ 名字都被解析到，没有漏掉的写法。
$definitions = @(Get-FirmwareHookDefinition -CMakeListsPath $cmakeLists)
$mentioned = @([regex]::Matches([IO.File]::ReadAllText($cmakeLists), 'MP3_HOOK_[A-Z0-9_]+') | ForEach-Object { $_.Value } | Where-Object { $_ -notmatch '_BYTES$' } | Sort-Object -Unique)
$parsed = @($definitions | ForEach-Object { $_.CacheVariable } | Sort-Object)
Assert-True ((($mentioned -join ',') -eq ($parsed -join ','))) "CMakeLists.txt 里的钩子与解析结果不一致：`n  文中出现：$($mentioned -join ',')`n  解析到：$($parsed -join ',')"
foreach ($name in 'page_turn', 'locator_miss', 'flash_pressure', 'flash_pressure_free_floor', 'flash_pressure_file_mib', 'fake_bounce', 'sd_late_dma', 'touch_fault') {
    Assert-True (@($definitions | Where-Object { $_.Name -eq $name }).Count -eq 1) "没解析到钩子 $name"
}
Assert-True ((@($definitions | Where-Object { $_.Name -eq 'flash_pressure_file_mib' })[0].Default) -eq '4') '解析到的 FILE_MIB 默认值不是 4'

# 2. 夹具：解析默认值，忽略注释里的 set 示例。
$fixture = [IO.Path]::GetTempFileName()
try {
    [IO.File]::WriteAllText($fixture, "# set(MP3_HOOK_COMMENT 9 CACHE STRING `"x`")`nset(MP3_HOOK_ALPHA 0 CACHE STRING `"a`")`nset(MP3_HOOK_BETA_GAMMA 7 CACHE STRING `"b`")`n")
    $small = @(Get-FirmwareHookDefinition -CMakeListsPath $fixture)
    Assert-True ($small.Count -eq 2) "夹具应解析到 2 个钩子，实际 $($small.Count)"
    Assert-True ($small[1].Name -eq 'beta_gamma' -and $small[1].Default -eq '7') '夹具默认值解析错误'

    # 3. 不点名：全部钩子都显式写默认值，变体名只有配置。
    $none = Resolve-FirmwareHookArgument -Definition $small
    Assert-True (($none.CacheArguments -join ' ') -eq '-DMP3_HOOK_ALPHA=0 -DMP3_HOOK_BETA_GAMMA=7') "未点名时 -D 列表不对：$($none.CacheArguments -join ' ')"
    Assert-True ($none.NonDefault.Count -eq 0) '未点名时不应有非默认项'
    Assert-True ((Get-FirmwareVariantName -Configuration 'Debug' -NonDefault $none.NonDefault) -eq 'debug') '无钩子的变体名应是 debug'

    # 4. 点名：只写名字=1；带前缀、大小写、逗号连写都认；未点名的仍是默认值。
    $one = Resolve-FirmwareHookArgument -Definition $small -Hook @('alpha')
    Assert-True (($one.CacheArguments -join ' ') -eq '-DMP3_HOOK_ALPHA=1 -DMP3_HOOK_BETA_GAMMA=7') "只写名字应等于 =1：$($one.CacheArguments -join ' ')"
    $two = Resolve-FirmwareHookArgument -Definition $small -Hook @('MP3_HOOK_Beta_Gamma=3,alpha=2')
    Assert-True (($two.CacheArguments -join ' ') -eq '-DMP3_HOOK_ALPHA=2 -DMP3_HOOK_BETA_GAMMA=3') "前缀、大小写与逗号连写解析错误：$($two.CacheArguments -join ' ')"
    Assert-True ((Get-FirmwareVariantName -Configuration 'Debug' -NonDefault $two.NonDefault) -eq 'debug-alpha2-beta_gamma3') "变体名不对：$($two.NonDefault -join ',')"

    # 5. 写成默认值等于没点名（变体名不带它）。
    $same = Resolve-FirmwareHookArgument -Definition $small -Hook @('beta_gamma=7')
    Assert-True ($same.NonDefault.Count -eq 0) '点名为默认值时不应算非默认'

    # 6. 错误：未知名字列出可用名字；值非整数；重复。
    Assert-Throws { Resolve-FirmwareHookArgument -Definition $small -Hook @('nope=1') } 'nope.*alpha, beta_gamma' '未知钩子名'
    Assert-Throws { Resolve-FirmwareHookArgument -Definition $small -Hook @('alpha=x') } '不是非负整数' '非整数值'
    Assert-Throws { Resolve-FirmwareHookArgument -Definition $small -Hook @('alpha', 'alpha=2') } '重复' '重复指定'
}
finally { Remove-Item -LiteralPath $fixture -Force -ErrorAction SilentlyContinue }

# 7. 入口脚本：-DryRun 端到端打印全部钩子；未知名字失败退出并列出名字；Release 不放行由 CMake 判定，此处只看映射。
$script = Join-Path $PSScriptRoot 'build-firmware.ps1'
$out = @(& powershell.exe -NoProfile -ExecutionPolicy Bypass -File $script -Hook touch_fault=2,flash_pressure -DryRun 2>&1 | ForEach-Object { [string]$_ })
Assert-True ($LASTEXITCODE -eq 0) "-DryRun 应成功：`n$($out -join "`n")"
$text = $out -join "`n"
foreach ($definition in $definitions) {
    Assert-True ($text -match "-D$($definition.CacheVariable)=") "-DryRun 输出缺少 $($definition.CacheVariable)"
}
Assert-True ($text -match '(?m)^\s+-DMP3_HOOK_TOUCH_FAULT=2\s*$') '-DryRun 没把 touch_fault=2 传下去'
Assert-True ($text -match '(?m)^\s+-DMP3_HOOK_FLASH_PRESSURE=1\s*$') '-DryRun 没把 flash_pressure 当成 1'
Assert-True ($text -match '(?m)^.*debug-flash_pressure1-touch_fault2\s*$') "-DryRun 变体名不对：`n$text"
Assert-True ($text -match 'build.firmware-debug-flash_pressure1') "-DryRun 构建目录不对：`n$text"

$ErrorActionPreference = 'Continue'
$out = @(& powershell.exe -NoProfile -ExecutionPolicy Bypass -File $script -Hook nope=1 -DryRun 2>&1 | ForEach-Object { [string]$_ })
$exitCode = $LASTEXITCODE
$ErrorActionPreference = 'Stop'
Assert-True ($exitCode -ne 0) '未知钩子名应使入口脚本失败'
Assert-True (($out -join "`n") -match 'touch_fault') "未知钩子名的报错没有列出可用名字：`n$($out -join "`n")"

Write-Output 'build-firmware 钩子参数映射测试通过。'
$global:LASTEXITCODE = 0
