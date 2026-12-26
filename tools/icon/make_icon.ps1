# Draws the icon of Radiation: three rays of light around a brush, on dark.
#   powershell -NoProfile -File tools/icon/make_icon.ps1 data/icon
param([Parameter(Mandatory)][string]$To)
Add-Type -AssemblyName System.Drawing
$ErrorActionPreference = 'Stop'

function Get-Points([double]$middle, [double]$radius, [double[]]$degrees) {
    $degrees | ForEach-Object { $a = $_ * [Math]::PI / 180; New-Object System.Drawing.PointF ([single]($middle + $radius * [Math]::Cos($a))), ([single]($middle + $radius * [Math]::Sin($a))) }
}
function Get-Color([string]$hex) { [System.Drawing.ColorTranslator]::FromHtml($hex) }

function New-Picture([int]$size) {
    # Four times as large, and then made smaller, so that the edges are smooth.
    $n = $size * 4; $m = $n / 2.0
    $large = New-Object System.Drawing.Bitmap $n, $n
    $g = [System.Drawing.Graphics]::FromImage($large)
    $g.SmoothingMode = 'AntiAlias'
    $small = $size -le 24
    $edge = [single]($n * $(if ($small) { 0.0 } else { 0.02 })); $round = [single]($n * 0.42); $side = [single]($n - 2 * $edge)
    $shape = New-Object System.Drawing.Drawing2D.GraphicsPath
    $far = [single]($edge + $side - $round)
    $shape.AddArc($edge, $edge, $round, $round, 180, 90); $shape.AddArc($far, $edge, $round, $round, 270, 90)
    $shape.AddArc($far, $far, $round, $round, 0, 90); $shape.AddArc($edge, $far, $round, $round, 90, 90); $shape.CloseFigure()
    $whole = New-Object System.Drawing.RectangleF 0, 0, $n, $n
    $back = New-Object System.Drawing.Drawing2D.LinearGradientBrush $whole, (Get-Color '#2c3742'), (Get-Color '#12171c'), 90
    $g.FillPath($back, $shape)
    # The rays. Each is a sixth of a ring.
    $outer = $n * $(if ($small) { 0.46 } else { 0.41 }); $inner = $n * $(if ($small) { 0.20 } else { 0.185 })
    $light = New-Object System.Drawing.Drawing2D.LinearGradientBrush $whole, (Get-Color '#ffd23c'), (Get-Color '#ff8a00'), 90
    foreach ($begin in 60, 180, 300) {
        $ray = New-Object System.Drawing.Drawing2D.GraphicsPath
        $ray.AddArc([single]($m - $outer), [single]($m - $outer), [single](2 * $outer), [single](2 * $outer), $begin, 60)
        $ray.AddArc([single]($m - $inner), [single]($m - $inner), [single](2 * $inner), [single](2 * $inner), $begin + 60, -60)
        $ray.CloseFigure()
        $g.FillPath($light, $ray)
    }
    # The brush in the middle: a cube seen from a corner. Too small for that, it is a dot.
    if ($small) {
        $r = $n * 0.12
        $g.FillEllipse($light, [single]($m - $r), [single]($m - $r), [single](2 * $r), [single](2 * $r))
    } else {
        $r = $n * 0.135
        $c = New-Object System.Drawing.PointF ([single]$m), ([single]$m)
        $p = Get-Points $m $r @(-90, -30, 30, 90, 150, 210)
        foreach ($face in @(@('#fff3c4', 5, 0, 1), @('#ff9d0a', 1, 2, 3), @('#d96a00', 3, 4, 5))) {
            $paint = New-Object System.Drawing.SolidBrush (Get-Color $face[0])
            $g.FillPolygon($paint, [System.Drawing.PointF[]]@($p[$face[1]], $p[$face[2]], $p[$face[3]], $c))
        }
    }
    $g.Dispose()
    $out = New-Object System.Drawing.Bitmap $size, $size
    $g = [System.Drawing.Graphics]::FromImage($out)
    $g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'; $g.CompositingMode = 'SourceCopy'
    $g.DrawImage($large, (New-Object System.Drawing.Rectangle 0, 0, $size, $size))
    $g.Dispose(); $large.Dispose()
    $bytes = New-Object System.IO.MemoryStream
    $out.Save($bytes, [System.Drawing.Imaging.ImageFormat]::Png); $out.Dispose()
    , $bytes.ToArray()
}

# The plain form of a picture in an icon. Not every program reads a PNG there.
function ConvertTo-Dib([byte[]]$png, [int]$n) {
    $b = New-Object System.Drawing.Bitmap (New-Object System.IO.MemoryStream (, $png))
    $out = New-Object System.IO.MemoryStream
    $w = New-Object System.IO.BinaryWriter $out
    foreach ($v in 40, $n, (2 * $n)) { $w.Write([int32]$v) }
    $w.Write([uint16]1); $w.Write([uint16]32)
    foreach ($v in 0, (4 * $n * $n), 0, 0, 0, 0) { $w.Write([int32]$v) }
    for ($y = $n - 1; $y -ge 0; --$y) { for ($x = 0; $x -lt $n; ++$x) { $w.Write([int32]$b.GetPixel($x, $y).ToArgb()) } }
    $w.Write((New-Object byte[] ($n * [Math]::Floor(($n + 31) / 32) * 4))) # the old mask. The alpha counts.
    $w.Flush(); $b.Dispose()
    , $out.ToArray()
}

$folder = (Resolve-Path $To).Path
$sizes = 16, 20, 24, 32, 40, 48, 64, 128, 256
$pictures = @{}
foreach ($s in $sizes) { $pictures[$s] = New-Picture $s }
[System.IO.File]::WriteAllBytes((Join-Path $folder 'radiation.png'), $pictures[256])
foreach ($s in $sizes -lt 256) { $pictures[$s] = ConvertTo-Dib $pictures[$s] $s }
$ico = New-Object System.IO.MemoryStream
$w = New-Object System.IO.BinaryWriter $ico
$w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$sizes.Count)
$at = 6 + 16 * $sizes.Count
foreach ($s in $sizes) {
    $w.Write([byte]($s % 256)); $w.Write([byte]($s % 256)); $w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]32)
    $w.Write([uint32]$pictures[$s].Length); $w.Write([uint32]$at); $at += $pictures[$s].Length
}
foreach ($s in $sizes) { $w.Write([byte[]]$pictures[$s]) }
$w.Flush()
[System.IO.File]::WriteAllBytes((Join-Path $folder 'radiation.ico'), $ico.ToArray())
