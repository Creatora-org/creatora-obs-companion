$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$testRoot = Join-Path ([IO.Path]::GetTempPath()) ('creatora-test-' + [guid]::NewGuid().ToString('N'))
$helper = Join-Path $testRoot 'apply-update.ps1'
$portable = Join-Path $testRoot 'fake OBS'
$install = Join-Path $portable 'plugins/creatora-obs-companion'
$source = Join-Path $testRoot 'payload'
$plugin = Join-Path $install 'creatora-obs-companion.dll'
$obs = Join-Path $portable 'bin/64bit/obs64.exe'
$receipt = Join-Path $portable 'config/result.txt'
function Start-Process {
    param($FilePath, $WorkingDirectory, $ArgumentList)
    if ($FilePath -ne $obs -or $WorkingDirectory -ne (Split-Path -LiteralPath $obs) -or
        $ArgumentList -ne '--portable') { throw 'Incorrect portable restart' }
    $launchState.Count++
}
$names = 'Qt6WebSockets.dll','tls/qschannelbackend.dll','creatora-obs-companion.dll'
$rsa = [Security.Cryptography.RSACng]::new(3072)
try {
    [void][IO.Directory]::CreateDirectory((Join-Path $install 'tls'))
    [void][IO.Directory]::CreateDirectory((Split-Path -LiteralPath $obs))
    [void][IO.Directory]::CreateDirectory((Split-Path -LiteralPath $receipt))
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot '../scripts/apply-update.ps1') -Destination $helper
    [IO.File]::WriteAllText($obs, 'obs')
    foreach ($case in 'portable','changed-obs','tamper','bad-signature','rollback','install','32.1','32.2','33.1.0-beta1','32.1.2','32.2.2','33.0.1') {
        $target = if ($case.StartsWith('3')) { $case } else { '33.0' }
        $folder = if ($target.StartsWith('33.')) { 'plugins/creatora-obs-companion' } else { 'obs-plugins/64bit' }
        $payload = Join-Path $source $case
        $dir = Join-Path $payload $folder
        [void][IO.Directory]::CreateDirectory((Join-Path $dir 'tls'))
        foreach ($name in $names) {
            [IO.File]::WriteAllText((Join-Path $install $name),'old')
            $text = if ($case.StartsWith('32.') -and $name -ne $names[2]) { 'old' } else { 'new' }
            [IO.File]::WriteAllText((Join-Path $dir $name),$text)
        }
        $asset = "creatora-obs-companion-v27.01.1-obs$target-win64.zip"
        $zip = Join-Path $testRoot $asset
        [IO.Compression.ZipFile]::CreateFromDirectory($payload,$zip)
        $hash = (Get-FileHash -LiteralPath $zip).Hash.ToLowerInvariant()
        [IO.File]::WriteAllText("$zip.sha256","$hash  $asset")
        $bytes = [Text.Encoding]::ASCII.GetBytes('v27.01.1' + [char]10 + $asset + [char]10 + $hash)
        $sig = $rsa.SignData($bytes,[Security.Cryptography.HashAlgorithmName]::SHA256,[Security.Cryptography.RSASignaturePadding]::Pkcs1)
        if ($case -eq 'bad-signature') { $sig[0] = $sig[0] -bxor 1 }
        [IO.File]::WriteAllBytes("$zip.sig",$sig)
        if ($case -eq 'tamper') { [IO.File]::AppendAllText($zip,'!') }
        if ($case -eq 'rollback') { [IO.File]::Delete((Join-Path $install $names[1])) }
        $options = @{
            Repository='example/example'; Modulus=[Convert]::ToBase64String($rsa.ExportParameters($false).Modulus)
            Tag='v27.01.1'; Target=$target; Plugin=$plugin; Obs=$obs; ParentId=2147483647; Receipt=$receipt
            ObsHash=(Get-FileHash -LiteralPath $obs).Hash; OriginalHash=(Get-FileHash -LiteralPath $plugin).Hash
        }
        $failure = $null
        $launchState = @{ Count=0 }
        $restart = $case -in 'portable','rollback','changed-obs'
        if ($case -eq 'changed-obs') { $options.ObsHash = '0' * 64 }
        if ($restart) {
            $options.Plugin = '../../plugins/creatora-obs-companion/creatora-obs-companion.dll'
            $options.Receipt = '../../config/result.txt'
            $options.Portable = $true
        }
        [IO.File]::Delete($receipt)
        $mode = if ($restart) { 'Restart' } else { 'Install' }
        try { & $helper @options -Mode $mode } catch { $failure = $_ }
        $expectedStarts = [int]($restart -and $case -ne 'changed-obs')
        if ($expectedStarts -ne $launchState.Count) { throw "Unexpected restart state for $case ($failure)" }
        if (![IO.File]::Exists($receipt)) { throw "No update result for $case" }
        if ($case -in 'tamper','bad-signature','rollback','changed-obs') {
            if (![IO.File]::ReadAllText($receipt).StartsWith('Companion update failed.')) { throw 'Missing failure details' }
            if (!$failure -or [IO.File]::ReadAllText($plugin) -ne 'old' -or
                [IO.File]::ReadAllText((Join-Path $install $names[0])) -ne 'old') { throw "Failed $case ($failure)" }
            if ($case -eq 'rollback' -and "$failure" -notmatch 'qschannelbackend') { throw $failure }
        } else {
            if ($failure) { throw $failure }
            if (![IO.File]::ReadAllText($receipt).StartsWith('Installed Companion')) { throw 'Missing success details' }
            if ([IO.File]::ReadAllText($plugin) -ne 'new') { throw 'No replacement' }
        }
        Write-Output "Passed $case"
    }
} finally {
    $rsa.Dispose()
    $full = [IO.Path]::GetFullPath($testRoot)
    if ([IO.Path]::GetFileName($full) -match '^creatora-test-[a-f0-9]{32}$' -and
        [IO.Path]::GetDirectoryName($full) -eq [IO.Path]::GetTempPath().TrimEnd('\')) {
        Remove-Item -LiteralPath $full -Recurse -Force
    }
}
