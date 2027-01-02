param([switch]$Restore, [string]$Launcher)
$ErrorActionPreference = 'Stop'
$package = $PSScriptRoot
$hashes = [ordered]@{
    'Qt6Core.dll' = '5b1b474dc3fbc6853b24efce83337c867cefd9b70ee58ef3c83e85bceb3f8b94'
    'Qt6Gui.dll' = 'f532e06633dc282c9f81b960569e2366bfc274dede4f925d0f0645062a6b9ef0'
    'Qt6Network.dll' = 'ce0daecd065db34b732727a6aca5c366950950af97d1e0a959205f5e0482c704'
    'Qt6Pdf.dll' = 'f22f86d363c0d8c45c2ce1f1f9d020a199b041ebecac0c4d442211753b5bc109'
    'Qt6Svg.dll' = 'c6d2548c3f8e3dddee0ad0be81c90ff6e0a7153f48ee72c822596048d3d6dc21'
    'Qt6Widgets.dll' = '04c24bc97d447c0c0df74fe4790103f00f9e1caf28e30d4c423ecd0c5dc101ed'
    'Qt6Xml.dll' = '7649168639c93332e119b7c955cafa86ee77e23f5d2434281da24e875f643da5'
    'iconengines/qsvgicon.dll' = '8167fff8bd22bd35ce0b31a041343008efb736c4559765064f62380651441d97'
    'imageformats/qsvg.dll' = '2d51869aa1c88651d9b7fce7ded75ba7af15cacc68b8d87d93d79d76dcdb031a'
    'libgcc_s_seh-1.dll' = '172cfdc9d83703ec0a0ca2cee08f6cf2a166b801717ee51a56b3a63b36bc2f83'
    'libstdc++-6.dll' = '5fe5d4d8f6636eb6f2dc55be99dc5dc8a6c40db1abdf592e84480d1e6985abd0'
    'libwinpthread-1.dll' = 'fc3cd567190f3f24e8201c2e1602f7d1f1e583a572efb7dbd8746d7928538e94'
    'platforms/qwindows.dll' = 'fd91be3881fe0da1d80d65b5b59a08b226e19ea95b409ace19dd3971d753e947'
    'styles/qmodernwindowsstyle.dll' = '4cbae437b5cd09fdb1586c69781b97c13bd5da279a59f1802b54a74b87181b38'
    'tls/qschannelbackend.dll' = 'a48e141998a69bf250c513618874c5d0e1838b72f15d0a28efd2dda314b90499'
    'launcher.exe' = '8ec762a7e1202dbbbd79b8edc30598bfe505fc94b914d776defc339dd5107da8'
}
function FileHash($path) {
    if ([IO.File]::Exists($path)) { return (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash }
    if (Test-Path -LiteralPath $path) { throw "Ожидался файл: $path" }
    return '-'
}
function CopyChecked($from,$to,$expected) {
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($to))
    [IO.File]::Copy($from,$to)
    if ((FileHash $to) -ne $expected) { throw "Ошибка проверки копии $to" }
}
function PutFile($source,$dest,$expected) {
    if ($expected -eq '-') {
        [IO.File]::Delete($dest)
        return
    }
    $temp = $dest + '.' + [guid]::NewGuid().ToString() + '.tmp'
    try {
        CopyChecked $source $temp $expected
        if ([IO.File]::Exists($dest)) { [IO.File]::Replace($temp,$dest,($temp+'.old')) }
        else { [IO.File]::Move($temp,$dest) }
        if ([IO.File]::Exists($temp+'.old')) { [IO.File]::Delete($temp+'.old') }
    } finally { if ([IO.File]::Exists($temp)) { [IO.File]::Delete($temp) } }
}
function ChooseLauncher {
    foreach ($rel in @('deploy/bin','bin','.')) {
        $path = Join-Path (Join-Path $package $rel) 'launcher.exe'
        if ([IO.File]::Exists($path)) { return $path }
    }
    Add-Type -AssemblyName System.Windows.Forms
    $dlg = New-Object System.Windows.Forms.OpenFileDialog
    $dlg.Title = 'Выберите launcher.exe в папке deploy\bin МАГИСТРАЛИ'
    $dlg.Filter = 'Лаунчер МАГИСТРАЛЬ|launcher.exe'
    if ($dlg.ShowDialog() -eq 'OK') { return $dlg.FileName }
}
try {
    if (!$Launcher) { $Launcher = ChooseLauncher }
    if (!$Launcher) { exit 0 }
    $exe = Get-Item -LiteralPath $Launcher
    $bin = $exe.DirectoryName
    if ($exe.Name -ne 'launcher.exe' -or !(Test-Path -LiteralPath (Join-Path $bin '../cfg/launcher.xml') -PathType Leaf)) {
        throw 'Выберите launcher.exe из папки bin установленного тренажёра.'
    }
    if ($package -eq $bin) { throw 'Распакуйте обновление отдельно от папки bin.' }
    foreach ($proc in (Get-Process -Name launcher,simulator,viewer,route-map -ErrorAction SilentlyContinue)) {
        if ($proc.Path -and (Split-Path -LiteralPath $proc.Path) -eq $bin) {
            throw 'Закройте лаунчер и тренажёр и повторите попытку.'
        }
    }
    $backup = Join-Path $bin 'launcher-backup-682'
    $legacy = Join-Path $bin 'launcher.before-dark-ui.bak'
    $manifest = Join-Path $backup 'files.json'
    $previousLaunchers = @('d9454abb1758187fc481d547ecd79fc80b4c05b3d6b5454ebd74ea78c053da93', 'a0ba48c45dbcb676f752361ac9a4b2a44161ec158204292049a723941d662fad', '8c6ecc7feefb4df9daebd50ad59c8c0e102a9292160fb7eda08819cc545cf890', '8163a9b15fe2c900e47192a66d1ae18068381d834bd154f6ced3078515d6e504', 'efaa783c8588afda0edfef49a6747ec1306917289e28386ce266d7a268a38f18', 'c1f31f821609eb09d6edc6067da9871c9dfe697dc27c95a80a9396d4a844e6a4')
    $original = @{}
    if (Test-Path -LiteralPath $backup) {
        $meta = Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json
        foreach ($name in $hashes.Keys) {
            $value = $meta.$name
            if ($value -notmatch '^(?:[0-9a-f]{64}|-)$' -or (FileHash (Join-Path $backup $name)) -ne $value) {
                throw "Повреждена резервная копия $name"
            }
            $original[$name] = $value
        }
        if ($original['launcher.exe'] -eq '-') { throw 'Нет резервной копии лаунчера.' }
    }
    $names = @($hashes.Keys)
    $legacyOnly = $Restore -and !$original.Count
    if ($legacyOnly) {
        if (![IO.File]::Exists($legacy)) { throw 'Резервная копия не найдена.' }
        $names = @('launcher.exe')
        Write-Host 'Найдена только старая копия EXE. DLL не изменятся.'
    }
    $before = @{}
    $want = @{}
    $source = @{}
    $changes = @()
    foreach ($name in $names) {
        $before[$name] = FileHash (Join-Path $bin $name)
        if ($legacyOnly) {
            $source[$name] = $legacy
            $want[$name] = FileHash $legacy
        } elseif ($Restore) {
            $source[$name] = Join-Path $backup $name
            $want[$name] = $original[$name]
        } else {
            $part = if ($name -eq 'launcher.exe') { 'launcher-new.exe' } else { $name }
            $source[$name] = Join-Path $package $part
            $want[$name] = $hashes[$name]
            if ((FileHash $source[$name]) -ne $want[$name]) { throw "Отсутствует или повреждён $part. Распакуйте весь архив." }
        }
        if ($before[$name] -ne $want[$name]) {
            $knownUpgrade = $name -eq 'launcher.exe' -and $before[$name] -in $previousLaunchers
            if (!$knownUpgrade -and $original.Count -and $before[$name] -ne '-' -and $before[$name] -ne $hashes[$name] -and $before[$name] -ne $original[$name]) {
                throw "Файл $name изменился после обновления. Во избежание потери изменений замена отменена."
            }
            $changes += $name
        }
    }
    if (!$changes.Count) {
        Write-Host 'Файлы уже в нужном состоянии.'
        if (!$Restore) { Start-Process -FilePath $exe.FullName -WorkingDirectory $bin }
        exit 0
    }
    Write-Host $bin
    if ($Restore) { Write-Host 'Восстановить предыдущие файлы?' }
    else { Write-Host 'Установить лаунчер и общие библиотеки Qt 6.8.2 и MinGW?' }
    Write-Host ($changes -join ', ')
    if ((Read-Host 'Для подтверждения введите 1') -ne '1') { exit 0 }

    # Снимок перед каждой операцией позволяет отменить и неудачное восстановление.
    $snapshot = Join-Path $bin ('launcher-snapshot-'+[guid]::NewGuid().ToString())
    [void][IO.Directory]::CreateDirectory($snapshot)
    foreach ($name in $names) {
        if ($before[$name] -ne '-') {
            CopyChecked (Join-Path $bin $name) (Join-Path $snapshot $name) $before[$name]
        }
    }
    # Если ранее заменили только EXE, старые DLL нужно вернуть вместе с исходным EXE.
    $saved = $before.Clone()
    if (!$Restore -and !$original.Count -and $before['launcher.exe'] -in ($previousLaunchers + $hashes['launcher.exe']) -and [IO.File]::Exists($legacy)) {
        $saved['launcher.exe'] = FileHash $legacy
        PutFile $legacy (Join-Path $snapshot 'launcher.exe') $saved['launcher.exe']
        Write-Host 'Для отката сохранён исходный EXE предыдущего обновления.'
    }
    $saved | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $snapshot 'files.json') -Encoding UTF8
    $keep = !$Restore -and !$original.Count
    if ($keep) {
        [IO.Directory]::Move($snapshot,$backup)
        $snapshot = $backup
        Write-Host "Резервная копия сохранена в $backup"
    }
    $done = @()
    try {
        foreach ($name in $changes) {
            $dest = Join-Path $bin $name
            if ((FileHash $dest) -ne $before[$name]) { throw "Файл изменился во время установки: $name" }
            PutFile $source[$name] $dest $want[$name]
            $done += $name
        }
        if (!$Restore) {
            $p = Start-Process -FilePath $exe.FullName -WorkingDirectory $bin -PassThru
            if ($p.WaitForExit(5500) -and $p.ExitCode -ne 0) { throw "Ошибка запуска $($p.ExitCode)" }
        }
    } catch {
        $failure = $_.Exception.Message
        $failed = @()
        [array]::Reverse($done)
        foreach ($name in $done) {
            try { PutFile (Join-Path $snapshot $name) (Join-Path $bin $name) $before[$name] }
            catch { $failed += $name }
        }
        if ($failed.Count) { throw "$failure. Не удалось вернуть $failed. Копии в $snapshot" }
        throw "$failure. Изменения отменены."
    }
    if (!$keep) { [IO.Directory]::Delete($snapshot,$true) }
    Write-Host 'Готово.'
} catch {
    Write-Host $_.Exception.Message -ForegroundColor Red
    exit 1
}
