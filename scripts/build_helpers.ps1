Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Initialize-Utf8Console {
    [CmdletBinding()]
    param()

    $utf8 = New-Object System.Text.UTF8Encoding $false
    try {
        [Console]::OutputEncoding = $utf8
        [Console]::InputEncoding = $utf8
    }
    catch {
    }

    $global:OutputEncoding = $utf8
}

function Write-NativeUtf8Line {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [string]$Text,

        [ValidateSet('Output', 'Error')]
        [string]$Stream = 'Output'
    )

    $bytes = [System.Text.Encoding]::UTF8.GetBytes($Text + "`n")
    $consoleStream = if ($Stream -eq 'Error') {
        [Console]::OpenStandardError()
    }
    else {
        [Console]::OpenStandardOutput()
    }

    $consoleStream.Write($bytes, 0, $bytes.Length)
    $consoleStream.Flush()
}

function Complete-Utf8EntryScript {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [scriptblock]$Action
    )

    Initialize-Utf8Console
    try {
        & $Action
    }
    catch {
        Write-NativeUtf8Line -Stream Error -Text $_.Exception.Message
        exit 1
    }
}

function Get-RepositoryRoot {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [string]$EntryScriptPath
    )

    $scriptDirectory = Split-Path -Path $EntryScriptPath -Parent
    $repositoryRoot = Split-Path -Path $scriptDirectory -Parent
    $cmakeListsPath = Join-Path -Path $repositoryRoot -ChildPath 'CMakeLists.txt'
    $testsPath = Join-Path -Path $repositoryRoot -ChildPath 'Tests'

    if (-not (Test-Path -LiteralPath $cmakeListsPath -PathType Leaf)) {
        throw "无法定位仓库根目录：'$repositoryRoot' 不包含 CMakeLists.txt。"
    }

    if (-not (Test-Path -LiteralPath $testsPath -PathType Container)) {
        throw "无法定位仓库根目录：'$repositoryRoot' 不包含 Tests 目录。"
    }

    return (Resolve-Path -LiteralPath $repositoryRoot).Path
}

function Find-ExternalCommand {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [string]$Name
    )

    if ([string]::IsNullOrWhiteSpace($Name)) {
        return $null
    }

    $commandName = $Name.Trim()
    $commands = @(Get-Command -Name $commandName -CommandType Application -ErrorAction SilentlyContinue)
    foreach ($command in $commands) {
        if ($null -eq $command) {
            continue
        }

        $candidate = [string]$command.Path
        if (-not [string]::IsNullOrWhiteSpace($candidate)) {
            return $candidate
        }
    }

    if (-not (Test-Path -LiteralPath $commandName -PathType Leaf)) {
        return $null
    }

    $commandPath = (Resolve-Path -LiteralPath $commandName).Path
    $executableExtensions = @($env:PATHEXT -split ';' | Where-Object { -not [string]::IsNullOrWhiteSpace($_) })
    $commandExtension = [System.IO.Path]::GetExtension($commandPath)
    if ($executableExtensions -notcontains $commandExtension) {
        return $null
    }

    return $commandPath
}

function Get-ExternalCommand {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [string]$Name
    )

    $commandPath = Find-ExternalCommand -Name $Name
    if ($commandPath -is [System.Array]) {
        $selected = $null
        foreach ($item in $commandPath) {
            $text = [string]$item
            if (-not [string]::IsNullOrWhiteSpace($text)) {
                $selected = $text
                break
            }
        }

        $commandPath = $selected
    }
    elseif ($null -ne $commandPath) {
        $commandPath = [string]$commandPath
    }

    if ([string]::IsNullOrWhiteSpace($commandPath)) {
        throw "未找到外部命令：$Name。"
    }

    return $commandPath
}

function Invoke-ExternalCommand {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [string]$CommandPath,

        [string[]]$Arguments = @(),

        [switch]$CaptureOutput
    )

    # 成败只看退出码：Windows PowerShell 5.1 在 stderr 被合并或重定向时把原生 stderr 行包成
    # ErrorRecord，'Stop' 下会抛错，而 cmake 等工具的正常状态输出就写 stderr。
    $previousPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        if ($CaptureOutput) {
            $commandOutput = @(& $CommandPath @Arguments 2>&1 | ForEach-Object { [string]$_ })
        }
        else {
            & $CommandPath @Arguments
        }
        $exitCode = $LASTEXITCODE
    }
    finally {
        $ErrorActionPreference = $previousPreference
    }

    if (($null -ne $exitCode) -and ($exitCode -ne 0)) {
        throw "外部命令执行失败：$CommandPath，退出码：$exitCode。"
    }

    if ($CaptureOutput) {
        return $commandOutput
    }
}

function Invoke-InDirectory {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [string]$Path,

        [Parameter(Mandatory)]
        [scriptblock]$Action
    )

    Push-Location -LiteralPath $Path
    try {
        & $Action
    }
    finally {
        Pop-Location
    }
}

function Invoke-PowerShellScript {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [string]$ScriptPath,

        [hashtable]$Parameters = @{}
    )

    # 清除当前会话可能遗留的原生命令退出码。
    $global:LASTEXITCODE = 0
    & $ScriptPath @Parameters
    $exitCode = $LASTEXITCODE
    if (($null -ne $exitCode) -and ($exitCode -ne 0)) {
        throw "脚本执行失败：$ScriptPath，退出码：$exitCode。"
    }
}

$script:InheritedGitEnvironmentNames = @(
    'GIT_DIR'
    'GIT_WORK_TREE'
    'GIT_INDEX_FILE'
    'GIT_COMMON_DIR'
    'GIT_PREFIX'
    'GIT_OBJECT_DIRECTORY'
    'GIT_ALTERNATE_OBJECT_DIRECTORIES'
)

function Suspend-InheritedGitEnvironment {
    # Git Hook（worktree 中尤甚）以绝对路径导出 GIT_DIR / GIT_INDEX_FILE；
    # 自测夹具的 git -C <临时目录> init/commit 会被它们带回真实仓库。
    $saved = @{}
    foreach ($name in $script:InheritedGitEnvironmentNames) {
        $value = [Environment]::GetEnvironmentVariable($name, 'Process')
        if ($null -ne $value) {
            $saved[$name] = $value
            Remove-Item -Path "Env:$name"
        }
    }
    return $saved
}

function Restore-InheritedGitEnvironment {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [hashtable]$Saved
    )

    foreach ($name in $Saved.Keys) {
        [Environment]::SetEnvironmentVariable($name, $Saved[$name], 'Process')
    }
}

# 测试钩子（DIAG-7）：钩子清单以根 CMakeLists.txt 里的 set(MP3_HOOK_* <默认值> CACHE ...) 为唯一来源，
# 这里不另存一份表；新增或改默认值只改 CMakeLists.txt，构建脚本与自测自动跟上。
function Get-FirmwareHookDefinition {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [string]$CMakeListsPath
    )

    $text = [System.IO.File]::ReadAllText($CMakeListsPath)
    $definitions = @()
    foreach ($match in [regex]::Matches($text, '(?m)^\s*set\(\s*(MP3_HOOK_[A-Z0-9_]+)\s+(\S+)\s+CACHE\b')) {
        $cacheVariable = $match.Groups[1].Value
        $definitions += [pscustomobject]@{
            Name          = $cacheVariable.Substring('MP3_HOOK_'.Length).ToLowerInvariant()
            CacheVariable = $cacheVariable
            Default       = $match.Groups[2].Value
        }
    }

    if ($definitions.Count -eq 0) {
        throw "在 '$CMakeListsPath' 里没找到 set(MP3_HOOK_* ... CACHE ...) 形式的测试钩子。"
    }

    return $definitions
}

function Resolve-FirmwareHookArgument {
    # -Hook 的每项写成 名字=值，只写名字等于 名字=1；名字不分大小写，可带 MP3_HOOK_ 前缀；
    # 一项里也可以用逗号连写多个（"a=1,b=2"）。没点名的钩子一律按默认值显式写进 -D 列表，
    # 缓存里残留的旧值因此不会漏进这一版。
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [object[]]$Definition,

        [string[]]$Hook = @()
    )

    $requested = @{}
    foreach ($item in @($Hook)) {
        foreach ($entry in ([string]$item -split ',')) {
            $entry = $entry.Trim()
            if ($entry.Length -eq 0) {
                continue
            }

            $name = $entry
            $value = '1'
            $separator = $entry.IndexOf('=')
            if ($separator -ge 0) {
                $name = $entry.Substring(0, $separator).Trim()
                $value = $entry.Substring($separator + 1).Trim()
            }

            $key = $name.ToLowerInvariant()
            if ($key.StartsWith('mp3_hook_')) {
                $key = $key.Substring('mp3_hook_'.Length)
            }

            if (-not (@($Definition | Where-Object { $_.Name -eq $key }))) {
                $valid = ($Definition | ForEach-Object { $_.Name }) -join ', '
                throw "未知的测试钩子 '$name'。可用名字：$valid。"
            }

            if ($value -notmatch '^[0-9]+$') {
                throw "测试钩子 '$name' 的值 '$value' 不是非负整数。"
            }

            if ($requested.ContainsKey($key)) {
                throw "测试钩子 '$name' 重复指定。"
            }

            $requested[$key] = $value
        }
    }

    $cacheArguments = @()
    $nonDefault = @()
    foreach ($definitionItem in $Definition) {
        $value = $definitionItem.Default
        if ($requested.ContainsKey($definitionItem.Name)) {
            $value = $requested[$definitionItem.Name]
        }

        $cacheArguments += "-D$($definitionItem.CacheVariable)=$value"
        if ($value -ne $definitionItem.Default) {
            $nonDefault += "$($definitionItem.Name)$value"
        }
    }

    return [pscustomobject]@{
        CacheArguments = $cacheArguments
        NonDefault     = $nonDefault
    }
}

function Get-FirmwareVariantName {
    # 变体名决定构建目录 build/firmware-<变体>：没开任何钩子就是 debug / release（沿用原目录），
    # 否则 debug-touch_fault2 这样接上点名且值非默认的钩子，不同组合并排存在、互不覆盖。
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)]
        [string]$Configuration,

        [string[]]$NonDefault = @()
    )

    return ((@($Configuration.ToLowerInvariant()) + @($NonDefault)) -join '-')
}
