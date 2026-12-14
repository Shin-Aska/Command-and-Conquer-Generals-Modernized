// Standalone Windows launcher for the Generals Modernized coastal photo scene.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Windows.Forms;

internal static class Header
{
    private static readonly string Root = AppDomain.CurrentDomain.BaseDirectory;
    private static readonly string Shots = Path.Combine(Root, "Screenshots");

    // A rebuilt executable gets its own copy. Unpack only the embedded build,
    // never into the regular game or the user's Zero Hour profile.
    private static string Unpack()
    {
        Assembly app = Assembly.GetExecutingAssembly();
        string key = app.ManifestModule.ModuleVersionId.ToString("N").Substring(0, 12);
        string studio = Path.Combine(Root, "Runtime", key);
        if (!Directory.Exists(studio))
        {
            string staging = studio + ".tmp-" + Guid.NewGuid().ToString("N");
            using (Stream input = app.GetManifestResourceStream("Headland.zip"))
            using (var bundle = new ZipArchive(input))
                bundle.ExtractToDirectory(staging);
            Directory.Move(staging, studio);
        }
        return studio;
    }

    // The engine writes both the scheduled frame and F12 images into Profile.
    // Wait until it closes each bitmap before making the PNGs.
    private static void Export(string profile, HashSet<string> seen)
    {
        foreach (string file in Directory.GetFiles(profile, "sshot*.bmp"))
        {
            if (seen.Contains(file)) continue;
            FileStream input;
            try { input = File.Open(file, FileMode.Open, FileAccess.Read, FileShare.None); }
            catch (IOException) { continue; }
            string name = Path.Combine(Shots, "GeneralsModernized-" +
                File.GetLastWriteTime(file).ToString("yyyyMMdd-HHmmss-fff"));
            using (input)
            using (var frame = new Bitmap(input))
            {
                // A little extra room above centre keeps the carrier mast in the 4:1 crop.
                int height = frame.Width / 4;
                var crop = new Rectangle(0, (frame.Height - height) / 2 - frame.Width / 64,
                                         frame.Width, height);
                frame.Save(name + "-full.png", ImageFormat.Png);
                using (var banner = frame.Clone(crop, PixelFormat.Format24bppRgb))
                    banner.Save(name + "-header.png", ImageFormat.Png);
            }
            File.Move(file, name + "-raw.bmp");
            seen.Add(file);
        }
    }

    private static int Run(bool capture, bool free)
    {
        string studio = Unpack();
        string profile = Path.Combine(studio, "Profile");
        Directory.CreateDirectory(Shots);
        var seen = new HashSet<string>(Directory.GetFiles(profile, "sshot*.bmp"));
        int previous = seen.Count;
        Rectangle screen = Screen.PrimaryScreen.WorkingArea;
        int units = Math.Min((screen.Width - 32) / 16, (screen.Height - 56) / 9);
        units = capture ? 240 : Math.Min(160, Math.Max(64, units / 4 * 4));
        string options = @"-win -multiInstance -nomultiplayer -noaudio -quickstart -noshellmap -nochroma " +
            @"-noDynamicLOD -particlecap 5000 -msaa 2 -map Maps\Headland\Headland.map " +
            @"-autoskirmish 2 -takeover -observer -side 0 FactionAmerica -side 1 FactionChinaTankGeneral " +
            "-seed 4 -scenario Headland -screenshot 104 -xres " + units * 16 + " -yres " + units * 9;
        options += free ? " -freecam 1000 300 189 90 -11.5" : " -cinema Headland";
        if (capture) options += " -maxframes 135 -turbo";
        var start = new ProcessStartInfo(Path.Combine(studio, "generals.exe"), options);
        start.WorkingDirectory = studio;
        start.UseShellExecute = false;
        start.EnvironmentVariables["ZH_USER_DATA_DIR"] = profile;
        start.EnvironmentVariables["ZH_UNATTENDED"] = "1";
        start.EnvironmentVariables["ZH_SUN_SHADOW_CAPTURE_CLOCK"] = "logic";
        if (capture) start.WindowStyle = ProcessWindowStyle.Hidden;
        using (Process game = Process.Start(start))
        {
            while (!game.WaitForExit(400)) Export(profile, seen);
            Export(profile, seen);
            if (game.ExitCode != 0 || (capture && seen.Count == previous))
                throw new Exception("The photo session failed. Check the Zero Hour installation and " +
                                    Path.Combine(studio, "DebugLogFile.txt"));
        }
        return 0;
    }

    [STAThread]
    private static int Main(string[] args)
    {
        bool capture = Array.IndexOf(args, "--capture") >= 0;
        try
        {
            using (var mutex = new System.Threading.Mutex(false, @"Local\GeneralsModernizedHeadland"))
            {
                if (!mutex.WaitOne(0)) throw new Exception("The photo scene is already running.");
                try { return Run(capture, Array.IndexOf(args, "--freecam") >= 0); }
                finally { mutex.ReleaseMutex(); }
            }
        }
        catch (Exception e)
        {
            if (capture) Console.Error.WriteLine(e.Message);
            else MessageBox.Show(e.Message, "Generals Modernized", MessageBoxButtons.OK, MessageBoxIcon.Error);
            return 1;
        }
    }
}
