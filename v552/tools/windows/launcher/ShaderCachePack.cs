using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.Serialization;
using System.Security.Cryptography;
using System.Text;
using System.Threading;

namespace Sp2Recomp.Launcher {
    [DataContract] public sealed class ShaderPackReceipt {
        [DataMember] public int Version;
        [DataMember] public string Preparation;
        [DataMember] public long Bytes,Ticks;
    }
    // A local, derived storage cache. No whole-pack heap allocation or shader translation.
    public static class ShaderCachePack {
        const ulong Basis=14695981039346656037UL,Prime=1099511628211UL;
        static readonly UTF8Encoding Utf8=new UTF8Encoding(false,true);
        static ulong Digest(byte[] bytes,int length,ulong hash=Basis) {
            unchecked {for(int i=0;i<length;++i){hash^=bytes[i];hash*=Prime;}}return hash;
        }
        static string Fingerprint(string file) {
            using(var hash=SHA256.Create())using(var input=File.OpenRead(file))
                return BitConverter.ToString(hash.ComputeHash(input)).Replace("-","").ToLowerInvariant();
        }
        static void Stamp(string path,long bytes,long ticks) {
            Development.Plain(path);var info=new FileInfo(path);
            if(info.Length!=bytes||info.LastWriteTimeUtc.Ticks!=ticks)throw new IOException("Shader cache changed. Run Verify / Repair shaders.");
        }
        static Dictionary<string,string> Resources(string path,CancellationToken token) {
            var result=new Dictionary<string,string>(StringComparer.Ordinal);
            using(var reader=new StreamReader(path,Utf8,true)) {
                string line=reader.ReadLine();if(line==null)throw new IOException("Missing shader metadata.");
                var columns=line.Split('\t');int h=Array.IndexOf(columns,"hash"),s=Array.IndexOf(columns,"status"),b=Array.IndexOf(columns,"spv_bytes"),r=Array.IndexOf(columns,"resources");
                if(h<0||s<0||b<0||r<0)throw new IOException("Invalid shader metadata columns.");
                while((line=reader.ReadLine())!=null) {
                    token.ThrowIfCancellationRequested();var row=line.Split('\t');
                    if(row.Length!=columns.Length||(row[s]!="ok"&&row[s]!="ok-retry"))continue;
                    long size;if(!long.TryParse(row[b],NumberStyles.None,CultureInfo.InvariantCulture,out size)||size<20||size>(64L<<20)||size%4!=0)continue;
                    if(result.Count>=100000)throw new IOException("Shader metadata has too many records.");
                    string key=row[h]+":"+size.ToString(CultureInfo.InvariantCulture);if(result.ContainsKey(key))throw new IOException("Duplicate shader metadata.");
                    result.Add(key,row[r]);
                }
            }return result;
        }
        public static bool Current(string cache,string identity) {
            try {
                string pack=Path.Combine(cache,"prepared-v1.pack"),receipt=pack+".xml";
                Development.Plain(receipt);if(new FileInfo(receipt).Length>65536)return false;
                var marker=Storage.Read<ShaderPackReceipt>(receipt);Development.Plain(pack);var info=new FileInfo(pack);
                if(marker==null||marker.Version!=1||marker.Preparation!=identity||marker.Bytes!=info.Length||marker.Ticks!=info.LastWriteTimeUtc.Ticks||info.Length<96||info.Length>(8L<<30))return false;
                using(var stream=File.OpenRead(pack))using(var reader=new BinaryReader(stream)) {
                    if(Encoding.ASCII.GetString(reader.ReadBytes(8))!="SP2PACK1"||reader.ReadUInt32()!=1)return false;
                    uint count=reader.ReadUInt32();return count>0&&count<=100000&&reader.ReadUInt64()==64UL+count*32UL&&reader.ReadUInt64()==(ulong)info.Length;
                }
            }catch(Exception){return false;}
        }
        public static string Build(string cache,string identity,CancellationToken token,Action<long,long> progress=null) {
            token.ThrowIfCancellationRequested();Development.Plain(cache);
            var index=Preparation.Index(cache,token);if(index==null)throw new IOException("No completed shader cache to consolidate.");
            // Match the renderer's legacy flat-file precedence if both forms exist.
            var stages=index.Stages.GroupBy(e=>Path.GetFileNameWithoutExtension(e.Spv),StringComparer.Ordinal)
                .Select(g=>g.OrderBy(e=>e.Spv.Length).First()).OrderBy(e=>ulong.Parse(Path.GetFileNameWithoutExtension(e.Spv),NumberStyles.HexNumber,CultureInfo.InvariantCulture)).ToArray();
            string pack=Path.Combine(cache,"prepared-v1.pack"),temp=pack+"."+Guid.NewGuid().ToString("N")+".tmp";
            if(File.Exists(pack))Development.Plain(pack);
            try {
                using(var output=new FileStream(temp,FileMode.CreateNew,FileAccess.ReadWrite,FileShare.None,65536,FileOptions.SequentialScan))using(var writer=new BinaryWriter(output,Utf8,true)) {
                    long payload=64L+32L*stages.Length;output.SetLength(payload);output.Position=payload;
                    var records=new byte[stages.Length*32];var buffer=new byte[65536];
                    string metadataPath=null;Dictionary<string,string> metadata=null;
                    for(int i=0;i<stages.Length;++i) {
                        token.ThrowIfCancellationRequested();var entry=stages[i];string hash=Path.GetFileNameWithoutExtension(entry.Spv);
                        string spv=Path.Combine(cache,entry.Spv.Replace('/',Path.DirectorySeparatorChar)),meta=Path.Combine(cache,entry.Metadata.Replace('/',Path.DirectorySeparatorChar));
                        Stamp(spv,entry.SpvBytes,entry.SpvTicks);Stamp(meta,entry.MetadataBytes,entry.MetadataTicks);
                        if(metadataPath!=meta){metadata=Resources(meta,token);metadataPath=meta;}
                        string resources;if(!metadata.TryGetValue(hash+":"+entry.SpvBytes.ToString(CultureInfo.InvariantCulture),out resources))throw new IOException("Shader metadata does not match its binary.");
                        var text=Utf8.GetBytes(resources);if(text.Length>(32<<20)||output.Position+entry.SpvBytes+text.Length>(8L<<30))throw new IOException("Shader pack exceeds its size limit.");
                        long offset=output.Position;ulong checksum=Basis;
                        using(var input=new FileStream(spv,FileMode.Open,FileAccess.Read,FileShare.Read,65536,FileOptions.SequentialScan)) {
                            int n;long copied=0;while((n=input.Read(buffer,0,buffer.Length))!=0) {
                                token.ThrowIfCancellationRequested();if(copied==0&&(n<4||BitConverter.ToUInt32(buffer,0)!=0x07230203))throw new IOException("Invalid SPIR-V header.");
                                copied+=n;if(copied>entry.SpvBytes)throw new IOException("Shader binary changed during consolidation.");
                                checksum=Digest(buffer,n,checksum);writer.Write(buffer,0,n);
                            }if(copied!=entry.SpvBytes)throw new IOException("Truncated shader binary.");
                        }
                        checksum=Digest(text,text.Length,checksum);writer.Write(text);Stamp(spv,entry.SpvBytes,entry.SpvTicks);Stamp(meta,entry.MetadataBytes,entry.MetadataTicks);
                        using(var memory=new MemoryStream(records,i*32,32,true))using(var record=new BinaryWriter(memory)) {
                            record.Write(ulong.Parse(hash,NumberStyles.HexNumber,CultureInfo.InvariantCulture));record.Write((ulong)offset);record.Write((uint)entry.SpvBytes);record.Write((uint)text.Length);record.Write(checksum);
                        }
                        if(progress!=null&&(i%64==0||i+1==stages.Length))progress(i+1,stages.Length);
                    }
                    long size=output.Position;output.Position=0;writer.Write(Encoding.ASCII.GetBytes("SP2PACK1"));writer.Write(1U);writer.Write((uint)stages.Length);writer.Write((ulong)payload);writer.Write((ulong)size);writer.Write(Digest(records,records.Length));writer.Write(new byte[24]);writer.Write(records);writer.Flush();output.Flush(true);
                }
                token.ThrowIfCancellationRequested();
                if(Fingerprint(Path.Combine(cache,"launcher-quick-v1.xml"))!=identity)throw new IOException("Shader preparation changed during consolidation.");
                if(File.Exists(pack))File.Replace(temp,pack,null);else File.Move(temp,pack);
                var info=new FileInfo(pack);Storage.Write(pack+".xml",new ShaderPackReceipt{Version=1,Preparation=identity,Bytes=info.Length,Ticks=info.LastWriteTimeUtc.Ticks});
                return pack;
            }finally{if(File.Exists(temp))File.Delete(temp);}
        }
        public static bool Ensure(ProcessStartInfo start,LaunchProgress launch) {
            start.EnvironmentVariables.Remove("NX_SHADER_PACK_PATH");
            try {
                string cache=Path.Combine(start.EnvironmentVariables["RECOMPLAUNCHER_DATA"],"cache","spirv"),quick=Path.Combine(cache,"launcher-quick-v1.xml");
                Development.Plain(quick);if(new FileInfo(quick).Length>65536)return false;
                var marker=Storage.Read<QuickPreparationReceipt>(quick);
                if(marker==null||!Preparation.QuickCurrent(cache,marker.Source,launch.Token,marker.Compiler))return false;
                string identity=Fingerprint(quick),pack=Path.Combine(cache,"prepared-v1.pack");
                if(!Current(cache,identity)) {
                    Console.WriteLine("Consolidating prepared shaders once for indexed loading...");
                    launch.Update("Consolidating shader cache","Combining prepared shaders for faster HDD loading. This runs once per prepared cache.");
                    pack=Build(cache,identity,launch.Token,(done,total)=>launch.Update("Consolidating shader cache","Combining prepared shaders; no shader recompilation.",done,total));
                }
                launch.Token.ThrowIfCancellationRequested();start.EnvironmentVariables["NX_SHADER_PACK_PATH"]=pack;
                Console.WriteLine("Indexed shader cache ready (memory-mapped on demand).");return true;
            }catch(OperationCanceledException){throw;}
            catch(Exception e){Console.WriteLine("Indexed shader cache unavailable; using individual validated shaders: "+e.Message);return false;}
        }
    }
}
