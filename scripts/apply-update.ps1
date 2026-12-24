# Windows PowerShell 5.1. Launched by Companion as the current user.
param(
    [ValidateSet('Download','Install','Restart','Verify')][string]$Mode,
    [string]$Repository, [string]$Tag, [string]$Target, [string]$Modulus,
    [string]$Plugin, [string]$OriginalHash, [string]$Obs, [string]$ObsHash,
    [int]$ParentId, [string]$Receipt, [switch]$Portable
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Add-Type -AssemblyName System.IO.Compression.FileSystem
Add-Type -AssemblyName System.IO.Compression
if ($Tag -cnotmatch '^[vt]\d\d\.(0[1-9]|1[0-2])\.[1-9]\d*$' -or
    $Target -cnotmatch '^(?:32\.1(?:\.2)?|32\.2(?:\.2)?|33\.0(?:\.1)?|(?:32\.[12]|33\.[01])\.\d+-(?:beta|rc)[1-9]\d*)$' -or
    $Repository -notmatch '^[\w.-]+/[\w.-]+$') {
    throw 'Invalid release identifier'
}
$asset = 'creatora-obs-companion-v' + $Tag.Substring(1) + "-obs$Target-win64.zip"
$archive = Join-Path $PSScriptRoot $asset
# Portable OBS supplies paths relative to bin/64bit. The detached helper runs in TEMP.
$obsDir = Split-Path -LiteralPath $Obs
$Plugin = [IO.Path]::GetFullPath([IO.Path]::Combine($obsDir, $Plugin))
$Receipt = [IO.Path]::GetFullPath([IO.Path]::Combine($obsDir, $Receipt))
$root = Split-Path -LiteralPath $Plugin
$isolated = $Target.StartsWith('33.')
$prefix = if ($isolated) { 'plugins/creatora-obs-companion/' } else { 'obs-plugins/64bit/' }
$names = @('Qt6WebSockets.dll','tls/qschannelbackend.dll','creatora-obs-companion.dll')
function Get-FileDigest([string]$Path) {
    (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}
function Read-VerifiedPackage {
    $stream = [IO.File]::OpenRead($archive)
    try {
        $digest = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash.ToLowerInvariant()
        if ([IO.File]::ReadAllText("$archive.sha256").Trim() -cne "$digest  $asset") { throw 'Checksum mismatch' }
        $rsa = [Security.Cryptography.RSACng]::new()
        try {
            $parameters = New-Object Security.Cryptography.RSAParameters
            $parameters.Modulus = [Convert]::FromBase64String($Modulus)
            $parameters.Exponent = [byte[]](1,0,1)
            $rsa.ImportParameters($parameters)
            $message = [Text.Encoding]::ASCII.GetBytes($Tag + [char]10 + $asset + [char]10 + $digest)
            if ($rsa.KeySize -lt 3072 -or !$rsa.VerifyData($message,[IO.File]::ReadAllBytes("$archive.sig"),
                    [Security.Cryptography.HashAlgorithmName]::SHA256,[Security.Cryptography.RSASignaturePadding]::Pkcs1)) {
                throw 'Invalid release signature'
            }
        } finally { $rsa.Dispose() }
        $stream.Position = 0
        $zip = [IO.Compression.ZipArchive]::new($stream,[IO.Compression.ZipArchiveMode]::Read)
        try {
            $files = @{}
            foreach ($entry in $zip.Entries) {
                $path = $entry.FullName.Replace('\','/')
                if ($path.EndsWith('/') -and $entry.Length -eq 0) { continue }
                if (!$path.StartsWith($prefix,[StringComparison]::Ordinal)) { throw 'Unexpected OBS package layout' }
                $name = $path.Substring($prefix.Length)
                if ($name -cnotin $names -or $files.ContainsKey($name) -or $entry.Length -le 0 -or $entry.Length -gt 32MB) {
                    throw 'Unexpected archive entry'
                }
                $reader = $entry.Open()
                $buffer = [IO.MemoryStream]::new()
                try { $reader.CopyTo($buffer); $files[$name] = $buffer.ToArray() }
                finally { $reader.Dispose(); $buffer.Dispose() }
            }
            if ($files.Count -ne $names.Count) { throw 'Incomplete package' }
            return $files
        } finally { $zip.Dispose() }
    } finally { $stream.Dispose() }
}
function Install-VerifiedPackage($Files) {
    if ((Get-FileDigest $Plugin) -ne $OriginalHash -or (Get-FileDigest $Obs) -ne $ObsHash) {
        throw 'OBS or Companion changed since download'
    }
    $changes = @()
    $applied = @()
    $nonce = [guid]::NewGuid().ToString('N')
    try {
        foreach ($name in $names) {
            $dest = Join-Path $root $name
            $temp = "$dest.$nonce.new"
            $item = Get-Item -LiteralPath $dest
            if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint -or
                $item.Directory.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Linked install path' }
            $changes += [pscustomobject]@{ Dest=$dest; Temp=$temp; Backup="$dest.$nonce.bak" }
            $file = [IO.File]::Open($temp,[IO.FileMode]::CreateNew)
            try { $file.Write($Files[$name],0,$Files[$name].Length) } finally { $file.Dispose() }
            if ((Get-FileDigest $temp) -eq (Get-FileDigest $dest)) { continue }
            if (!$isolated -and $name -ne 'creatora-obs-companion.dll') { throw 'Shared OBS dependencies differ. Install manually.' }
            [IO.File]::Replace($temp,$dest,"$dest.$nonce.bak")
            $applied = @($changes[-1]) + $applied
        }
    } catch {
        $failure = $_
        foreach ($change in $applied) {
            [IO.File]::Replace($change.Backup,$change.Dest,$change.Temp)
        }
        throw $failure
    } finally {
        foreach ($change in $changes) { [IO.File]::Delete($change.Temp) }
    }
}
if ($Mode -eq 'Download') {
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    foreach ($suffix in '.sig','.sha256','') {
        $url = "https://github.com/$Repository/releases/download/$Tag/$asset$suffix"
        Invoke-WebRequest -UseBasicParsing -Uri $url -TimeoutSec 120 -OutFile "$archive$suffix"
    }
    $null = Read-VerifiedPackage
    return
}
if ($Mode -eq 'Verify') { $null = Read-VerifiedPackage; return }
if ($Mode -notin 'Install','Restart') { throw 'Unknown operation' }
$failure = $null
$exited = $false
try {
    $parent = Get-Process -Id $ParentId -ErrorAction SilentlyContinue
    if ($parent) { $parent.WaitForExit() }
    $exited = $true
    $verified = Read-VerifiedPackage
    Install-VerifiedPackage $verified
    $result = "Installed Companion $Tag for OBS $Target."
} catch {
    $failure = $_
    $result = "Companion update failed. " + $_.Exception.Message
}
try {
    [IO.File]::WriteAllText($Receipt,$result)
} finally {
    try {
        foreach ($suffix in '.sig','.sha256','') { [IO.File]::Delete("$archive$suffix") }
        if ((Split-Path -Leaf $PSScriptRoot) -match '^creatora-update-[a-zA-Z0-9]{6}$' -and
            (Split-Path -Parent $PSScriptRoot) -eq [IO.Path]::GetTempPath().TrimEnd('\')) {
            [IO.File]::Delete($PSCommandPath)
            [IO.Directory]::Delete($PSScriptRoot, $false)
        }
    } finally {
        if ($exited -and $Mode -eq 'Restart' -and (Get-FileDigest $Obs) -eq $ObsHash -and
            (!$failure -or (Get-FileDigest $Plugin) -eq $OriginalHash)) {
            $launch = @{ FilePath=$Obs; WorkingDirectory=$obsDir }
            if ($Portable) { $launch.ArgumentList = '--portable' }
            Start-Process @launch
        }
    }
}
if ($failure) { throw $failure }
