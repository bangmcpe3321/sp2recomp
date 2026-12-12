using System;
using System.IO;
using Sp2Recomp.Launcher;

namespace Sp2Recomp.SeparateLauncher {
    // The RecompLauncher edition is a CLI integration helper. The standalone
    // launcher remains separate and is never used as an Easy Setup fallback.
    public static class Entry {
        [STAThread]
        public static int Main(string[] args) {
            if(args.Length==0) {
                string data=Environment.GetEnvironmentVariable("RECOMPLAUNCHER_DATA");
                if(string.IsNullOrWhiteSpace(data))data=Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"recompdata");
                args=new[]{"--setup-required","--data="+data};
            }
            return RecompLauncher.Run(args);
        }
    }
}
