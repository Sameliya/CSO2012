function Invoke-PostgresBootstrap {
    param(
        [string]$File,
        [string]$Arguments,
        [string]$Password,
        [string]$Role
    )
    $process = New-Object System.Diagnostics.Process
    $start = $process.StartInfo
    $start.FileName = $File
    $start.Arguments = $Arguments
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardInput = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    [byte[]]$bytes = if ($Password) { [Text.Encoding]::ASCII.GetBytes("ALTER ROLE $Role PASSWORD '$Password'" + [char]10) }
    try {
        if (!$process.Start()) { throw 'Could not start PostgreSQL bootstrap.' }
        $out = $process.StandardOutput.ReadToEndAsync()
        $err = $process.StandardError.ReadToEndAsync()
        try {
            if ($bytes) { $process.StandardInput.BaseStream.Write($bytes, 0, $bytes.Length) }
        } finally { $process.StandardInput.Close() }
        if (!$process.WaitForExit(30000)) {
            $process.Kill()
            $process.WaitForExit()
            throw 'PostgreSQL bootstrap timed out.'
        }
        if ($Password -and ($out.Result.Contains($Password) -or $err.Result.Contains($Password))) {
            throw 'PostgreSQL bootstrap exposed private input.'
        }
        if ($process.ExitCode -ne 0 -or $err.Result -match '\b(ERROR|FATAL|PANIC):') {
            throw "PostgreSQL bootstrap failed in $([IO.Path]::GetFileName($File))."
        }
    } finally {
        if ($bytes) { [Array]::Clear($bytes, 0, $bytes.Length) }
        $process.Dispose()
    }
}

function Initialize-LocalPostgres {
    param(
        [string]$File,
        [string]$Directory,
        [ValidateSet('local_owner', 'preflight')][string]$Role,
        [string]$Password,
        [switch]$NoSync
    )
    if ($Password -cnotmatch '^[0-9a-f]{64}$' -or $Directory -match '["\r\n]' -or
        (Test-Path -LiteralPath $Directory)) { throw 'Invalid local PostgreSQL bootstrap input.' }
    $target = '-D "' + $Directory + '"'
    # Start with all connections denied. Set the credential offline on anonymous stdin.
    $arguments = "$target -U $Role --encoding=UTF8 --locale=C --auth=reject"
    if ($NoSync) { $arguments += ' --no-sync' }
    Invoke-PostgresBootstrap -File $File -Arguments $arguments
    $postgres = Join-Path (Split-Path -Parent $File) 'postgres.exe'
    Invoke-PostgresBootstrap -File $postgres -Password $Password -Role $Role -Arguments (
        "--single $target -c log_statement=none -c log_min_error_statement=panic postgres"
    )
    Set-Content -LiteralPath (Join-Path $Directory 'pg_hba.conf') -Encoding ascii -Value (
        'host all all 127.0.0.1/32 scram-sha-256'
    )
}

function Invoke-DatabaseBun {
    param(
        [string]$File,
        [string]$WorkingDirectory,
        [string[]]$Arguments,
        [hashtable]$InputData,
        [int[]]$AcceptedExit = @(0)
    )
    if ($Arguments -match '[^a-zA-Z0-9_.\\/-]') { throw 'Invalid database startup arguments.' }
    $process = New-Object System.Diagnostics.Process
    $start = $process.StartInfo
    $start.FileName = $File
    $start.WorkingDirectory = $WorkingDirectory
    $start.Arguments = $Arguments -join ' '
    $start.UseShellExecute = $false
    $start.RedirectStandardInput = $true
    foreach ($name in 'CSO_PG_PASSWORD','CSO_PG_OWNER','CSO_CHECK_PASSWORD','CSO_TEST_PASSPHRASE') {
        $start.EnvironmentVariables.Remove($name)
    }
    $bytes = [Text.Encoding]::UTF8.GetBytes(($InputData | ConvertTo-Json -Compress))
    try {
        if (!$process.Start()) { throw 'Could not start the local database program.' }
        try { $process.StandardInput.BaseStream.Write($bytes, 0, $bytes.Length) }
        finally { $process.StandardInput.Close() }
        $process.WaitForExit()
        if ($process.ExitCode -notin $AcceptedExit) { throw "Local database program returned $($process.ExitCode)." }
    } finally {
        [Array]::Clear($bytes, 0, $bytes.Length)
        $process.Dispose()
    }
}
