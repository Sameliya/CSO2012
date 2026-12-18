#requires -Version 5.1
# Used by host-check and by the native lobby integration test.
Add-Type -AssemblyName System.Drawing
function Save-NativeCapture {
    param([string[]]$Rows, [ValidateSet('100', '15', 'before', 'fired', 'reloaded', 'selected', 'score', 'restart',
        'Menu','login','shop','stock','shop-detail','shop-confirm','shop-result','stock-rentals',
        'stock-box-cancel','stock-box-confirm','stock-box-result','stock-box-after','server-list','channel-list','room-list','members',
        'kit-shop','kit-shop-detail','kit-shop-confirm','kit-shop-result','kit-stock-deagle','kit-stock-usp','kit-stock-expired',
        'kit-stock-expiry-reply')][string]$Frame)
    $menu = $Frame -in @('Menu','login','shop','stock','shop-detail','shop-confirm','shop-result','stock-rentals',
        'stock-box-cancel','stock-box-confirm','stock-box-result','stock-box-after','server-list','channel-list','room-list','members',
        'kit-shop','kit-shop-detail','kit-shop-confirm','kit-shop-result','kit-stock-deagle','kit-stock-usp','kit-stock-expired',
        'kit-stock-expiry-reply')
    if ($menu) {
        $width, $height = 1024, 768
        $name = if ($Frame -eq 'Menu') { 'game-ui.png' } else { "$Frame.png" }
        $pattern = '^Menu row (?<y>[0-9]{1,3}) (?<data>[a-zA-Z0-9+/]{5462}==)$'
        if ($Rows.Count -ne $height) { throw 'Incomplete GameUI capture' }
    } else {
        $width, $height = 1280, 720
        $name = "hud-$Frame.png"
        $pattern = '^HUD row (?<hp>100|15|before|fired|reloaded|selected|score|restart) (?<y>[0-9]{1,3}) (?<data>[a-zA-Z0-9+/]{6827}=)$'
    }
    $rowBytes = $width * 4
    $destination = Join-Path $root '.local\host\client-ui'
    if (!(Test-Path -LiteralPath $destination)) { $null = New-Item -ItemType Directory -Path $destination }
    $folder = Get-Item -LiteralPath $destination -Force
    if (!$folder.PSIsContainer -or ($folder.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Unexpected UI capture directory'
    }
    $image = New-Object System.Drawing.Bitmap($width,$height,[Drawing.Imaging.PixelFormat]::Format32bppRgb)
    try {
        $bounds = New-Object Drawing.Rectangle(0,0,$width,$height)
        $lock = $image.LockBits($bounds,[Drawing.Imaging.ImageLockMode]::WriteOnly,$image.PixelFormat)
        try {
            $lastY = -1
            # HUD_Redraw omits black scanlines. GameUI sends the entire image.
            if (!$menu) {
                $empty = [byte[]]::new($rowBytes)
                for ($y = 0; $y -lt $height; $y++) {
                    [Runtime.InteropServices.Marshal]::Copy($empty,0,[IntPtr]::Add($lock.Scan0,$y*$lock.Stride),$rowBytes)
                }
            }
            foreach ($line in $Rows) {
                if ($line -cnotmatch $pattern) { throw "Invalid pixel row for $name" }
                if (!$menu -and $Matches.hp -ne $Frame) { continue }
                $y = [int]$Matches.y
                if ($y -le $lastY -or $y -ge $height -or ($menu -and $y -ne ($lastY + 1))) {
                    throw "Unordered pixel rows for $name"
                }
                $bytes = [Convert]::FromBase64String($Matches.data)
                if ($bytes.Length -ne $rowBytes) { throw "Truncated pixel row for $name" }
                [Runtime.InteropServices.Marshal]::Copy($bytes,0,[IntPtr]::Add($lock.Scan0,$y*$lock.Stride),$rowBytes)
                $lastY = $y
            }
            if (!$menu -and $lastY -lt 683) { throw 'Missing native HUD bottom row' }
        } finally { $image.UnlockBits($lock) }
        $path = Join-Path $destination $name
        $temp = Join-Path $destination ([IO.Path]::GetRandomFileName())
        $stream = [IO.File]::Open($temp,'CreateNew','Write','None')
        try {
            try { $image.Save($stream,[Drawing.Imaging.ImageFormat]::Png) } finally { $stream.Dispose() }
            if (Test-Path -LiteralPath $path) {
                if ((Get-Item -LiteralPath $path -Force).LinkType) { throw 'Unexpected UI capture link' }
                [IO.File]::Replace($temp,$path,[System.Management.Automation.Language.NullString]::Value)
            } else { [IO.File]::Move($temp,$path) }
        } finally { if ([IO.File]::Exists($temp)) { [IO.File]::Delete($temp) } }
        if ($menu) { Write-Output "Original GameUI capture $path" }
        else { Write-Output "Original client HUD capture $path" }
    } finally { $image.Dispose() }
}
