using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.Serialization;
using System.Runtime.Serialization.Json;
using System.Text;

namespace Sp2Recomp.Launcher {
    [DataContract] public sealed class SetupState {
        [DataMember] public int Version;
        [DataMember] public string Content,Source,Manifest,Extras;
    }
    public static class RecompLauncher {
        const int SetupVersion=1;
        static readonly string Install=Path.GetDirectoryName(Program.Self);
        static readonly HashSet<string> Flags=new HashSet<string>(new[]{"discord-presence","discord-client-id","lan-peer","game","update","dlc1","dlc2","prod-keys","title-keys","data","hactool","fullscreen","fps-overlay","switch-pro","mouse-gyro","prompts","fixed-resolution","ultrawide","language","memory-profile","free-ram-floor","memory-report","fsr","render-resolution","render-mode","frame-gen","display","multicore","temporal-audit","graphics-preset","renderer-profile","descriptor-memo","skip-tutorial","stream-uploads","revalidate-uploads","kept-storage-pages","image-retirement"});
        static Dictionary<string,string> Parse(string[] args) {
            var result=new Dictionary<string,string>(StringComparer.Ordinal);
            for(int i=1;i<args.Length;i++) {
                string text=args[i];if(!text.StartsWith("--"))throw new IOException("Expected a named option.");
                int equal=text.IndexOf('=');string key=equal<0?text.Substring(2):text.Substring(2,equal-2);
                if(!Flags.Contains(key)||result.ContainsKey(key))throw new IOException("Unknown or repeated option: --"+key);
                string value=equal<0?(++i<args.Length?args[i]:null):text.Substring(equal+1);
                if(string.IsNullOrWhiteSpace(value)||value.StartsWith("--"))throw new IOException("Missing value for --"+key);
                result.Add(key,value);
                if(key=="lan-peer") {
                    System.Net.IPAddress address;
                    if(!System.Net.IPAddress.TryParse(value,out address)||address.AddressFamily!=System.Net.Sockets.AddressFamily.InterNetwork||address.ToString()!=value)
                        throw new IOException("Use a dotted IPv4 address for --lan-peer.");
                    byte[] ip=address.GetAddressBytes();
                    if(!(ip[0]==10||(ip[0]==172&&ip[1]>=16&&ip[1]<=31)||(ip[0]==192&&ip[1]==168)||ip[0]==26||(ip[0]==100&&ip[1]>=64&&ip[1]<=127)||value=="127.0.0.1"))
                        throw new IOException("LAN tests require a private, Radmin VPN, or Tailscale IPv4 peer.");
                }
            }
            return result;
        }
        static string Get(Dictionary<string,string> o,string name){string value;return o.TryGetValue(name,out value)?value:null;}
        static string Data(Dictionary<string,string> o) {
            string path=Get(o,"data")??Environment.GetEnvironmentVariable("RECOMPLAUNCHER_DATA");
            if(string.IsNullOrWhiteSpace(path))throw new IOException("Pass --data=<folder> or set RECOMPLAUNCHER_DATA.");
            path=Path.GetFullPath(path);Directory.CreateDirectory(path);Development.Plain(path);
            if(path.TrimEnd('\\').Equals(Install.TrimEnd('\\'),StringComparison.OrdinalIgnoreCase))throw new IOException("Choose a separate data folder, such as recompdata.");return path;
        }
        static void Progress(double amount,string text){Console.WriteLine("progress "+amount.ToString("0.###",CultureInfo.InvariantCulture)+" "+text);Console.Out.Flush();}
        static string Signature(string path) {
            path=Path.GetFullPath(path);Development.Plain(path);
            if(File.Exists(path)){var f=new FileInfo(path);return path+"|"+f.Length+"|"+f.LastWriteTimeUtc.Ticks;}
            string main=Path.Combine(path,"exefs","main");var info=new FileInfo(main);if(!info.Exists)throw new IOException("Choose the folder containing exefs/main and romfs.");
            var inventory=new StringBuilder();
            foreach(string file in Development.Files(path).OrderBy(p=>p,StringComparer.Ordinal)) {
                var entry=new FileInfo(file);inventory.Append(file.Substring(path.Length)).Append('|').Append(entry.Length).Append('|').Append(entry.LastWriteTimeUtc.Ticks).Append('\n');
            }
            using(var hash=System.Security.Cryptography.SHA256.Create())return path+"|"+BitConverter.ToString(hash.ComputeHash(Encoding.UTF8.GetBytes(inventory.ToString()))).Replace("-","");
        }
        static string Source(Dictionary<string,string> o) {
            return string.Join("\n",new[]{"game","update","dlc1","dlc2"}.Where(k=>Get(o,k)!=null).Select(k=>k+"="+Signature(Get(o,k))));
        }
        static string Extras(Dictionary<string,string> o) {
            return string.Join("\n",new[]{"dlc1","dlc2"}.Where(k=>Get(o,k)!=null).Select(k=>k+"="+Signature(Get(o,k))));
        }
        static string ManifestPath {get{return Path.Combine(Install,"modules.json");}}
        static ModuleManifest Manifest() {
            using(var stream=File.OpenRead(ManifestPath))return (ModuleManifest)new DataContractJsonSerializer(typeof(ModuleManifest)).ReadObject(stream);
        }
        static SetupState State(string data) {try{return Storage.Read<SetupState>(Path.Combine(data,"ready.xml"));}catch{return null;}}
        public static string Content(string data,SetupState state) {
            if(state==null||state.Version!=SetupVersion||string.IsNullOrEmpty(state.Content)||!System.Text.RegularExpressions.Regex.IsMatch(state.Content,"^content-[0-9a-f]{32}$"))throw new IOException("Set Up is required before playing.");
            string path=Path.Combine(data,"game",state.Content);Development.Plain(path);return path;
        }
        static bool Valid(string data,SetupState state) {
            string reason;return Valid(data,state,out reason);
        }
        static bool Valid(string data,SetupState state,out string reason) {
            reason="";
            try {
                if(state==null)throw new IOException("Prepared setup record is missing or unreadable (ready.xml).");
                string root=Content(data,state);
                if(state.Manifest!=Development.Hash(ManifestPath))throw new IOException("Prepared setup record does not match modules.json.");
                if(!Directory.Exists(Path.Combine(root,"extract","romfs")))throw new IOException("Prepared RomFS folder is missing.");
                var expected=Manifest();
                if(expected==null||expected.Main==null||expected.Sdk==null)throw new IOException("modules.json is missing main/sdk metadata.");
                if(expected.Main.BuildId!=Development.Build)throw new IOException("modules.json is not for the supported USA v5.5.2 build.");
                foreach(var entry in new[]{new{Name="main",Image=expected.Main},new{Name="sdk",Image=expected.Sdk}}) {
                    string path=Path.Combine(root,"analysis",entry.Name+".bin");Development.Plain(path);
                    if(new FileInfo(path).Length!=entry.Image.ImageSize||Development.Hash(path)!=entry.Image.ImageHash)throw new IOException("Prepared "+entry.Name+".bin size or hash does not match modules.json.");
                }
                return true;
            }catch(Exception e){reason=e.Message;return false;}
        }
        static void RequirePrepared(string data) {
            string reason;
            if(!Valid(data,State(data),out reason))throw new IOException("Set Up is required. "+reason+" Choose the USA v5.5.2 game files in RecompLauncher.");
        }
        static void RecordStartupError(string data,string message) {
            if(string.IsNullOrEmpty(data))return;
            try {
                Development.Plain(data);string logs=Path.Combine(data,"logs");Directory.CreateDirectory(logs);Development.Plain(logs);
                string error=Path.Combine(logs,"startup-error.log"),progress=Path.Combine(logs,"launch-progress.log");
                if(File.Exists(error))Development.Plain(error);if(File.Exists(progress))Development.Plain(progress);
                string line=message.Replace('\r',' ').Replace('\n',' ');
                File.WriteAllText(error,DateTime.UtcNow.ToString("O",CultureInfo.InvariantCulture)+"\n"+line+"\n",new UTF8Encoding(false));
                File.AppendAllText(progress,"0\tStartup failed\t0\t0\t"+line+"\n",new UTF8Encoding(false));
            }catch{ /* The original error must still reach the launcher's stderr. */ }
        }
        static void CopyTree(string source,string target) {
            source=Path.GetFullPath(source).TrimEnd('\\');Development.Plain(source);
            foreach(string file in Development.Files(source)) {
                string destination=Path.Combine(target,file.Substring(source.Length+1));Directory.CreateDirectory(Path.GetDirectoryName(destination));File.Copy(file,destination,false);
            }
        }
        static void RemoveWork(string path,string parent) {
            path=Path.GetFullPath(path);parent=Path.GetFullPath(parent).TrimEnd('\\')+"\\";
            if(!path.StartsWith(parent,StringComparison.OrdinalIgnoreCase)||Path.GetFileName(path)!="setup-work")throw new IOException("Invalid setup scratch path.");
            if(Directory.Exists(path)){foreach(string file in Development.Files(path)){}Directory.Delete(path,true);}
        }
        static void NupGame(string path,string target) {
            try {
            using(var nup=new Nup(path)) {
                var program=nup.Titles.Where(t=>(t.Id==HactoolImport.ApplicationId||t.Id==(HactoolImport.ApplicationId|0x800))&&t.Kind<=1&&t.Exefs!=uint.MaxValue).OrderByDescending(t=>t.Version).FirstOrDefault();
                if(program==null)throw new IOException("This NUP does not contain a USA Splatoon 2 program.");
                nup.Extract(program,Path.Combine(target,"extract"),s=>Progress(.35,s));
                foreach(var group in nup.Titles.Where(t=>t.Kind==2&&(t.Id&~0xfffUL)==HactoolImport.ApplicationId+0x1000).GroupBy(t=>t.Id)) {
                    var dlc=group.OrderByDescending(t=>t.Version).First();
                    nup.Extract(dlc,Path.Combine(target,"aoc",(dlc.Id&0xfffUL).ToString(CultureInfo.InvariantCulture)),s=>Progress(.45,s));
                }
            }
            }catch(IOException e){throw new IOException("wrong-input game "+e.Message,e);}
        }
        static string Unpack(HactoolSettings settings,string id,double amount) {
            try{return new HactoolImport(s=>Progress(amount,s)).Execute(settings);}
            catch(IOException e) {
                if(e.Message.Contains("hactool.exe")||e.Message.StartsWith("Not enough free space"))throw;
                if(e.Message.IndexOf("prod.keys",StringComparison.OrdinalIgnoreCase)>=0)id="prod";
                if(e.Message.IndexOf("title",StringComparison.OrdinalIgnoreCase)>=0&&e.Message.IndexOf("key",StringComparison.OrdinalIgnoreCase)>=0)id="title";
                throw new IOException("wrong-input "+id+" "+e.Message,e);
            }
        }
        static void Input(string path,string id) {
            if(path==null||!File.Exists(path)&&!Directory.Exists(path))throw new IOException("wrong-input "+id+" Choose an existing file or extracted folder.");
            Development.Plain(path);
        }
        static void CleanupContent(string data,string keep) {
            string parent=Path.Combine(data,"game");if(!Directory.Exists(parent))return;
            Development.Plain(parent);
            foreach(string directory in Directory.GetDirectories(parent)) {
                string name=Path.GetFileName(directory);
                if(name==keep||!System.Text.RegularExpressions.Regex.IsMatch(name,"^content-[0-9a-f]{32}$"))continue;
                Development.Plain(directory);string marker=Path.Combine(directory,".sp2-import");
                if(!File.Exists(marker)||File.ReadAllText(marker)!=Development.Build)continue;
                foreach(string file in Development.Files(directory)){}Directory.Delete(directory,true);
            }
        }
        public static int Prepare(Dictionary<string,string> options,string data) {
            Directory.CreateDirectory(Path.Combine(data,"cache"));string work=Path.Combine(data,"cache","setup-work");
            using(var gate=new System.Threading.Mutex(false,Game.LockName(data)+".portable")) {
                bool owns;try{owns=gate.WaitOne(0);}catch(System.Threading.AbandonedMutexException){owns=true;}
                if(!owns)throw new IOException("Another setup is already running for this data folder.");
                try {
                    PortableControls.Initialize(data);
                    SeedPipelineRecipes(Install,data);
                    RemoveWork(work,Path.Combine(data,"cache")); // A canceled process tree never gets to run finally.
                    var old=State(data);bool selected=Get(options,"game")!=null;
                    string extras=Extras(options);bool changedExtras=extras.Length>0&&(old==null||extras!=old.Extras);
                    CleanupContent(data,old==null?null:old.Content);
                    if(Valid(data,old)&&(!selected&&!changedExtras||selected&&old.Source==Source(options)&&old.Extras==extras)){Progress(1,"Already built");return 0;}
                    string retained=old==null?null:Content(data,old);
                    if(!selected&&retained==null)throw new IOException("wrong-input game Choose your USA v5.5.2 NUP or extracted folder, or base game and update archives.");
                    foreach(string id in new[]{"game","update","dlc1","dlc2"})if(Get(options,id)!=null)Input(Get(options,id),id);
                    Directory.CreateDirectory(work);string stage=Path.Combine(work,"content");Directory.CreateDirectory(stage);
                    Progress(.05,"Reading your game files");string input=Get(options,"game");
                    if(!selected) {
                        CopyTree(Path.Combine(retained,"extract"),Path.Combine(stage,"extract"));
                        if(Directory.Exists(Path.Combine(retained,"aoc")))CopyTree(Path.Combine(retained,"aoc"),Path.Combine(stage,"aoc"));
                    } else {
                        Input(input,"game");
                        if(Directory.Exists(input)) {
                            if(!File.Exists(Path.Combine(input,"exefs","main"))||!Directory.Exists(Path.Combine(input,"romfs")))throw new IOException("wrong-input game Choose the merged folder containing exefs/main and romfs.");
                            CopyTree(Path.Combine(input,"exefs"),Path.Combine(stage,"extract","exefs"));CopyTree(Path.Combine(input,"romfs"),Path.Combine(stage,"extract","romfs"));
                            if(Directory.Exists(Path.Combine(input,"aoc")))CopyTree(Path.Combine(input,"aoc"),Path.Combine(stage,"aoc"));
                            if(Get(options,"update")!=null)throw new IOException("wrong-input update Use a merged v5.5.2 folder, or select the base archive instead.");
                        } else if(Path.GetExtension(input).Equals(".nup",StringComparison.OrdinalIgnoreCase)) {
                            NupGame(input,stage);
                            if(Get(options,"update")!=null)throw new IOException("wrong-input update The v5.5.2 update must be included in this NUP.");
                        } else {
                            var h=new HactoolSettings{Tool=Get(options,"hactool")??Path.Combine(Install,"tools","hactool.exe"),Keys=Get(options,"prod-keys"),TitleKeys=Get(options,"title-keys"),BaseGame=input,Update=Get(options,"update"),Dlc=new string[0],Output=work};
                            if(h.Keys==null)throw new IOException("wrong-input prod Select your prod.keys file for NSP/XCI.");
                            string exported=Unpack(h,"game",.3);
                            Directory.Move(Path.Combine(exported,"extract"),Path.Combine(stage,"extract"));
                        }
                    }
                        var assigned=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                        foreach(string key in new[]{"dlc1","dlc2"})if(Get(options,key)!=null) {
                            string path=Get(options,key);Input(path,key);
                            var h=new HactoolSettings{Tool=Get(options,"hactool")??Path.Combine(Install,"tools","hactool.exe"),Keys=Get(options,"prod-keys"),TitleKeys=Get(options,"title-keys"),Dlc=new[]{path},Output=work};
                            string exported=Unpack(h,key,.5);
                            foreach(string directory in Directory.GetDirectories(Path.Combine(exported,"aoc"))) {
                                string destination=Path.Combine(stage,"aoc",Path.GetFileName(directory));
                                if(!assigned.Add(Path.GetFileName(directory)))throw new IOException("wrong-input "+key+" The same DLC was selected twice.");
                                if(Directory.Exists(destination)){foreach(string file in Development.Files(destination)){}Directory.Delete(destination,true);}
                                Directory.CreateDirectory(Path.GetDirectoryName(destination));Directory.Move(directory,destination);
                            }
                        }
                    if(!Directory.Exists(Path.Combine(stage,"extract","romfs"))||!Development.Files(Path.Combine(stage,"extract","romfs")).Any())throw new IOException("wrong-input game No RomFS files were extracted.");
                    Progress(.7,"Verifying USA v5.5.2 modules");var expected=Manifest();
                    try {
                        Nso.Image(Path.Combine(stage,"extract","exefs","main"),Path.Combine(stage,"analysis","main.bin"),expected.Main);
                        Nso.Image(Path.Combine(stage,"extract","exefs","sdk"),Path.Combine(stage,"analysis","sdk.bin"),expected.Sdk);
                    }catch(IOException e){throw new IOException("wrong-input "+(Get(options,"update")==null?"game":"update")+" "+e.Message,e);}
                    Directory.CreateDirectory(Path.Combine(data,"game"));string name="content-"+Guid.NewGuid().ToString("N");
                    File.WriteAllText(Path.Combine(stage,".sp2-import"),Development.Build);
                    Directory.Move(stage,Path.Combine(data,"game",name));
                    Storage.Write(Path.Combine(data,"ready.xml"),new SetupState{Version=SetupVersion,Content=name,Source=selected?Source(options):old.Source,Extras=selected||extras.Length>0?extras:old.Extras,Manifest=Development.Hash(ManifestPath)});
                    // Keep exactly the current copy. No saves live in these content generations.
                    CleanupContent(data,name);
                    RemoveWork(work,Path.Combine(data,"cache"));Progress(1,"Ready to play");return 0;
                }finally{gate.ReleaseMutex();}
            }
        }
        static void SyncLanguageOverlay(string appDir,string data,string language) {
            string target=Path.Combine(data,"mods","lang-vi");
            if(language!="vi") {
                if(Directory.Exists(target)){Development.Plain(target);Directory.Delete(target,true);}
                return;
            }
            string src=Path.Combine(appDir,"lang","vi","romfs");
            if(!Directory.Exists(src))src=Path.Combine(appDir,"lang","vi","atmosphere","contents","01003BC0000A0000","romfs");
            if(!Directory.Exists(src))throw new IOException("Vietnamese language pack not found at "+src);
            src=Path.GetFullPath(src).TrimEnd('\\');Development.Plain(src);
            string dstRoot=Path.Combine(target,"romfs");
            Directory.CreateDirectory(dstRoot);Development.Plain(target);Development.Plain(dstRoot);
            foreach(string file in Development.Files(src)) {
                var srcInfo=new FileInfo(file);
                string dst=Path.Combine(dstRoot,file.Substring(src.Length+1));
                Directory.CreateDirectory(Path.GetDirectoryName(dst));
                if(File.Exists(dst)) {
                    Development.Plain(dst);
                    var dstInfo=new FileInfo(dst);
                    if(dstInfo.Length==srcInfo.Length&&dstInfo.LastWriteTimeUtc==srcInfo.LastWriteTimeUtc)continue;
                }
                File.Copy(file,dst,true);
                File.SetLastWriteTimeUtc(dst,srcInfo.LastWriteTimeUtc);
            }
        }
        static string PromptMode(Dictionary<string,string> o) {
            string prompts=Get(o,"prompts")??"switch";
            if(prompts!="switch"&&prompts!="kbm"&&prompts!="xbox"&&prompts!="ps")throw new IOException("Unsupported --prompts: "+prompts);
            return prompts;
        }
        static void SyncPromptOverlay(string appDir,string data,string prompts) {
            string target=Path.Combine(data,"mods","prompts-pc");
            if(prompts=="switch") {
                if(Directory.Exists(target)){Development.Plain(target);Directory.Delete(target,true);}
                return;
            }
            string src=Path.Combine(appDir,"prompts",prompts,"romfs","Font","BmpFont_US.szs");
            if(!File.Exists(src))throw new IOException("Button prompt pack not found at "+src);
            src=Path.GetFullPath(src);Development.Plain(src);
            var srcInfo=new FileInfo(src);
            string dstDir=Path.Combine(target,"romfs","Font");
            Directory.CreateDirectory(dstDir);Development.Plain(target);Development.Plain(dstDir);
            string dst=Path.Combine(dstDir,"BmpFont_US.szs");
            if(File.Exists(dst))Development.Plain(dst);
            File.Copy(src,dst,true);
            File.SetLastWriteTimeUtc(dst,srcInfo.LastWriteTimeUtc);
        }
        static void SeedPipelineRecipes(string appDir,string data) {
            string src=Path.Combine(appDir,"seed","known-pipelines-v1.bin");
            if(!File.Exists(src))return;
            src=Path.GetFullPath(src);Development.Plain(src);
            var srcInfo=new FileInfo(src);
            string cacheDir=Path.Combine(data,"cache");
            string dst=Path.Combine(cacheDir,"known-pipelines-v1.bin");
            if(File.Exists(dst)) {
                Development.Plain(dst);
                if(new FileInfo(dst).Length>=srcInfo.Length)return;
            }
            Directory.CreateDirectory(cacheDir);Development.Plain(cacheDir);
            File.Copy(src,dst,true);
        }
        static bool Toggle(Dictionary<string,string> o,string name,bool fallback) {
            string value=Get(o,name);if(value==null)return fallback;if(value!="0"&&value!="1")throw new IOException("Use 0 or 1 for --"+name);return value=="1";
        }
        static bool OnOffToggle(Dictionary<string,string> o,string name,bool fallback) {
            string value=Get(o,name);if(value==null)return fallback;
            if(value=="on"||value=="1")return true;
            if(value=="off"||value=="0")return false;
            throw new IOException("Use on or off (or 1/0) for --"+name);
        }
        public static ProcessStartInfo StartInfo(Dictionary<string,string> options,string data) {
            string graphics=Get(options,"graphics-preset")??"enhanced";
            string renderMode=Get(options,"render-mode")??"native";
            if(renderMode!="native"&&renderMode!="handheld")throw new IOException("Use native or handheld for --render-mode.");
            string display=Get(options,"display")??(renderMode=="handheld"?"handheld":"docked");
            if(display!="docked"&&display!="handheld")throw new IOException("Use docked or handheld for --display.");
            bool handheld=display=="handheld";
            bool frameGen=OnOffToggle(options,"frame-gen",true);
            bool multicore=OnOffToggle(options,"multicore",true);
            bool mouseGyro=OnOffToggle(options,"mouse-gyro",true);
            if(graphics!="enhanced"&&graphics!="performance")throw new IOException("Use enhanced or performance for --graphics-preset.");
            string recording=Get(options,"renderer-profile")??"timing";
            if(recording!="off"&&recording!="timing"&&recording!="detailed")throw new IOException("Use off, timing or detailed for --renderer-profile.");
            string descriptorMemo=Get(options,"descriptor-memo")??"off";
            if(descriptorMemo!="off"&&descriptorMemo!="validate")throw new IOException("Use off or validate for --descriptor-memo.");
            string render=Get(options,"render-resolution")??"legacy";
            if(render!="legacy"&&render!="720"&&render!="900"&&render!="1080")throw new IOException("Use legacy, 720, 900 or 1080 for --render-resolution.");
            string profile=Get(options,"memory-profile")??"standard";
            if(profile!="standard"&&profile!="low")throw new IOException("Use standard or low for --memory-profile.");
            string floor=Get(options,"free-ram-floor")??"auto";
            if(floor!="auto"&&floor!="0"&&floor!="1"&&floor!="2")throw new IOException("Use auto, 0, 1 or 2 for --free-ram-floor.");
            if(floor=="auto")floor=profile=="low"?"1":"2";
            string language=Get(options,"language")??"en-US";
            if(!new[]{"en-US","fr-CA","es-419","ja","en-GB","fr","de","es","it","nl","ru","vi"}.Contains(language))throw new IOException("Unsupported --language: "+language);
            PromptMode(options);
            var settings=new Settings{GameDirectory=Install,Executable="sp2-v552.exe",SwitchPro=Toggle(options,"switch-pro",true),MouseGyro=mouseGyro,FpsOverlay=Toggle(options,"fps-overlay",true),FixedResolution=Toggle(options,"fixed-resolution",true),Ultrawide=Toggle(options,"ultrawide",false),Fullscreen=Toggle(options,"fullscreen",Environment.GetEnvironmentVariable("RECOMPLAUNCHER_MODE")=="bigpicture")};
            settings.SkipTutorial=Toggle(options,"skip-tutorial",false);
            PortableControls.Apply(data,settings);
            var info=Game.StartInfo(settings);info.WorkingDirectory=Path.Combine(data,"cache");
            info.EnvironmentVariables["NX_SP2_RES_2580"]=graphics=="enhanced"&&!handheld?"1":"0";
            info.EnvironmentVariables["NX_HANDHELD"]=handheld?"1":"0";
            info.EnvironmentVariables["NX_FRAME_GEN"]=frameGen?"1":"0";
            info.EnvironmentVariables["NX_REPLAY_THREAD"]=multicore?"1":"0";
            info.EnvironmentVariables["NX_DEFERRED_SNAPSHOT"]=multicore?"1":"0";
            info.EnvironmentVariables["NX_ASYNC_PRESENT"]=multicore?"1":"0";
            info.EnvironmentVariables["NX_PIPELINED"]="3";
            info.EnvironmentVariables["NX_MOUSE_GYRO"]=mouseGyro?"1":"0";
            info.EnvironmentVariables["NX_SKIP_MENU"]="1";
            info.EnvironmentVariables.Remove("NX_RENDER_RES");
            info.EnvironmentVariables.Remove("NX_TEMPORAL_AUDIT_PATH");
            info.EnvironmentVariables.Remove("NX_DESCRIPTOR_INPUT_MEMO");
            if(descriptorMemo=="validate")info.EnvironmentVariables["NX_DESCRIPTOR_INPUT_MEMO"]="validate";
            if(Toggle(options,"temporal-audit",false))info.EnvironmentVariables["NX_TEMPORAL_AUDIT_PATH"]=Path.Combine(data,"logs","temporal-inputs.csv");
            Console.WriteLine("Render profile: "+(handheld?"handheld 720p":"docked 1080p")+"; frame-gen: "+(frameGen?"on":"off")+"; multicore: "+(multicore?"on":"off")+"; simulation timing unchanged");
            info.EnvironmentVariables["NX_SP2_LOD_MOD"]=graphics=="enhanced"?"1":"0";
            info.EnvironmentVariables["RECOMPLAUNCHER_DATA"]=data;
            info.EnvironmentVariables["NX_LANGUAGE"]=language=="vi"?"en-US":language;
            bool discord=Toggle(options,"discord-presence",false);
            string discordId=Get(options,"discord-client-id")??Environment.GetEnvironmentVariable("NX_DISCORD_CLIENT_ID");
            if(!string.IsNullOrEmpty(discordId)) {
                ulong numericId;
                if(discordId.Length<17||discordId.Length>20||discordId[0]=='0'||discordId.Any(c=>c<'0'||c>'9')||
                   !ulong.TryParse(discordId,NumberStyles.None,CultureInfo.InvariantCulture,out numericId))
                    throw new IOException("Use a numeric Discord application ID, not a token, for --discord-client-id.");
                info.EnvironmentVariables["NX_DISCORD_CLIENT_ID"]=discordId;
            }
            info.EnvironmentVariables["NX_DISCORD_PRESENCE"]=discord?"1":"0";

            info.EnvironmentVariables["NX_PRESENT_ASPECT"]=(settings.Ultrawide??false)?"43:18":"16:9";
            info.EnvironmentVariables["NX_FSR"]=Toggle(options,"fsr",false)?"1":"0";
            info.EnvironmentVariables["NX_PRESENT_PASS"]="1"; // live FSR toggles need the aspect-fit pass already present
            // Accept saved experimental arguments from earlier local builds, but do not
            // shrink only the docked-size getter: other render/UI coordinates stay native.
            info.EnvironmentVariables.Remove("NX_SP2_RENDER_HEIGHT");
            if(render!="legacy")Console.WriteLine("Fixed render resolution is unavailable; using the game's original dimensions to preserve the full picture.");
            info.EnvironmentVariables["NX_DATA_ROOT"]=Content(data,State(data));
            info.EnvironmentVariables["NX_SHADER_COMPILER_ROOT"]=Path.Combine(Install,"tools","shader-compiler");
            info.EnvironmentVariables["NX_LOG"]=Path.Combine(data,"logs","game.log");
            info.EnvironmentVariables["NX_MEM_LIMIT_GB"]="16";
            info.EnvironmentVariables["NX_MIN_FREE_GB"]=floor;
            info.EnvironmentVariables["NX_PIPELINE_RECIPES"]="1";
            info.EnvironmentVariables["NX_ALPHA_TEST"]="1";
            info.EnvironmentVariables["NX_MEMORY_REPORT"]=Toggle(options,"memory-report",false)?"1":"0";
            info.EnvironmentVariables.Remove("NX_DUMP_SHADER_MISSES");
            info.EnvironmentVariables["NX_SYNC_CHUNKS"]="1";
            info.EnvironmentVariables["NX_SUBMIT_CHUNK_DRAWS"]="1200";
            foreach(var pair in new Dictionary<string,string>{{"NX_CPU_REPLAY_PROFILE","0"},{"NX_DYNAMIC_UBO","1"},{"NX_SHARE_PIPELINE_LAYOUTS","1"},{"NX_SHADER_INPUT_KEY","1"},{"NX_IMAGE_BACKING","1"},{"NX_IMAGE_RESIDENT_MB","1536"},{"NX_COMPACT_CMD_LISTS","1"},{"NX_KEEP_LISTS_MB","256"},{"NX_SHADER_MODULE_CAP","4096"},{"NX_PIPE_CAP","8192"},{"NX_RING_CACHED","1"},{"NX_PIPELINED","3"}})info.EnvironmentVariables[pair.Key]=pair.Value;
            // v1.0.7 fast6 tuned renderer defaults. Preserve the player's display/input/memory selections.
            foreach(var pair in new Dictionary<string,string>{{"NX_HOST_AES","1"},{"NX_MODULE_VARIANTS","1"},{"NX_STAGING_REUSE","1"},{"NX_IMAGE_CAPS_CACHE","1"},{"NX_IMAGE_ALLOCATION_REUSE","1"},{"NX_BUFFER_RANGE_FASTPATH","1"},{"NX_UPLOAD_LOOKUP_FASTPATH","1"},{"NX_UPLOAD_INVALIDATION_BOUNDS","1"},{"NX_UNIFORM_CACHE_LIFETIME","1"},{"NX_COMPACT_UNIFORMS","1"},{"NX_COMMAND_SNAPSHOT_CACHE","1"},{"NX_PREPARED_UPLOAD_LIFETIME","1"},{"NX_ASYNC_GPU","0"},{"NX_GPU_DRIVEN_SHARED","0"},{"NX_GPU_GENERATED_DRAWS","0"},{"NX_UNIFORM_HINT_ALTERNATES","0"},{"NX_COMPACT_STORAGE_READS","1"},{"NX_UPLOAD_POSITION_HINT","0"},{"NX_PARALLEL_UPLOAD_PREP","0"},{"NX_UPLOAD_PREP_WORKERS","4"},{"NX_PARALLEL_REPLAY","0"},{"NX_BATCH_UPLOAD_COPY","0"},{"NX_DYNAMIC_PIPELINE_STATE","1"},{"NX_EDS3","1"},{"NX_DYN_VERTEX_INPUT","1"},{"NX_PCORE_PIN","1"},{"NX_REBAR_UPLOAD_RING","1"},{"NX_UUB_NOOP_SKIP","1"},{"NX_WRITE_WATCH","1"},{"NX_STATIC_UPLOAD_CACHE","1"}})info.EnvironmentVariables[pair.Key]=pair.Value;
            info.EnvironmentVariables["NX_HISTORY_POSITION_CACHE"]="1";
            info.EnvironmentVariables["NX_KEPT_STORAGE_PAGES"]=Toggle(options,"kept-storage-pages",true)?"1":"0";
            bool retireImages=Toggle(options,"image-retirement",true);
            info.EnvironmentVariables["NX_RETIRE_SLICES"]=retireImages?"1":"0";
            info.EnvironmentVariables["NX_RETIRE_SIZE_PRIORITY"]=retireImages?"1":"0";
            info.EnvironmentVariables["NX_RETIRE_DETAIL"]="0";
            info.EnvironmentVariables["NX_TRANSITION_TIMING"]="0";
            info.EnvironmentVariables["NX_CPU_UPLOAD_REVALIDATION"]=Toggle(options,"revalidate-uploads",true)?"1":"0";
            info.EnvironmentVariables["NX_STREAM_UPLOAD_COPY"]=Toggle(options,"stream-uploads",true)?"1":"0";
            info.EnvironmentVariables["NX_STREAM_UPLOAD_MIN_KB"]="64";
            if(recording!="off") {
                info.EnvironmentVariables["NX_FRAME_CSV"]=Path.Combine(data,"logs","performance-frames.csv");
                info.EnvironmentVariables["NX_FRAME_SAMPLE_LIMIT"]="16384";
            }
            info.EnvironmentVariables["NX_CPU_REPLAY_PROFILE"]=recording=="detailed"?"1":"0";
            if(profile=="low") {
                info.EnvironmentVariables["NX_IMAGE_RESIDENT_MB"]="768";
                info.EnvironmentVariables["NX_KEEP_LISTS_MB"]="64";
                info.EnvironmentVariables["NX_SHADER_MODULE_CAP"]="128";
                info.EnvironmentVariables["NX_SHADER_WORKERS"]="2";
            }
            info.EnvironmentVariables["SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS"]="0";
            return info;
        }
        public static int Run(string[] args) {
            string errorData=null;
            try {
                // A GUI-subsystem executable has no console code page. Use the
                // launcher's redirected pipes directly instead of SetConsoleOutputCP.
                Console.SetOut(new StreamWriter(Console.OpenStandardOutput(),new UTF8Encoding(false)){AutoFlush=true});
                Console.SetError(new StreamWriter(Console.OpenStandardError(),new UTF8Encoding(false)){AutoFlush=true});
                var options=Parse(args);string data=Data(options);
                errorData=data;
                if(args[0]=="--setup-required")throw new IOException("Complete Easy Setup in RecompLauncher using your USA v5.5.2 game files, then press Play. This package does not open a separate launcher window.");
                if(args[0]!="--prepare"&&args[0]!="--play"&&args[0]!="--integration-check"&&args[0]!="--compile-shaders-only"&&args[0]!="--verify-shaders"&&args[0]!="--pack-shaders-only"&&args[0]!="--print-controls")throw new IOException("Unsupported launch mode. Complete Easy Setup in RecompLauncher, then press Play.");
                if(args[0]=="--prepare")return Prepare(options,data);
                if(args[0]=="--print-controls") {
                    var s=new Settings();
                    PortableControls.Apply(data,s);
                    foreach(var action in InputOptions.All)Console.WriteLine("NX_BIND_"+action.Action+"="+InputOptions.Codes(s,action.Action));
                    return 0;
                }
                if(args[0]=="--integration-check") {
                    RequirePrepared(data);
                    StartInfo(options,data); // retain saved input/settings validation
                    Console.WriteLine("Prepared content verified; data, logs, caches and saves stay under "+data);return 0;
                }
                using(var launch=new LaunchProgress(data,args[0]=="--verify-shaders")) {
                launch.Update("Checking game files","Checking your prepared copy and saved settings...");
                RequirePrepared(data);
                Directory.CreateDirectory(Path.Combine(data,"logs"));Directory.CreateDirectory(Path.Combine(data,"cache"));Directory.CreateDirectory(Path.Combine(data,"saves"));
                var info=StartInfo(options,data);
                launch.Token.ThrowIfCancellationRequested();
                if(args[0]!="--pack-shaders-only")Development.RequireMemory(Development.AvailableMemory(),Get(options,"memory-profile")??"standard",info.EnvironmentVariables["NX_MIN_FREE_GB"]);
                using(var gate=new System.Threading.Mutex(false,Game.LockName(data)+".portable")) {
                bool owns;try{owns=gate.WaitOne(0);}catch(System.Threading.AbandonedMutexException){owns=true;}
                if(!owns)throw new IOException("The game or Set Up is already running for this data folder.");
                try {
                if(args[0]=="--pack-shaders-only")return ShaderCachePack.Ensure(info,launch)?0:1;
                bool verify=args[0]=="--verify-shaders";
                int prepared=PortablePreparation.Ensure(info,ManifestPath,s=>Console.WriteLine(s),launch,args[0]=="--compile-shaders-only"||verify,verify);
                ShaderCachePack.Ensure(info,launch);
                if(args[0]=="--compile-shaders-only"||verify)return prepared;
                launch.Token.ThrowIfCancellationRequested();
                SeedPipelineRecipes(Install,data);
                PipelinePreparation.Ensure(info,launch);
                launch.Token.ThrowIfCancellationRequested();
                launch.Update("Starting the game","Waiting for the game window to open...");
                SyncLanguageOverlay(Install,data,Get(options,"language")??"en-US");
                SyncPromptOverlay(Install,data,PromptMode(options));
                string peer=Get(options,"lan-peer");
                string onlineProvider=(Get(options,"online-provider")??"offline").ToLowerInvariant();
                if(onlineProvider!="offline"&&onlineProvider!="openpak"&&onlineProvider!="rustendo")
                    throw new IOException("Use offline, openpak or rustendo for --online-provider.");
                info.EnvironmentVariables.Remove("NX_ONLINE_PROVIDER");
                info.EnvironmentVariables.Remove("NX_OPENPAK");
                info.EnvironmentVariables.Remove("NX_RUSTENDO");
                if(peer!=null) {
                    info.EnvironmentVariables["NX_LAN_PEER"]=peer;
                } else if(onlineProvider=="openpak") {
                    info.EnvironmentVariables["NX_ONLINE_PROVIDER"]="openpak";
                    info.EnvironmentVariables["NX_OPENPAK"]="1";
                } else if(onlineProvider=="rustendo") {
                    info.EnvironmentVariables["NX_ONLINE_PROVIDER"]="rustendo";
                    info.EnvironmentVariables["NX_RUSTENDO"]="1";
                }
                // Rotate only when starting gameplay, after preparation succeeded.
                // Integration checks and shader-only preparation never touch captures.
                foreach(string captureKey in new[]{"NX_FRAME_CSV","NX_TEMPORAL_AUDIT_PATH"}) {
                string capture=info.EnvironmentVariables[captureKey];
                if(!string.IsNullOrEmpty(capture)&&File.Exists(capture)) {
                    string previous=capture+".prev";
                    if(File.Exists(previous))File.Delete(previous);
                    File.Move(capture,previous);
                }
                }
                Console.WriteLine("Graphics preset: "+(Get(options,"graphics-preset")??"enhanced")+"; renderer recording: "+(Get(options,"renderer-profile")??"timing"));
                using(var process=Process.Start(info)) {
                    process.OutputDataReceived+=delegate(object s,DataReceivedEventArgs e){if(e.Data!=null)Console.WriteLine(e.Data);};
                    process.ErrorDataReceived+=delegate(object s,DataReceivedEventArgs e){if(e.Data!=null)Console.Error.WriteLine(e.Data);};
                    process.BeginOutputReadLine();process.BeginErrorReadLine();bool opened=false;
                    while(!process.WaitForExit(100)) {
                        process.Refresh();
                        if(!opened&&process.MainWindowHandle!=IntPtr.Zero){launch.Ready();opened=true;}
                        if(!opened&&launch.Token.IsCancellationRequested) {
                            bool requested=process.CloseMainWindow();
                            if(!requested||!process.WaitForExit(2000))try{process.Kill();}catch(InvalidOperationException){}
                            process.WaitForExit();launch.Token.ThrowIfCancellationRequested();
                        }
                    }
                    process.WaitForExit();return process.ExitCode;
                }}finally{gate.ReleaseMutex();}
                }
                }
            }catch(System.OperationCanceledException){Console.Error.WriteLine("Launch canceled. The game was not started or was closed during startup.");return 1;}
            catch(Exception e){string message=HactoolImport.Redact(e.Message);RecordStartupError(errorData,message);Console.Error.WriteLine(message);return 1;}
        }
    }
    // RecompLauncher edits human-readable key names. The runtime takes Windows
    // virtual-key numbers, so translate at the same boundary that builds its environment.
    public static class PortableControls {
        public static string FilePath(string data) { return Path.Combine(Path.GetFullPath(data),"controls.json"); }
        static readonly Dictionary<string,int> Names=new Dictionary<string,int>(StringComparer.OrdinalIgnoreCase) {
            {"Mouse Left",1},{"Mouse Right",2},{"Mouse Middle",4},{"Mouse 4",5},{"Mouse 5",6},
            {"Backspace",8},{"Tab",9},{"Return",13},{"Enter",13},{"Shift",16},{"Ctrl",17},{"Control",17},{"Alt",18},
            {"Pause",19},{"Caps Lock",20},{"CapsLock",20},{"Escape",27},{"Space",32},
            {"Page Up",33},{"PageUp",33},{"Page Down",34},{"PageDown",34},{"End",35},{"Home",36},
            {"Left",37},{"Up",38},{"Right",39},{"Down",40},{"PrintScreen",44},{"Insert",45},{"Delete",46},
            {"NumpadMultiply",106},{"NumpadAdd",107},{"NumpadSubtract",109},{"NumpadDecimal",110},{"NumpadDivide",111},
            {"NumLock",144},{"ScrollLock",145},{"Semicolon",186},{"Equal",187},{"Comma",188},{"Minus",189},
            {"Period",190},{"Slash",191},{"Backquote",192},{"BracketLeft",219},{"Backslash",220},
            {"BracketRight",221},{"Quote",222},{"IntlBackslash",226}
        };
        static int Code(string name) {
            int code;
            if(Names.TryGetValue(name,out code))return code;
            if(name.Length==1) {
                char c=char.ToUpperInvariant(name[0]);
                if(c>='A'&&c<='Z'||c>='0'&&c<='9')return c;
            }
            if(name.StartsWith("Numpad ",StringComparison.OrdinalIgnoreCase)&&name.Length==8&&name[7]>='0'&&name[7]<='9')return 96+name[7]-'0';
            int number;
            if(name.StartsWith("F",StringComparison.OrdinalIgnoreCase)&&int.TryParse(name.Substring(1),out number)&&number>=1&&number<=24)return 111+number;
            System.Windows.Forms.Keys key;
            if(Enum.TryParse<System.Windows.Forms.Keys>(name,true,out key)&&!name.All(char.IsDigit))return InputOptions.Normalize((int)key);
            throw new IOException("Unsupported input: "+name+". Use a keyboard key or mouse button; mouse-wheel bindings are not supported.");
        }
        public static string Codes(string value) {
            if(string.IsNullOrWhiteSpace(value))return "0";
            var codes=new List<int>();
            foreach(string token in value.Split('|')) {
                if(string.IsNullOrWhiteSpace(token))throw new IOException("An input binding contains an empty key.");
                int code=Code(token.Trim());
                if(!codes.Contains(code))codes.Add(code);
            }
            string result=string.Join(",",codes.Select(c=>c.ToString(CultureInfo.InvariantCulture)).ToArray());
            if(!InputOptions.Valid(result))throw new IOException("Invalid input binding. Use up to four keys; F3 and F11 are reserved for overlay and fullscreen.");
            return result;
        }
        public static string Display(string codes) {
            if(codes=="0")return "";
            return string.Join("|",codes.Split(',').Select(text=> {
                int code=int.Parse(text,CultureInfo.InvariantCulture);
                if(code>=48&&code<=57||code>=65&&code<=90)return ((char)code).ToString();
                if(code>=96&&code<=105)return "Numpad "+(code-96).ToString(CultureInfo.InvariantCulture);
                if(code>=112&&code<=135)return "F"+(code-111).ToString(CultureInfo.InvariantCulture);
                var named=Names.FirstOrDefault(p=>p.Value==code);
                return named.Key??((System.Windows.Forms.Keys)code).ToString();
            }).ToArray());
        }
        static Settings Legacy(string data) {
            string path=Path.Combine(Path.GetFullPath(data),"launcher","settings.xml");
            if(!File.Exists(path))return new Settings();
            Development.Plain(path);
            return Storage.Read<Settings>(path);
        }
        static DataContractJsonSerializer Serializer() {
            return new DataContractJsonSerializer(typeof(Dictionary<string,string>),new DataContractJsonSerializerSettings {UseSimpleDictionaryFormat=true,MaxItemsInObjectGraph=256});
        }
        public static void Apply(string data,Settings settings) {
            string path=FilePath(data);
            if(!File.Exists(path)) {
                var legacy=Legacy(data);
                foreach(var action in InputOptions.All)InputOptions.Assign(settings,action.Action,InputOptions.Codes(legacy,action.Action));
                return;
            }
            Development.Plain(path);
            if(new FileInfo(path).Length>65536)throw new IOException("controls.json is too large. Restore a valid input configuration.");
            Dictionary<string,string> bindings;
            try {
                using(var stream=File.OpenRead(path))using(var reader=JsonReaderWriterFactory.CreateJsonReader(stream,System.Xml.XmlDictionaryReaderQuotas.Max)) {
                    reader.MoveToContent();
                    if(reader.GetAttribute("type")!="object")throw new IOException("controls.json must contain a JSON object of action names and key strings.");
                    bindings=new Dictionary<string,string>(StringComparer.Ordinal);
                    bool empty=reader.IsEmptyElement;reader.ReadStartElement();
                    if(!empty) {
                        while(reader.MoveToContent()==System.Xml.XmlNodeType.Element) {
                            string key=reader.LocalName;
                            if(reader.GetAttribute("type")!="string"||bindings.ContainsKey(key))throw new IOException("controls.json values must be key strings, with each action listed once.");
                            bindings.Add(key,reader.ReadElementContentAsString());
                        }
                        reader.ReadEndElement();
                    }
                    reader.MoveToContent();
                }
            }
            catch(SerializationException e){throw new IOException("controls.json must contain a JSON object of action names and key strings.",e);}
            catch(System.Xml.XmlException e){throw new IOException("controls.json must contain valid JSON.",e);}
            if(bindings==null)throw new IOException("controls.json must contain a JSON object.");
            foreach(var action in InputOptions.All) {
                string value;
                try { InputOptions.Assign(settings,action.Action,bindings.TryGetValue(action.Action,out value)?Codes(value):action.Defaults); }
                catch(IOException e){throw new IOException(action.Label+": "+e.Message,e);}
            }
        }
        public static void Initialize(string data) {
            string path=FilePath(data);
            if(File.Exists(path))return;
            var legacy=Legacy(data);
            var bindings=InputOptions.All.ToDictionary(a=>a.Action,a=>Display(InputOptions.Codes(legacy,a.Action)));
            Directory.CreateDirectory(Path.GetDirectoryName(path));Development.Plain(Path.GetDirectoryName(path));
            string temp=path+"."+Guid.NewGuid().ToString("N")+".tmp";
            try {
                using(var stream=new FileStream(temp,FileMode.CreateNew,FileAccess.Write))Serializer().WriteObject(stream,bindings);
                File.Move(temp,path);
            }finally{if(File.Exists(temp))File.Delete(temp);}
        }
    }
}
