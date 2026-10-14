$ErrorActionPreference = 'Stop'
# Compare the optimized visible-hemisphere integral with the original
# angle/clamp/trigonometric definition, including grazing-normal boundaries.
$maximum = 0.0
$cases = 0
for ($a = 0; $a -le 100; ++$a) {
    $angle = -[Math]::PI / 2 + [Math]::PI * $a / 100
    $sine = [Math]::Sin($angle)
    $cosine = [Math]::Cos($angle)
    for ($x = 0; $x -le 32; ++$x) {
        for ($y = 0; $y -le 32; ++$y) {
            $cx = -$sine + (1 + $sine) * $x / 32
            $cy = $sine + (1 - $sine) * $y / 32
            $cx = [Math]::Clamp($cx, -1.0, 1.0)
            $cy = [Math]::Clamp($cy, -1.0, 1.0)
            $h0 = $angle + [Math]::Clamp(-[Math]::Acos($cy) - $angle, -[Math]::PI / 2, [Math]::PI / 2)
            $h1 = $angle + [Math]::Clamp([Math]::Acos($cx) - $angle, -[Math]::PI / 2, [Math]::PI / 2)
            $reference = (2 * $cosine + 2 * ($h0 + $h1) * $sine - [Math]::Cos(2 * $h0 - $angle) - [Math]::Cos(2 * $h1 - $angle)) / 4
            $fastH0 = -[Math]::Acos($cy)
            $fastH1 = [Math]::Acos($cx)
            $sumCos2 = 2 * ($cx * $cx + $cy * $cy) - 2
            $sumSin2 = 2 * ($cx * [Math]::Sqrt([Math]::Max(1 - $cx * $cx, 0)) - $cy * [Math]::Sqrt([Math]::Max(1 - $cy * $cy, 0)))
            $actual = (2 * $cosine + 2 * ($fastH0 + $fastH1) * $sine - $sumCos2 * $cosine - $sumSin2 * $sine) / 4
            $maximum = [Math]::Max($maximum, [Math]::Abs($actual - $reference))
            ++$cases
        }
    }
}
if ($maximum -gt 0.00001) { throw "GTAO integral mismatch: $maximum" }
Write-Output "GTAO integral: $cases cases; maximum absolute error $maximum"
