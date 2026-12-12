using System;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Threading;
using Sp2Recomp.Launcher;
public static class ShaderPackFixture {
    static int checks;
    static void Check(bool ok){++checks;if(!ok)throw new Exception("Pack check "+checks+" failed");}
    static string Identity(string file){using(var sha=SHA256.Create())return BitConverter.ToString(sha.ComputeHash(File.ReadAllBytes(file))).Replace("-","").ToLowerInvariant();}
    public static int Main(string[] args) {
        string cache=Path.GetFullPath(args[0]);Directory.CreateDirectory(cache);
        byte[] words={3,2,35,7,0,0,1,0,0,0,0,0,1,0,0,0,0,0,0,0};
        string first="0000000000000001",second="fedcba9876543210";
        File.WriteAllBytes(Path.Combine(cache,first+".spv"),words);
        File.WriteAllText(Path.Combine(cache,"results.tsv"),"hash\tstatus\tspv_bytes\tresources\n"+first+"\tok\t00020\tflat-resource\n");
        string runtime=Path.Combine(cache,"runtime",second);Directory.CreateDirectory(runtime);
        File.WriteAllBytes(Path.Combine(runtime,second+".spv"),words);
        File.WriteAllText(Path.Combine(runtime,"results.tsv"),"hash\tstatus\tspv_bytes\tresources\n"+second+"\tok\t20\t\n");
        // Duplicate runtime hash must retain the legacy flat binary/metadata precedence.
        string duplicate=Path.Combine(cache,"runtime",first);Directory.CreateDirectory(duplicate);
        File.WriteAllBytes(Path.Combine(duplicate,first+".spv"),words);
        File.WriteAllText(Path.Combine(duplicate,"results.tsv"),"hash\tstatus\tspv_bytes\tresources\n"+first+"\tok\t20\twrong-precedence\n");
        Preparation.RecordCache(cache,"fixture","fixture");Preparation.RecordQuick(cache,"fixture",CancellationToken.None,"compiler");
        string identity=Identity(Path.Combine(cache,"launcher-quick-v1.xml"));
        string pack=ShaderCachePack.Build(cache,identity,CancellationToken.None);var original=File.ReadAllBytes(pack);
        Check(ShaderCachePack.Current(cache,identity));Check(!ShaderCachePack.Current(cache,"stale"));Check(BitConverter.ToUInt32(original,12)==2);
        var cancel=new CancellationTokenSource();cancel.Cancel();try{ShaderCachePack.Build(cache,identity,cancel.Token);Check(false);}catch(OperationCanceledException){Check(true);}
        Check(File.ReadAllBytes(pack).SequenceEqual(original));
        // Cancellation after writing payload must not publish or leave a temporary.
        cancel=new CancellationTokenSource();try{ShaderCachePack.Build(cache,identity,cancel.Token,(d,t)=>cancel.Cancel());Check(false);}catch(OperationCanceledException){Check(true);}
        Check(File.ReadAllBytes(pack).SequenceEqual(original));Check(!Directory.EnumerateFiles(cache,"*.tmp").Any());
        // Source changed after completion: no invalid replacement may be published.
        File.AppendAllText(Path.Combine(cache,first+".spv"),"changed");
        try{ShaderCachePack.Build(cache,identity,CancellationToken.None);Check(false);}catch(IOException){Check(true);}
        Check(File.ReadAllBytes(pack).SequenceEqual(original));Check(!Directory.EnumerateFiles(cache,"*.tmp").Any());
        File.WriteAllBytes(Path.Combine(cache,first+".spv"),words);
        Console.WriteLine("PASS "+checks+" builder checks; fixture "+pack);return 0;
    }
}
