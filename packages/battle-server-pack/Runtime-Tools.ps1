function Assert-LocalDirectory([string]$Directory) {
    if ($Directory -notmatch '^[a-zA-Z]:\\') { throw 'Use a local directory with a drive letter.' }
    for ($dir = [IO.DirectoryInfo]::new($Directory); $dir; $dir = $dir.Parent) {
        if (!$dir.Exists -or ($dir.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Unavailable or redirected directory: $dir"
        }
    }
}

function Get-ToolFile([string]$Path) {
    $entry = Get-Item -LiteralPath $Path -Force
    if ($entry.PSIsContainer -or ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Unexpected tool file type: $Path"
    }
    return $entry
}

function Get-VerifiedTools([string]$Tools) {
    $bunDir = '@oven\bun-windows-x64\bin'
    $pgDir = '@embedded-postgres\windows-x64\native'
    $bun = Join-Path $Tools $bunDir
    $pg = Join-Path $Tools $pgDir
    Assert-LocalDirectory $bun
    Assert-LocalDirectory $pg
    $exe = Get-ToolFile (Join-Path $bun 'bun.exe')
    if (@(Get-ChildItem -LiteralPath $bun -Force).Count -ne 1 -or
        (Get-FileHash -Algorithm SHA256 -LiteralPath $exe.FullName).Hash -ne
        'E06AD0864463C68892AE71A2A64AF7EAE1585CAC5DD9B80BC042F45605587CB1') {
        throw 'Expected the verified Bun 1.4.5 Windows x64 binary.'
    }

    $manifest = [Text.StringBuilder]::new()
    $files = [Collections.Generic.Dictionary[string,IO.FileInfo]]::new([StringComparer]::Ordinal)
    $folders = [Collections.Generic.Stack[string]]::new()
    $folders.Push($pg)
    while ($folders.Count) {
        foreach ($entry in Get-ChildItem -LiteralPath $folders.Pop() -Force) {
            if ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw "Unexpected redirect in PostgreSQL tools: $($entry.FullName)"
            }
            if ($entry.PSIsContainer) { $folders.Push($entry.FullName) }
            else {
                $relative = $entry.FullName.Substring($pg.Length + 1).Replace('\', '/')
                $files.Add($relative, $entry)
            }
        }
    }
    [string[]]$ordered = @($files.Keys)
    [Array]::Sort($ordered, [StringComparer]::Ordinal)
    foreach ($relative in $ordered) {
        $entry = $files[$relative]
        $digest = (Get-FileHash -Algorithm SHA256 -LiteralPath $entry.FullName).Hash.ToLowerInvariant()
        $null = $manifest.Append("$relative`t$($entry.Length)`t$digest`n")
    }
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        $actual = [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($manifest.ToString()))).Replace('-', '')
    } finally { $sha.Dispose() }
    if ($files.Count -ne 1488 -or $actual -ne 'AA6EEA003F6AC93F7095FBD94E7157AB50A57B09A6BCA31E7FDBDBB646109738') {
        throw 'Expected the verified PostgreSQL 17.12 Windows x64 native tree.'
    }
    return @("$bunDir\bun.exe") + @($ordered | ForEach-Object { Join-Path $pgDir $_ })
}

function Install-VerifiedTools([string]$Root, [string]$Source) {
    $scripts = Join-Path $Root 'scripts'
    Assert-LocalDirectory $scripts
    $target = Join-Path $scripts 'windows-tools'
    if (Test-Path -LiteralPath $target) {
        $null = Get-VerifiedTools (Join-Path $target 'node_modules')
        return
    }
    if (!$Source) { throw 'Supply -ToolsDirectory with the prepared Windows x64 node_modules directory.' }
    $files = Get-VerifiedTools $Source
    $staging = Join-Path $scripts ('.pack-tools-' + [Guid]::NewGuid().ToString('N'))
    $stagedTools = Join-Path $staging 'node_modules'
    $null = New-Item -ItemType Directory -Path $staging
    try {
        foreach ($relative in $files) {
            $file = Join-Path $stagedTools $relative
            $null = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($file))
            [IO.File]::Copy((Join-Path $Source $relative), $file, $false)
        }
        $null = Get-VerifiedTools $stagedTools
        Assert-LocalDirectory $staging
        if ([IO.Path]::GetDirectoryName($staging) -ne $scripts -or [IO.Path]::GetDirectoryName($target) -ne $scripts) {
            throw 'Unexpected tool installation paths.'
        }
        [IO.Directory]::Move($staging, $target)
    } finally {
        if (Test-Path -LiteralPath $staging) {
            Assert-LocalDirectory $staging
            if ([IO.Path]::GetDirectoryName($staging) -eq $scripts -and
                [IO.Path]::GetFileName($staging) -match '^\.pack-tools-[a-f0-9]{32}$') {
                Remove-Item -LiteralPath $staging -Recurse -Force
            }
        }
    }
}
