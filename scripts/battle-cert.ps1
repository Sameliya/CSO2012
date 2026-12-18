#requires -Version 5.1
# Only the local Bun listener reads this private binary pipe. No key files,
# certificate stores, command-line secrets or external certificate tools.
$ErrorActionPreference = 'Stop'
if (![Console]::IsOutputRedirected) { throw 'A private output pipe is required.' }
$key = [Security.Cryptography.ECDsaCng]::new(256)
try {
    if (!$key.Key.IsEphemeral) { throw 'Expected an ephemeral signing key.' }
    $request = [Security.Cryptography.X509Certificates.CertificateRequest]::new(
        'CN=Local Battle', $key, [Security.Cryptography.HashAlgorithmName]::SHA256)
    $now = [DateTimeOffset]::UtcNow
    $cert = $request.CreateSelfSigned($now.AddMinutes(-5), $now.AddHours(2))
    try {
        $secret = $key.Key.Export([Security.Cryptography.CngKeyBlobFormat]::Pkcs8PrivateBlob)
        try {
            $pipe = [Console]::OpenStandardOutput()
            $der = $cert.RawData
            $pipe.Write([BitConverter]::GetBytes([int]$der.Length), 0, 4)
            $pipe.Write($der, 0, $der.Length)
            $pipe.Write($secret, 0, $secret.Length)
            $pipe.Flush()
        } finally { [Array]::Clear($secret, 0, $secret.Length) }
    } finally { $cert.Dispose() }
} finally { $key.Dispose() }
