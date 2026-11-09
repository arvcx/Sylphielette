<#
    Builds a multi-resolution Windows .ico from a square PNG.

    Why this exists: a one-frame 32x32 icon is what you get from most
    "convert to ico" web tools, and Windows then scales that single 32x32
    bitmap up for Alt+Tab (48), the large-icon view (96) and the shell (256),
    so the mark looks soft everywhere except the taskbar. An .ico is a
    container: one independent image per size, and Windows picks the exact
    match instead of resampling.

    Layout produced here is the classic one every icon editor emits:
      * 16 / 24 / 32 / 48 / 64 / 128 as uncompressed 32bpp BMP (DIB) frames,
        because the shell's small-icon path and some older loaders only read
        DIB entries reliably;
      * 256 as a PNG frame, which is what Vista+ expects for the large size
        and keeps the file small.

    Usage:
      powershell -File tools\make-icon.ps1 `
        -Source "assets\Organic White Z Logo on Charcoal Circle.png" `
        -Output "assets\Zephyr.ico"
#>
param(
    [Parameter(Mandatory = $true)][string]$Source,
    [Parameter(Mandatory = $true)][string]$Output,
    [int[]]$Sizes = @(16, 24, 32, 48, 64, 128, 256),
    [int]$PngAtAndAbove = 256
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

function New-ScaledBitmap {
    param([System.Drawing.Image]$Image, [int]$Size)

    $bmp = New-Object System.Drawing.Bitmap($Size, $Size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    try {
        $g.CompositingMode = [System.Drawing.Drawing2D.CompositingMode]::SourceCopy
        $g.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
        $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
        $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
        $g.Clear([System.Drawing.Color]::Transparent)
        $g.DrawImage($Image, (New-Object System.Drawing.Rectangle(0, 0, $Size, $Size)))
    }
    finally {
        $g.Dispose()
    }
    return $bmp
}

function Get-PixelBytesBottomUp {
    param([System.Drawing.Bitmap]$Bitmap)

    $size = $Bitmap.Width
    $rect = New-Object System.Drawing.Rectangle(0, 0, $size, $size)
    $data = $Bitmap.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly,
                             [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    try {
        $stride = $data.Stride
        $buffer = New-Object byte[] ($stride * $size)
        [System.Runtime.InteropServices.Marshal]::Copy($data.Scan0, $buffer, 0, $buffer.Length)

        # GDI+ hands back BGRA rows top-to-bottom; a DIB frame wants
        # bottom-to-top, and System.Drawing's memory order is already BGRA,
        # which is exactly the DIB channel order. So this is a pure row flip.
        $out = New-Object byte[] ($size * $size * 4)
        for ($y = 0; $y -lt $size; $y++) {
            $srcOffset = ($size - 1 - $y) * $stride
            $dstOffset = $y * $size * 4
            [System.Array]::Copy($buffer, $srcOffset, $out, $dstOffset, $size * 4)
        }
        # The leading comma matters. PowerShell unrolls an array returned from a
        # function into one pipeline object per element, so the caller receives
        # an Object[] rather than a byte[] -- and BinaryWriter then binds to
        # Write(byte) and emits a single coerced byte instead of the frame.
        # Returning a one-element wrapper keeps the array itself intact.
        return , $out
    }
    finally {
        $Bitmap.UnlockBits($data)
    }
}

function New-BmpFrame {
    param([System.Drawing.Bitmap]$Bitmap)

    $size = $Bitmap.Width
    $pixels = Get-PixelBytesBottomUp -Bitmap $Bitmap

    $maskStride = [int]([math]::Floor(($size + 31) / 32) * 4)
    $mask = New-Object byte[] ($maskStride * $size)   # all zero = "use the alpha channel"

    $stream = New-Object System.IO.MemoryStream
    $w = New-Object System.IO.BinaryWriter($stream)
    try {
        $w.Write([uint32]40)                    # biSize
        $w.Write([int32]$size)                  # biWidth
        $w.Write([int32]($size * 2))            # biHeight (XOR + AND)
        $w.Write([uint16]1)                     # biPlanes
        $w.Write([uint16]32)                    # biBitCount
        $w.Write([uint32]0)                     # biCompression = BI_RGB
        $w.Write([uint32]($size * $size * 4))   # biSizeImage
        $w.Write([int32]0)                      # biXPelsPerMeter
        $w.Write([int32]0)                      # biYPelsPerMeter
        $w.Write([uint32]0)                     # biClrUsed
        $w.Write([uint32]0)                     # biClrImportant
        $w.Write($pixels)
        $w.Write($mask)
        return , $stream.ToArray()
    }
    finally {
        $w.Dispose()
        $stream.Dispose()
    }
}

function New-PngFrame {
    param([System.Drawing.Bitmap]$Bitmap, [string]$TempPath)

    $Bitmap.Save($TempPath, [System.Drawing.Imaging.ImageFormat]::Png)
    return , [System.IO.File]::ReadAllBytes($TempPath)
}

$sourcePath = (Resolve-Path -LiteralPath $Source).Path
$image = [System.Drawing.Image]::FromFile($sourcePath)
if ($image.Width -ne $image.Height) {
    throw "the source must be square; got $($image.Width)x$($image.Height)"
}

$tempPng = [System.IO.Path]::Combine([System.IO.Path]::GetTempPath(), "make-icon-$PID.png")
$frames = New-Object 'System.Collections.Generic.List[byte[]]'
$meta = New-Object 'System.Collections.Generic.List[object]'

try {
    foreach ($size in $Sizes) {
        $bmp = New-ScaledBitmap -Image $image -Size $size
        try {
            if ($size -ge $PngAtAndAbove) {
                [byte[]]$bytes = New-PngFrame -Bitmap $bmp -TempPath $tempPng
                $kind = 'png'
            }
            else {
                [byte[]]$bytes = New-BmpFrame -Bitmap $bmp
                $kind = 'bmp'
            }
            $frames.Add($bytes)
            $meta.Add([pscustomobject]@{ Size = $size; Kind = $kind; Length = $bytes.Length })
        }
        finally {
            $bmp.Dispose()
        }
    }
}
finally {
    $image.Dispose()
    if (Test-Path $tempPng) { Remove-Item $tempPng -Force }
}

$outStream = New-Object System.IO.MemoryStream
$writer = New-Object System.IO.BinaryWriter($outStream)
try {
    $writer.Write([uint16]0)                       # reserved
    $writer.Write([uint16]1)                       # type = icon
    $writer.Write([uint16]$frames.Count)

    # Directory entries carry absolute offsets, so they have to be emitted
    # before the payloads but computed with the whole header size known.
    $offset = 6 + (16 * $frames.Count)
    for ($i = 0; $i -lt $frames.Count; $i++) {
        $size = $meta[$i].Size
        $writer.Write([byte]$(if ($size -ge 256) { 0 } else { $size }))   # 0 means 256
        $writer.Write([byte]$(if ($size -ge 256) { 0 } else { $size }))
        $writer.Write([byte]0)                     # palette entry count
        $writer.Write([byte]0)                     # reserved
        $writer.Write([uint16]1)                   # colour planes
        $writer.Write([uint16]32)                  # bits per pixel
        $writer.Write([uint32]$frames[$i].Length)
        $writer.Write([uint32]$offset)
        $offset += $frames[$i].Length
    }
    foreach ($frame in $frames) { $writer.Write($frame) }
    $writer.Flush()

    $outputPath = [System.IO.Path]::GetFullPath((Join-Path (Get-Location) $Output))
    $outputDir = [System.IO.Path]::GetDirectoryName($outputPath)
    if (-not (Test-Path $outputDir)) { New-Item -ItemType Directory -Path $outputDir | Out-Null }
    [System.IO.File]::WriteAllBytes($outputPath, $outStream.ToArray())
}
finally {
    $writer.Dispose()
    $outStream.Dispose()
}

$meta | ForEach-Object { "  {0,3}x{0,-3} {1,-3} {2,7} bytes" -f $_.Size, $_.Kind, $_.Length }
$finalLength = (Get-Item -LiteralPath ([System.IO.Path]::GetFullPath((Join-Path (Get-Location) $Output)))).Length
"wrote {0} ({1} bytes, {2} frames)" -f $Output, $finalLength, $frames.Count
