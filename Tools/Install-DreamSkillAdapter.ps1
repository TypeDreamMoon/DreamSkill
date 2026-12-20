#requires -Version 7.0
# Copyright DreamMoon. All Rights Reserved.
[CmdletBinding(SupportsShouldProcess)]
param(
    [Parameter(Mandatory)]
    [string]$Project,
    [Parameter(Mandatory)]
    [ValidateSet('DreamSkillAbilities', 'DreamSkillPulse', 'DreamSkillTraining', 'DreamSkillPlayground')]
    [string[]]$Adapter
)
$ErrorActionPreference = 'Stop'
$projectFile = Get-Item -LiteralPath $Project
if ($projectFile.PSIsContainer -or $projectFile.Extension -ne '.uproject') { throw 'Expected a .uproject file.' }
$plugins = Join-Path $projectFile.DirectoryName 'Plugins'
$root = Join-Path (Split-Path -LiteralPath $PSScriptRoot) 'Adapters'
$missing = [Collections.Generic.List[object]]::new()
foreach ($name in ($Adapter | Sort-Object -Unique)) {
    $source = Join-Path $root $name
    $destination = Join-Path $plugins $name
    $descriptor = Join-Path $source "$name.uplugin"
    if (!(Test-Path -LiteralPath $descriptor -PathType Leaf)) { throw "Missing descriptor for $name" }
    $files = @(Get-Item -LiteralPath $descriptor)
    foreach ($folder in 'Config', 'Source') {
        $from = Join-Path $source $folder
        if (Test-Path -LiteralPath $from) {
            $files += Get-ChildItem -LiteralPath $from -Recurse -File
        }
    }
    foreach ($file in $files) {
        $relative = [IO.Path]::GetRelativePath($source, $file.FullName)
        $target = Join-Path $destination $relative
        if (Test-Path -LiteralPath $target) {
            if (!(Test-Path -LiteralPath $target -PathType Leaf) -or
                (Get-FileHash -LiteralPath $target).Hash -ne (Get-FileHash -LiteralPath $file.FullName).Hash) {
                throw "Existing adapter differs. Review your local copy before updating $target"
            }
            continue
        }
        $missing.Add([pscustomobject]@{ Source = $file.FullName; Target = $target })
    }
}
if ($missing.Count -and $PSCmdlet.ShouldProcess($plugins, "Install $($missing.Count) missing adapter files")) {
    foreach ($file in $missing) {
        [void][IO.Directory]::CreateDirectory((Split-Path -LiteralPath $file.Target))
        [IO.File]::Copy($file.Source, $file.Target, $false)
    }
}
if (!$WhatIfPreference) {
    Write-Output "Sources verified. Enable $($Adapter -join ', ') in the project and rebuild your editor target."
}
