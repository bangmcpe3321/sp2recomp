using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using Sp2Recomp.Launcher;

// Offline fixtures only: never starts sp2-v552.exe or reads installed game assets.
public static class PortableControlsTests {
    static int checks;
    static void Check(bool value,string message) { checks++;if(!value)throw new Exception(message); }
    static void Reject(Action action,string message) {
        bool rejected=false;try{action();}catch(IOException){rejected=true;}
        Check(rejected,message);
    }
    static string Env(Settings settings,string action) {
        settings.GameDirectory=AppDomain.CurrentDomain.BaseDirectory;
        settings.Executable="capture-input-environment.exe";
        return Game.StartInfo(settings).EnvironmentVariables["NX_BIND_"+action];
    }
    public static int Main(string[] args) {
        try {
            if(args[0]=="--initialize") {PortableControls.Initialize(args[1]);return 0;}
            if(args[0]=="--probe") {
                var settings=new Settings{GameDirectory=AppDomain.CurrentDomain.BaseDirectory,Executable="capture-input-environment.exe"};
                PortableControls.Apply(args[1],settings);
                foreach(var action in InputOptions.All)Console.WriteLine("NX_BIND_"+action.Action+"="+Env(settings,action.Action));
                return 0;
            }
            string root=Path.GetFullPath(args[0]);Directory.CreateDirectory(root);
            var defaults=new Settings();
            foreach(var action in InputOptions.All)Check(PortableControls.Codes(PortableControls.Display(action.Defaults))==action.Defaults,"Default roundtrip: "+action.Action);
            Check(PortableControls.Codes("G|Mouse Middle|Up|Ctrl")=="71,4,38,17","Keyboard/mouse translation");
            Check(PortableControls.Codes("0|Numpad 0|Semicolon|F2")=="48,96,186,113","Digits/numpad/OEM/function translation");
            Check(PortableControls.Codes("g|G|Enter|Return")=="71,13","Aliases should deduplicate");
            Check(PortableControls.Codes("")=="0","Clear must unbind");
            Check(PortableControls.Codes("F1")=="112","F1 should be available as an ordinary game binding");
            foreach(string invalid in new[]{"F3","F11","Wheel Up","not-a-key","A||B","A|B|C|D|E"})Reject(()=>PortableControls.Codes(invalid),"Invalid binding accepted: "+invalid);
            string data=Path.Combine(root,"first");Directory.CreateDirectory(Path.Combine(data,"cache"));
            string second=Path.Combine(root,"second");Directory.CreateDirectory(second);
            var legacy=new Settings{FixedResolution=false,Ultrawide=true,MemoryGB=13};
            InputOptions.Assign(legacy,"B","71");InputOptions.Assign(legacy,"ZR","4");
            string xml=Path.Combine(data,"launcher","settings.xml");Storage.Write(xml,legacy);byte[] saved=File.ReadAllBytes(xml);
            var loaded=new Settings();PortableControls.Apply(data,loaded);
            Check(Env(loaded,"B")=="71"&&Env(loaded,"ZR")=="4","Portable XML bindings were discarded");
            PortableControls.Initialize(data);
            string controls=PortableControls.FilePath(data);string seeded=File.ReadAllText(controls);
            Check(seeded.Contains("\"B\":\"G\"")&&seeded.Contains("Mouse Middle"),"Migration must use readable keys");
            Check(saved.SequenceEqual(File.ReadAllBytes(xml)),"Migration changed original XML");
            PortableControls.Initialize(data);Check(File.ReadAllText(controls)==seeded,"Initialize overwrote controls");
            File.WriteAllText(controls,"{\"B\":\"H|Space\",\"ZR\":\"Mouse 5\",\"X\":\"\",\"DPAD_UP\":\"Numpad 0\"}");
            string custom=File.ReadAllText(controls);
            loaded=new Settings();PortableControls.Apply(data,loaded);
            Check(Env(loaded,"B")=="72,32"&&Env(loaded,"ZR")=="6","Saved JSON bindings were discarded");
            Check(Env(loaded,"X")=="0"&&Env(loaded,"DPAD_UP")=="96","Clear or numpad binding discarded");
            Check(Env(loaded,"LEFT")=="65,37","Missing JSON action must use UI default");
            Check(File.ReadAllText(controls)==custom,"Reading rewrote player settings");
            var other=new Settings();PortableControls.Apply(second,other);Check(Env(other,"B")=="32","Bindings leaked between data roots");
            Storage.Write(Path.Combine(data,"ready.xml"),new SetupState{Version=1,Content="content-0123456789abcdef0123456789abcdef"});
            Directory.CreateDirectory(Path.Combine(data,"game","content-0123456789abcdef0123456789abcdef"));
            string previous=Environment.GetEnvironmentVariable("NX_BIND_B");Environment.SetEnvironmentVariable("NX_BIND_B","99");
            ProcessStartInfo start;
            try{start=RecompLauncher.StartInfo(new Dictionary<string,string>(),data);}
            finally{Environment.SetEnvironmentVariable("NX_BIND_B",previous);}
            Check(start.EnvironmentVariables["NX_BIND_B"]=="72,32"&&start.EnvironmentVariables["NX_BIND_ZR"]=="6","Real portable launch path reset saved bindings");
            Check(start.EnvironmentVariables["NX_DISABLE_DYNAMIC_RESOLUTION"]=="1"&&start.EnvironmentVariables["NX_SP2_ULTRAWIDE"]=="0","Legacy display options changed portable defaults");
            Check(start.EnvironmentVariables["NX_MEM_LIMIT_GB"]=="10","RAM guard changed");
            Check(start.EnvironmentVariables["RECOMPLAUNCHER_DATA"]==data,"Portable data root changed");
            Check(start.EnvironmentVariables["NX_STREAM_UPLOAD_COPY"]=="1"&&start.EnvironmentVariables["NX_STREAM_UPLOAD_MIN_KB"]=="64","Measured streaming-copy defaults missing");
            foreach(string key in new[]{"NX_BUFFER_RANGE_FASTPATH","NX_UPLOAD_LOOKUP_FASTPATH","NX_UPLOAD_INVALIDATION_BOUNDS","NX_CPU_UPLOAD_REVALIDATION","NX_KEPT_STORAGE_PAGES","NX_RETIRE_SLICES","NX_RETIRE_SIZE_PRIORITY","NX_UNIFORM_CACHE_LIFETIME","NX_COMPACT_UNIFORMS","NX_COMMAND_SNAPSHOT_CACHE","NX_PREPARED_UPLOAD_LIFETIME","NX_HOST_AES","NX_MODULE_VARIANTS","NX_STAGING_REUSE","NX_IMAGE_CAPS_CACHE","NX_IMAGE_ALLOCATION_REUSE"})Check(start.EnvironmentVariables[key]=="1","Candidate setting missing: "+key);
            foreach(string key in new[]{"NX_HISTORY_POSITION_CACHE","NX_GPU_DRIVEN_SHARED","NX_GPU_GENERATED_DRAWS","NX_ASYNC_GPU","NX_PIPELINED","NX_UPLOAD_POSITION_HINT","NX_PARALLEL_UPLOAD_PREP","NX_UNIFORM_HINT_ALTERNATES","NX_COMPACT_STORAGE_READS"})Check(start.EnvironmentVariables[key]=="0","Disabled experiment enabled: "+key);
            Check(!start.EnvironmentVariables.ContainsKey("NX_UPLOAD_WORKLOAD_CSV"),"Upload capture enabled by default");
            var ordinary=RecompLauncher.StartInfo(new Dictionary<string,string>{{"stream-uploads","0"}},data);
            Check(ordinary.EnvironmentVariables["NX_STREAM_UPLOAD_COPY"]=="0"&&ordinary.EnvironmentVariables["NX_STREAM_UPLOAD_MIN_KB"]=="64","Streaming-copy override ignored");
            Reject(()=>RecompLauncher.StartInfo(new Dictionary<string,string>{{"stream-uploads","yes"}},data),"Invalid streaming-copy override accepted");
            var invalidate=RecompLauncher.StartInfo(new Dictionary<string,string>{{"revalidate-uploads","0"}},data);
            Check(invalidate.EnvironmentVariables["NX_CPU_UPLOAD_REVALIDATION"]=="0"&&invalidate.EnvironmentVariables["NX_STREAM_UPLOAD_COPY"]=="1","Revalidation override affected streaming");
            Reject(()=>RecompLauncher.StartInfo(new Dictionary<string,string>{{"revalidate-uploads","yes"}},data),"Invalid revalidation override accepted");
            var originalScan=RecompLauncher.StartInfo(new Dictionary<string,string>{{"kept-storage-pages","0"}},data);
            Check(originalScan.EnvironmentVariables["NX_KEPT_STORAGE_PAGES"]=="0"&&originalScan.EnvironmentVariables["NX_CPU_UPLOAD_REVALIDATION"]=="1","Pool filter override affected upload revalidation");
            Reject(()=>RecompLauncher.StartInfo(new Dictionary<string,string>{{"kept-storage-pages","yes"}},data),"Invalid pool filter override accepted");
            Check(start.EnvironmentVariables["NX_TRANSITION_TIMING"]=="0","Diagnostic transition timing enabled in Play");
            var originalRetire=RecompLauncher.StartInfo(new Dictionary<string,string>{{"image-retirement","0"}},data);
            Check(originalRetire.EnvironmentVariables["NX_RETIRE_SLICES"]=="0"&&originalRetire.EnvironmentVariables["NX_RETIRE_SIZE_PRIORITY"]=="0"&&originalRetire.EnvironmentVariables["NX_KEPT_STORAGE_PAGES"]=="1","Image cleanup override affected command cleanup");
            Reject(()=>RecompLauncher.StartInfo(new Dictionary<string,string>{{"image-retirement","yes"}},data),"Invalid image cleanup override accepted");
            Check(start.EnvironmentVariables["NX_RETIRE_DETAIL"]=="0","Image cleanup diagnostics enabled in Play");
            string captured=Path.Combine(root,"captured-environment.txt");
            // Replace only the fixture's process filename: no game executable is present here.
            start.FileName=Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"capture-input-environment.exe");
            start.Arguments=Game.Quote(captured);
            using(var process=Process.Start(start)) {
                if(!process.WaitForExit(10000)){process.Kill();throw new Exception("Environment fixture timed out");}
                Check(process.ExitCode==0,"Environment fixture failed");
            }
            string actual=File.ReadAllText(captured);
            Check(actual.Contains("NX_BIND_B=72,32")&&actual.Contains("NX_BIND_ZR=6")&&actual.Contains("NX_BIND_X=0"),"Actual child environment lost bindings");
            Check(actual.Contains("NX_STREAM_UPLOAD_COPY=1")&&actual.Contains("NX_STREAM_UPLOAD_MIN_KB=64"),"Actual child lost streaming-copy defaults");
            Check(actual.Contains("NX_UPLOAD_INVALIDATION_BOUNDS=1"),"Actual child lost measured invalidation bounds");
            Check(actual.Contains("NX_KEPT_STORAGE_PAGES=1"),"Actual child lost retained list filter");
            Check(actual.Contains("NX_RETIRE_SLICES=1")&&actual.Contains("NX_RETIRE_SIZE_PRIORITY=1"),"Actual child lost image cleanup settings");
            Check(actual.Contains("NX_CPU_UPLOAD_REVALIDATION=1"),"Actual child lost CPU upload revalidation");
            foreach(string bad in new[]{"not json","null","[]","{\"B\":\"F3\"}","{\"B\":\"Wheel Down\"}","{\"B\":{}}"}) {
                File.WriteAllText(controls,bad);
                Reject(()=>RecompLauncher.StartInfo(new Dictionary<string,string>(),data),"Bad config was accepted: "+bad);
                Check(File.ReadAllText(controls)==bad,"Invalid player config was overwritten");
            }
            File.WriteAllText(controls,new string(' ',65537));Reject(()=>PortableControls.Apply(data,new Settings()),"Oversized config accepted");
            File.WriteAllText(controls,custom);
            Console.WriteLine("PASS: "+checks+" portable input checks; only the environment fixture was started.");
            return 0;
        }catch(Exception e){Console.Error.WriteLine(e);return 1;}
    }
}
