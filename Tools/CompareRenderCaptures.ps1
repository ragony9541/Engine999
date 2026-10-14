param([string]$Directory = 'out/build/gallery-optimized')
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @'
public static class Engine999CaptureComparison {
    public static double[] Compare(string a, string b) {
        byte[] x=System.IO.File.ReadAllBytes(a), y=System.IO.File.ReadAllBytes(b);
        if(x.Length!=y.Length || System.BitConverter.ToInt32(x,18)!=System.BitConverter.ToInt32(y,18)
           || System.BitConverter.ToInt32(x,22)!=System.BitConverter.ToInt32(y,22)
           || System.BitConverter.ToInt16(x,28)!=32 || System.BitConverter.ToInt16(y,28)!=32)
            throw new System.Exception("Capture formats/dimensions differ.");
        int offset=System.BitConverter.ToInt32(x,10);
        if(offset!=System.BitConverter.ToInt32(y,10)) throw new System.Exception("Capture offsets differ.");
        long sum=0, changed=0, count=0; int maximum=0;
        for(int i=offset;i<x.Length;i++) {
            if((i-offset)%4==3) continue;
            int d=System.Math.Abs(x[i]-y[i]); sum+=d; count++;
            if(d>0) changed++; if(d>maximum) maximum=d;
        }
        return new double[] {(double)sum/count, maximum, (double)changed/count};
    }
}
'@
$root = (Resolve-Path -LiteralPath $Directory).Path
$results = foreach ($width in 1920,2560,3840) {
    $difference = [Engine999CaptureComparison]::Compare(
        (Join-Path $root "$width-static_async.bmp"),
        (Join-Path $root "$width-original_ssao.bmp"))
    if ($difference[1] -gt 1 -or $difference[0] -gt 0.0001) {
        throw "SSAO capture regression at width $width : $difference"
    }
    [pscustomobject]@{width=$width; mean_channel_error_8bit=$difference[0]; max_channel_error_8bit=$difference[1]; changed_channel_ratio=$difference[2]}
}
$results | Export-Csv -LiteralPath (Join-Path $root 'quality.csv') -NoTypeInformation
$results | Format-Table -AutoSize
