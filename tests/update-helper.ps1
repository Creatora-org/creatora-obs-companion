$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$testRoot = Join-Path ([IO.Path]::GetTempPath()) ('creatora-test-' + [guid]::NewGuid().ToString('N'))
$helper = Join-Path $testRoot 'apply-update.ps1'
$install = Join-Path $testRoot 'fake OBS'
$source = Join-Path $testRoot 'payload'
$plugin = Join-Path $install 'creatora-obs-companion.dll'
$obs = Join-Path $install 'obs64.exe'
$receipt = Join-Path $testRoot 'result.txt'
$names = 'Qt6WebSockets.dll','tls/qschannelbackend.dll','creatora-obs-companion.dll'
$rsa = [Security.Cryptography.RSACng]::new(3072)
try {
    [void][IO.Directory]::CreateDirectory((Join-Path $install 'tls'))
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot '../scripts/apply-update.ps1') -Destination $helper
    [IO.File]::WriteAllText($obs, 'obs')
    foreach ($case in 'tamper','bad-signature','rollback','install','32.1','32.2','33.1.0-beta1','32.1.2','32.2.2','33.0.1') {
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
        try { & $helper @options -Mode Install } catch { $failure = $_ }
        if ($case -in 'tamper','bad-signature','rollback') {
            if (!$failure -or [IO.File]::ReadAllText($plugin) -ne 'old' -or
                [IO.File]::ReadAllText((Join-Path $install $names[0])) -ne 'old') { throw "Failed $case ($failure)" }
            if ($case -eq 'rollback' -and "$failure" -notmatch 'qschannelbackend') { throw $failure }
        } else {
            if ($failure) { throw $failure }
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
