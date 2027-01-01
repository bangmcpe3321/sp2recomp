using System;
using System.Diagnostics;
using System.IO;
namespace Sp2Recomp.Launcher {
    public static class PipelinePreparation {
        public static void Ensure(ProcessStartInfo start,LaunchProgress launch) {
            string data=start.EnvironmentVariables["RECOMPLAUNCHER_DATA"];
            string recipes=Path.Combine(data,"cache","known-pipelines-v1.bin");
            if(!File.Exists(recipes)){
                Console.WriteLine("No recorded graphics pipelines yet. New combinations will be recorded during play.");return;
            }
            var info=new ProcessStartInfo(start.FileName,"--prepare-known-pipelines") {
                UseShellExecute=false,CreateNoWindow=true,RedirectStandardOutput=true,RedirectStandardError=true,
                WorkingDirectory=start.WorkingDirectory
            };
            info.EnvironmentVariables.Clear();
            foreach(string key in start.EnvironmentVariables.Keys)info.EnvironmentVariables[key]=start.EnvironmentVariables[key];
            string cancel=Path.Combine(data,"cache","cancel-pipeline-preparation-"+Guid.NewGuid().ToString("N"));
            info.EnvironmentVariables["NX_LOG"]=Path.Combine(data,"logs","pipeline-preparation.log");
            info.EnvironmentVariables["NX_PIPELINE_PREPARE_UI"]="0";
            info.EnvironmentVariables["NX_PIPELINE_PREPARATION_CANCEL"]=cancel;
            info.EnvironmentVariables.Remove("NX_FRAME_CSV");info.EnvironmentVariables.Remove("NX_TEMPORAL_AUDIT_PATH");
            info.EnvironmentVariables.Remove("NX_LAN_PEER");
            launch.Token.ThrowIfCancellationRequested();
            launch.Update("Preparing graphics pipelines","Checking recorded combinations for your GPU and driver...");
            bool requested=false;int code;
            try {
                using(var process=Process.Start(info)) {
                    process.OutputDataReceived+=delegate(object sender,DataReceivedEventArgs e){if(e.Data!=null&&!Progress(e.Data,launch))Console.WriteLine(e.Data);};
                    process.ErrorDataReceived+=delegate(object sender,DataReceivedEventArgs e){if(e.Data!=null)Console.Error.WriteLine(e.Data);};
                    process.BeginOutputReadLine();process.BeginErrorReadLine();
                    while(!process.WaitForExit(100))if(launch.Token.IsCancellationRequested&&!requested){
                        // The native process checks between builds. Let the current driver call finish.
                        try{using(var file=new FileStream(cancel,FileMode.CreateNew,FileAccess.Write)){} }
                        catch(IOException){process.Kill();process.WaitForExit();launch.Token.ThrowIfCancellationRequested();}
                        catch(UnauthorizedAccessException){process.Kill();process.WaitForExit();launch.Token.ThrowIfCancellationRequested();}
                        requested=true;launch.Update("Cancelling pipeline preparation","Waiting for the current pipeline to finish...");
                    }
                    process.WaitForExit();code=process.ExitCode;
                }
                launch.Token.ThrowIfCancellationRequested();
                if(code==2)throw new OperationCanceledException("Graphics pipeline preparation canceled.");
                if(code==3){Console.WriteLine("Some recorded pipelines are unavailable. First-use compilation remains enabled and preparation will retry next time.");return;}
                if(code!=0)throw new IOException("Graphics pipeline preparation failed (exit "+code+"). See pipeline-preparation.log.");
            }finally{if(File.Exists(cancel))File.Delete(cancel);}
        }
        public static bool Progress(string line,LaunchProgress launch) {
            if(!line.StartsWith("SP2_PIPELINE_PROGRESS\t",StringComparison.Ordinal))return false;
            string[] fields=line.Split('\t');uint done,total,built,skipped,failed;
            if(fields.Length!=6||!uint.TryParse(fields[1],out done)||!uint.TryParse(fields[2],out total)||
                !uint.TryParse(fields[3],out built)||!uint.TryParse(fields[4],out skipped)||!uint.TryParse(fields[5],out failed)||done>total)return true;
            launch.Update("Preparing graphics pipelines","Recorded combinations for this GPU and driver\nBuilt: "+built+"   Unavailable: "+skipped+"   Failed: "+failed+"\nNew combinations may still need first-use compilation.",done,total);return true;
        }
    }
}
