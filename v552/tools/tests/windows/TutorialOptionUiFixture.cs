using System;
using System.IO;
using System.Reflection;
using System.Windows;
using System.Windows.Controls;
using Sp2Recomp.Launcher;

// Preview mode never writes launcher settings or starts guest gameplay.
public static class TutorialOptionUiFixture {
    [STAThread]
    public static int Main(string[] args) {
        var type = typeof(LauncherWindow);
        var ui = type.GetConstructor(BindingFlags.Instance | BindingFlags.NonPublic,
            null, new[] { typeof(bool) }, null).Invoke(new object[] { true });
        var window = (Window)type.GetField("window", BindingFlags.Instance | BindingFlags.NonPublic).GetValue(ui);
        var settings = (Settings)type.GetField("settings", BindingFlags.Instance | BindingFlags.NonPublic).GetValue(ui);
        var checkbox = (CheckBox)window.FindName("TutorialControl");
        if (checkbox == null || checkbox.IsChecked == true || settings.SkipTutorial)
            throw new Exception("Tutorial skipping must default off.");
        ((TextBox)window.FindName("FolderControl")).Text = args[0];
        ((TextBox)window.FindName("ExeControl")).Text = "synthetic-game.exe";
        foreach (bool enabled in new[] { false, true, false }) {
            checkbox.IsChecked = enabled;
            if (settings.SkipTutorial != enabled || Game.StartInfo(settings).EnvironmentVariables["NX_SKIP_TUTORIAL"] != (enabled ? "1" : "0"))
                throw new Exception("Tutorial checkbox did not reach launch settings.");
            string path = Path.Combine(args[0], "tutorial-roundtrip.xml");
            Storage.Write(path, settings);
            if (Storage.Read<Settings>(path).SkipTutorial != enabled)
                throw new Exception("Tutorial setting failed XML roundtrip.");
        }
        string legacy = Path.Combine(args[0], "tutorial-roundtrip.xml");
        var xml = System.Xml.Linq.XDocument.Load(legacy);
        foreach (var node in new System.Collections.Generic.List<System.Xml.Linq.XElement>(xml.Root.Elements()))
            if (node.Name.LocalName == "SkipTutorial") node.Remove();
        xml.Save(legacy);
        if (Storage.Read<Settings>(legacy).SkipTutorial)
            throw new Exception("Absent legacy setting must default off.");
        Console.WriteLine("PASS tutorial checkbox, environment, XML roundtrip and legacy default; no gameplay");
        return 0;
    }
}
