param([switch]$Preview,[switch]$CardLab)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$assets = Join-Path $root 'launcher-assets'
if (-not (Test-Path -LiteralPath $assets)) {
    New-Item -ItemType Directory -Path $assets | Out-Null
}
$framework = Join-Path $env:SystemRoot 'Microsoft.NET\Framework64\v4.0.30319'
$compiler = Join-Path $framework 'csc.exe'
$icon = Join-Path $assets 'arcade.ico'
$source = Join-Path $root 'Launcher.cs'
$relay = Join-Path $root 'CobraLan.cs'
$menu = Join-Path $root 'LanMenu.cs'

# Small original application icon, stored as PNG frames in a Windows icon container.
Add-Type -AssemblyName System.Drawing
$sizes = @(16,24,32,48,64,128,256)
$frames = [System.Collections.Generic.List[byte[]]]::new()
foreach ($size in $sizes) {
    $bmp = [System.Drawing.Bitmap]::new($size,$size)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.ScaleTransform(($size / 64.0),($size / 64.0))
    $base = [System.Drawing.SolidBrush]::new([System.Drawing.ColorTranslator]::FromHtml('#18182C'))
    $g.FillEllipse($base,0,0,64,64)
    $base.Dispose()
    foreach ($i in 0,1,2) {
        $brush = [System.Drawing.SolidBrush]::new([System.Drawing.ColorTranslator]::FromHtml(@('#FF664D','#FF9C49','#FFD263')[$i]))
        $x = 9 + $i * 13
        $vertices = [System.Drawing.PointF[]]@(
            [System.Drawing.PointF]::new($x,15), [System.Drawing.PointF]::new(($x+10),15),
            [System.Drawing.PointF]::new(($x+22),32), [System.Drawing.PointF]::new(($x+10),49),
            [System.Drawing.PointF]::new($x,49), [System.Drawing.PointF]::new(($x+12),32)
        )
        $g.FillPolygon($brush,$vertices)
        $brush.Dispose()
    }
    $g.Dispose()
    $buf=[System.IO.MemoryStream]::new()
    $bmp.Save($buf,[System.Drawing.Imaging.ImageFormat]::Png)
    $frames.Add($buf.ToArray())
    $bmp.Dispose()
    $buf.Dispose()
}
$writer = [System.IO.BinaryWriter]::new([System.IO.File]::Create($icon))
try {
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]$frames.Count)
    $offset = 6+16*$frames.Count
    for ($i=0; $i -lt $frames.Count; $i++) {
        $writer.Write([byte]($sizes[$i]%256))
        $writer.Write([byte]($sizes[$i]%256))
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([int]$frames[$i].Length)
        $writer.Write([int]$offset)
        $offset += $frames[$i].Length
    }
    foreach ($frame in $frames) { $writer.Write([byte[]]$frame) }
} finally { $writer.Dispose() }

$options = @('/reference:System.Web.Extensions.dll','/nologo','/optimize+','/platform:x64','/codepage:65001',"/win32icon:$icon")
foreach ($ref in 'WindowsBase','PresentationCore','PresentationFramework') {
    $options += "/reference:$framework\WPF\$ref.dll"
}
$options += "/reference:$framework\System.Xaml.dll"
$options += "/resource:$root\orbit.png,orbit.png"
if ($Preview) {
    $exe = Join-Path $assets 'Preview.exe'
    $options += @('/define:RENDER_ONLY','/target:exe')
} elseif ($CardLab) {
    $staging = Join-Path $root 'qa\cardlab'
    if (-not (Test-Path -LiteralPath $staging -PathType Container)) { throw "Missing $staging" }
    $exe = Join-Path $staging 'CobraLauncher.exe'
    $options += '/target:winexe'
} else {
    $exe = Join-Path $root 'CobraLauncher.exe'
    $options += '/target:winexe'
}
& $compiler @options "/out:$exe" $source $relay $menu (Join-Path $root "Arcade.cs")
if ($LASTEXITCODE -ne 0) { throw 'Launcher compilation failed' }
if ($Preview) {
    # RENDER_ONLY has no application window and compiles out the game start path.
    & $exe
    if ($LASTEXITCODE -ne 0) { throw 'Offline preview check failed' }
}
Write-Output $exe