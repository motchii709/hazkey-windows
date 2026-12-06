param(
    [Parameter(Mandatory = $true)][string]$Executable
)

$ErrorActionPreference = 'Stop'
$portFile = Join-Path $env:LOCALAPPDATA 'hazkey\runtime\hazkey-server.port'
if (Test-Path $portFile) {
    Remove-Item $portFile -Force
}

$process = Start-Process -FilePath $Executable -PassThru
try {
    $ready = $false
    for ($i = 0; $i -lt 60; $i++) {
        if (Test-Path $portFile) {
            $ready = $true
            break
        }
        Start-Sleep -Milliseconds 250
    }
    if (-not $ready) {
        throw 'hazkey-server did not create its port file'
    }

    $portText = (Get-Content $portFile -Raw).Trim()
    $port = [int]$portText
    Write-Host "server port: $port"

    $client = [System.Net.Sockets.TcpClient]::new('127.0.0.1', $port)
    try {
        $stream = $client.GetStream()
        $stream.ReadTimeout = 5000
        $stream.WriteTimeout = 5000

        # RequestEnvelope { new_composing_text = {} } => field 1, length 0
        $payload = [byte[]](0x0A, 0x00)
        $length = [BitConverter]::GetBytes([uint32]$payload.Length)
        [Array]::Reverse($length)
        $stream.Write($length, 0, 4)
        $stream.Write($payload, 0, $payload.Length)

        $header = New-Object byte[] 4
        $received = $stream.Read($header, 0, 4)
        if ($received -ne 4) { throw 'short response header' }
        [Array]::Reverse($header)
        $responseLength = [BitConverter]::ToUInt32($header, 0)
        if ($responseLength -eq 0 -or $responseLength -gt 1048576) {
            throw "invalid response length: $responseLength"
        }
        $response = New-Object byte[] $responseLength
        $offset = 0
        while ($offset -lt $responseLength) {
            $count = $stream.Read($response, $offset, $responseLength - $offset)
            if ($count -le 0) { throw 'short response body' }
            $offset += $count
        }

        # ResponseEnvelope { status = SUCCESS(1) } => 0x08 0x01
        if ($response.Length -lt 2 -or $response[0] -ne 0x08 -or $response[1] -ne 0x01) {
            throw ('unexpected response: ' + [BitConverter]::ToString($response))
        }
        Write-Host 'hazkey-server smoke test passed'
    } finally {
        $client.Dispose()
    }
} finally {
    Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
}
