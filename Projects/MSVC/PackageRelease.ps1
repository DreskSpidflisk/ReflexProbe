# Package existing Windows Release x64 binaries; no compilation or publication.
[CmdletBinding()]
param(
    [string]$BuildEnvironment = 'Not supplied by maintainer',
    [string]$Validation = 'Not supplied by maintainer'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$versionHeader = Get-Content -Raw -LiteralPath (Join-Path $root 'Common\Version.h')
$versionParts = foreach ($part in @('MAJOR', 'MINOR', 'PATCH')) {
    $match = [regex]::Match($versionHeader, "(?m)^#define REFLEXPROBE_VERSION_$part\s+(\d+)\s*$")
    if (-not $match.Success) { throw "Cannot read product version component $part." }
    $match.Groups[1].Value
}
$version = $versionParts -join '.'
$revision = & git -C $root rev-parse HEAD
if ($LASTEXITCODE -ne 0) { throw 'Cannot determine the source revision.' }
$dirty = & git -C $root status --porcelain --untracked-files=no
if ($LASTEXITCODE -ne 0) { throw 'Cannot determine repository status.' }
if ($dirty) { throw 'Tracked Git files have uncommitted changes. Commit the release source before packaging.' }

$archivePath = 'ThirdParty/FLTK/fltk-1.4.5-source.zip'
$expectedArchiveHash = '44acb437ceec11c776ef64f2025b3b50ac99d5c14ddb11e064532e2bf609b7a0'
& git -C $root ls-files --error-unmatch $archivePath | Out-Null
if ($LASTEXITCODE -ne 0) { throw "The pinned FLTK archive must be tracked: $archivePath" }
$archiveHash = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $root $archivePath)).Hash.ToLowerInvariant()
if ($archiveHash -ne $expectedArchiveHash) { throw 'The pinned FLTK source archive SHA-256 does not match its recorded provenance.' }

$binaryDir = Join-Path $root 'bin\x64\Release'
$binaryNames = @('ReflexProbe.exe', 'ReflexProbe64.dll', 'ReflexProbeRemote.exe')
$hashes = @{}
foreach ($name in $binaryNames) {
    $binary = Get-Item -LiteralPath (Join-Path $binaryDir $name)
    if ($binary.VersionInfo.ProductVersion -ne $version) {
        throw "$name reports product version '$($binary.VersionInfo.ProductVersion)', expected '$version'. Rebuild Release x64."
    }
    $hashes[$name] = (Get-FileHash -LiteralPath $binary.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
}

$fltkLicense = Join-Path $root 'ThirdParty\FLTK\fltk-release-1.4.5\COPYING'
if (-not (Test-Path -LiteralPath $fltkLicense -PathType Leaf)) {
    throw 'Extract the pinned FLTK source archive; its original COPYING file is needed for the Remote package.'
}

$dest = Join-Path $root "dist\v$version"
New-Item -ItemType Directory -Path $dest -Force | Out-Null
$stageRoot = Join-Path ([System.IO.Path]::GetTempPath()) ('ReflexProbe-package-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stageRoot | Out-Null
$packages = @(
    @{ Name = "ReflexProbe-v$version-x64.zip"; Binaries = @('ReflexProbe.exe', 'ReflexProbe64.dll'); Remote = $false },
    @{ Name = "ReflexProbeRemote-v$version-windows-x64.zip"; Binaries = @('ReflexProbeRemote.exe'); Remote = $true }
)
try {
    $sums = foreach ($package in $packages) {
        $stage = Join-Path $stageRoot $package.Name
        New-Item -ItemType Directory -Path $stage | Out-Null
        foreach ($name in $package.Binaries) {
            Copy-Item -LiteralPath (Join-Path $binaryDir $name) -Destination $stage
        }
        foreach ($name in @('LICENSE', 'AI-DISCLOSURE.md', 'THIRD-PARTY-NOTICES.txt')) {
            Copy-Item -LiteralPath (Join-Path $root $name) -Destination $stage
        }
        if ($package.Remote) {
            Copy-Item -LiteralPath $fltkLicense -Destination (Join-Path $stage 'FLTK-LICENSE.txt')
        }
        $info = @(
            "ReflexProbe v$version"
            "Package: $($package.Name)"
            "Configuration: Release x64"
            "Source revision (checked-out HEAD at packaging): $revision"
            "Build environment (maintainer supplied): $BuildEnvironment"
            "Validation (maintainer supplied): $Validation"
            "Packaged UTC: $([DateTime]::UtcNow.ToString('u'))"
            'Source/build correspondence is the responsibility of the maintainer.'
            ''
            'Binary SHA-256:'
        )
        foreach ($name in $package.Binaries) { $info += "$($hashes[$name])  $name" }
        if ($package.Remote) { $info += "FLTK 1.4.5 source ZIP SHA-256: $archiveHash" }
        $info | Set-Content -LiteralPath (Join-Path $stage 'BUILD-INFO.txt') -Encoding UTF8
        $zip = Join-Path $dest $package.Name
        Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -CompressionLevel Optimal -Force
        $zipHash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
        "$zipHash  $($package.Name)"
    }
    $sums | Set-Content -LiteralPath (Join-Path $dest 'SHA256SUMS.txt') -Encoding ASCII
    Write-Host "Created release archives and SHA256SUMS.txt in $dest"
    Write-Host "Tag target: $revision"
    $sums | Write-Host
}
finally {
    Remove-Item -LiteralPath $stageRoot -Recurse -Force
}
