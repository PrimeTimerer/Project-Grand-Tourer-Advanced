// Self-test checks invoked by --selftest (Core.cs:Program.SelfTest).
// Keeps all test artifacts inside a temporary directory and deletes it before returning.
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;

namespace GT6Launcher
{
    static class Tests
    {
        static void Check(bool condition, string message)
        {
            if (!condition)
                throw new InvalidOperationException("selftest failed: " + message);
        }

        public static int Run()
        {
            string root = Path.Combine(Path.GetTempPath(), "gt6_launcher_selftest_" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(root);
            try
            {
                TestBatSetParsing(root);
                TestWheelOverrides(root);
                TestWheelL10n();
                TestBakedPdipfsDetection(root);
                return 0;
            }
            finally
            {
                try
                {
                    if (Directory.Exists(root))
                        Directory.Delete(root, true);
                }
                catch (Exception)
                {
                }
            }
        }

        static void TestBatSetParsing(string root)
        {
            string quotedDir = Path.Combine(root, "bat_quoted");
            Directory.CreateDirectory(quotedDir);
            File.WriteAllBytes(Path.Combine(quotedDir, "GT6Recomp.exe"), Encoding.ASCII.GetBytes("stub GT6_NATIVE_WHEEL GT6_MONITOR binary"));
            File.WriteAllText(Path.Combine(quotedDir, "PLAY_GT6.bat"), string.Join("\r\n", new[]
            {
                "@echo off",
                "setlocal",
                "set \"PS3_VFS_ROOT=%~dp0game\\dev_bdvd\"",
                "set \"GT6_NATIVE_WHEEL=1\"",
                "set GT6_NATIVE_WHEEL_GAIN=45   ",
                "set GT6_NATIVE_WHEEL_TORQUE=EXPERIMENTAL",
                "set UNQUOTED_EMPTY=",
                "set \"QUOTED_EMPTY=\"",
                "set GT6_EXIT=%ERRORLEVEL%",
                "for %%V in (PAD_NO_KEYBOARD LD_PRESENT_MAX_FPS) do set \"%%V=\"",
                "\"%~dp0GT6Recomp.exe\" >\"logs\\play_out.txt\" 2>\"logs\\play_err.txt\""
            }), new UTF8Encoding(false));

            var l1 = new Launcher(quotedDir);
            GameBuild b1 = GameBuild.Read(l1, "release");
            Check(b1.Available, "quoted bat build should be available");
            Check(b1.NativeWheel, "exe with GT6_NATIVE_WHEEL should set NativeWheel capability");
            Check(b1.Monitor, "exe with GT6_MONITOR should set Monitor capability");
            Check(b1.Env.ContainsKey("GT6_NATIVE_WHEEL") && b1.Env["GT6_NATIVE_WHEEL"] == "1", "quoted set GT6_NATIVE_WHEEL=1 must be parsed");
            Check(b1.Env.ContainsKey("GT6_NATIVE_WHEEL_GAIN") && b1.Env["GT6_NATIVE_WHEEL_GAIN"] == "45", "unquoted set with trailing spaces must trim value");
            Check(b1.Env.ContainsKey("GT6_NATIVE_WHEEL_TORQUE") && b1.Env["GT6_NATIVE_WHEEL_TORQUE"] == "EXPERIMENTAL", "unquoted set GT6_NATIVE_WHEEL_TORQUE must be parsed");
            Check(b1.Env.ContainsKey("PS3_VFS_ROOT") && b1.Env["PS3_VFS_ROOT"] == quotedDir + "\\game\\dev_bdvd", "quoted %~dp0 expansion must remain intact");
            Check(!b1.Env.ContainsKey("GT6_EXIT"), "variable reference %ERRORLEVEL% must be skipped");
            Check(b1.Unset.Contains("UNQUOTED_EMPTY"), "unquoted empty set must add to Unset");
            Check(b1.Unset.Contains("QUOTED_EMPTY"), "quoted empty set must add to Unset");
            Check(b1.Unset.Contains("PAD_NO_KEYBOARD") && b1.Unset.Contains("LD_PRESENT_MAX_FPS"), "for-loop unset must remain intact");

            string unquotedDir = Path.Combine(root, "bat_unquoted");
            Directory.CreateDirectory(unquotedDir);
            File.WriteAllBytes(Path.Combine(unquotedDir, "GT6Recomp.exe"), Encoding.ASCII.GetBytes("older binary without wheel flag"));
            File.WriteAllText(Path.Combine(unquotedDir, "PLAY_GT6.bat"), string.Join("\r\n", new[]
            {
                "@echo off",
                "set \"GT6_AA=gpu\"",
                "set GT6_NATIVE_WHEEL=1",
                "set   GT6_NATIVE_WHEEL_DAMPER=25\t ",
                "\"%~dp0GT6Recomp.exe\" >\"logs\\play_out.txt\" 2>\"logs\\play_err.txt\""
            }), new UTF8Encoding(false));

            var l2 = new Launcher(unquotedDir);
            GameBuild b2 = GameBuild.Read(l2, "release");
            Check(b2.Available, "unquoted bat build should be available");
            Check(!b2.NativeWheel, "exe without GT6_NATIVE_WHEEL must keep NativeWheel false");
            Check(b2.Env.ContainsKey("GT6_NATIVE_WHEEL") && b2.Env["GT6_NATIVE_WHEEL"] == "1", "unquoted set GT6_NATIVE_WHEEL=1 must be parsed");
            Check(b2.Env.ContainsKey("GT6_NATIVE_WHEEL_DAMPER") && b2.Env["GT6_NATIVE_WHEEL_DAMPER"] == "25", "unquoted set with extra spaces/tabs must be parsed");
            Check(b2.Env.ContainsKey("GT6_AA") && b2.Env["GT6_AA"] == "gpu", "quoted set alongside unquoted set must still parse");
        }

        static void TestWheelOverrides(string root)
        {
            string offDir = Path.Combine(root, "wheel_off");
            Directory.CreateDirectory(offDir);
            var lOff = new Launcher(offDir);
            lOff.SetSetting("NativeWheel", "0");
            lOff.SetSetting("WheelTorque", "1");
            lOff.SetSetting("WheelGain", "60");
            lOff.SetSetting("WheelDamper", "30");
            lOff.SetSetting("WheelInvert", "1");
            Dictionary<string, string> envOff = Settings.Overrides(lOff, null);
            Check(!envOff.ContainsKey("GT6_NATIVE_WHEEL"), "NativeWheel=0 must not emit GT6_NATIVE_WHEEL");
            Check(!envOff.ContainsKey("GT6_NATIVE_WHEEL_TORQUE"), "NativeWheel=0 must not emit GT6_NATIVE_WHEEL_TORQUE");
            Check(!envOff.ContainsKey("GT6_NATIVE_WHEEL_GAIN"), "NativeWheel=0 must not emit GT6_NATIVE_WHEEL_GAIN");
            Check(!envOff.ContainsKey("GT6_NATIVE_WHEEL_DAMPER"), "NativeWheel=0 must not emit GT6_NATIVE_WHEEL_DAMPER");
            Check(!envOff.ContainsKey("GT6_NATIVE_WHEEL_INVERT"), "NativeWheel=0 must not emit GT6_NATIVE_WHEEL_INVERT");

            string safeDir = Path.Combine(root, "wheel_safe");
            Directory.CreateDirectory(safeDir);
            var lSafe = new Launcher(safeDir);
            lSafe.SetSetting("NativeWheel", "1");
            Dictionary<string, string> envSafe = Settings.Overrides(lSafe, null);
            Check(envSafe.ContainsKey("GT6_NATIVE_WHEEL") && envSafe["GT6_NATIVE_WHEEL"] == "1", "NativeWheel=1 must emit GT6_NATIVE_WHEEL=1");
            Check(!envSafe.ContainsKey("GT6_NATIVE_WHEEL_TORQUE"), "WheelTorque=0 must omit GT6_NATIVE_WHEEL_TORQUE");
            Check(envSafe.ContainsKey("GT6_NATIVE_WHEEL_GAIN") && envSafe["GT6_NATIVE_WHEEL_GAIN"] == "30", "default WheelGain must emit 30");
            Check(envSafe.ContainsKey("GT6_NATIVE_WHEEL_DAMPER") && envSafe["GT6_NATIVE_WHEEL_DAMPER"] == "15", "default WheelDamper must emit 15");
            Check(!envSafe.ContainsKey("GT6_NATIVE_WHEEL_INVERT"), "WheelInvert=0 must omit GT6_NATIVE_WHEEL_INVERT");

            string fullDir = Path.Combine(root, "wheel_full");
            Directory.CreateDirectory(fullDir);
            var lFull = new Launcher(fullDir);
            lFull.SetSetting("NativeWheel", "1");
            lFull.SetSetting("WheelTorque", "1");
            lFull.SetSetting("WheelGain", "60");
            lFull.SetSetting("WheelDamper", "30");
            lFull.SetSetting("WheelInvert", "1");
            Dictionary<string, string> envFull = Settings.Overrides(lFull, null);
            Check(envFull.ContainsKey("GT6_NATIVE_WHEEL") && envFull["GT6_NATIVE_WHEEL"] == "1", "configured must emit GT6_NATIVE_WHEEL=1");
            Check(envFull.ContainsKey("GT6_NATIVE_WHEEL_TORQUE") && envFull["GT6_NATIVE_WHEEL_TORQUE"] == "EXPERIMENTAL", "configured must emit GT6_NATIVE_WHEEL_TORQUE=EXPERIMENTAL");
            Check(envFull.ContainsKey("GT6_NATIVE_WHEEL_GAIN") && envFull["GT6_NATIVE_WHEEL_GAIN"] == "60", "configured must emit GT6_NATIVE_WHEEL_GAIN=60");
            Check(envFull.ContainsKey("GT6_NATIVE_WHEEL_DAMPER") && envFull["GT6_NATIVE_WHEEL_DAMPER"] == "30", "configured must emit GT6_NATIVE_WHEEL_DAMPER=30");
            Check(envFull.ContainsKey("GT6_NATIVE_WHEEL_INVERT") && envFull["GT6_NATIVE_WHEEL_INVERT"] == "1", "configured must emit GT6_NATIVE_WHEEL_INVERT=1");

            lFull.SetSetting("WheelDamper", "0");
            lFull.SetSetting("WheelInvert", "0");
            Dictionary<string, string> envZeroDamper = Settings.Overrides(lFull, null);
            Check(envZeroDamper.ContainsKey("GT6_NATIVE_WHEEL_DAMPER") && envZeroDamper["GT6_NATIVE_WHEEL_DAMPER"] == "0", "WheelDamper=0 must emit 0");
            Check(!envZeroDamper.ContainsKey("GT6_NATIVE_WHEEL_INVERT"), "WheelInvert reset to 0 must omit GT6_NATIVE_WHEEL_INVERT");
        }

        static void TestWheelL10n()
        {
            bool saved = L.English;
            try
            {
                L.English = true;
                string koTitle = "\uB808\uC774\uC2F1 \uD720 (\uD3EC\uC2A4 \uD53C\uB4DC\uBC31)";
                Check(L.T(koTitle) == "Racing wheel (Force Feedback)", "English translation missing for wheel card title");
            }
            finally
            {
                L.English = saved;
            }
        }

        static void WriteSizedFile(string path, long size)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            using (var fs = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None))
                fs.SetLength(size);
        }

        static void TestBakedPdipfsDetection(string root)
        {
            // 1. Missing USRDIR must return empty without throwing.
            string missing = Path.Combine(root, "pdipfs_missing");
            Check(GameMods.DetectBakedPdipfsSignatures(missing).Count == 0, "missing USRDIR must report no baked signatures");
            Check(GameMods.BakedPdipfsWarning(missing) == null, "missing USRDIR must produce no warning");

            // 2. Pure vanilla BCES01893 v1.22 (K\4D + 9\H4\MS 573,876 B) must report clean.
            string vanillaRoot = Path.Combine(root, "pdipfs_vanilla");
            var lVanilla = new Launcher(vanillaRoot);
            string vanillaUsr = Path.Combine(lVanilla.TitleDir, "USRDIR");
            WriteSizedFile(Path.Combine(vanillaUsr, "PDIPFS\\K\\4D"), 160);
            WriteSizedFile(Path.Combine(vanillaUsr, "PDIPFS\\9\\H4\\MS"), GameMods.VanillaTocSize);
            Check(GameMods.DetectBakedPdipfsSignatures(vanillaUsr).Count == 0, "pure vanilla PDIPFS must report zero baked signatures");
            Check(GameMods.BakedPdipfsWarning(vanillaUsr) == null, "pure vanilla PDIPFS must return null warning");
            Check(GameMods.List(lVanilla, false).Count == 0, "pure vanilla launcher must list zero game mods");

            // 3. Baked Spec II + Career Mod inside USRDIR\PDIPFS with no mods\.game\ records.
            string bakedRoot = Path.Combine(root, "pdipfs_baked");
            var lBaked = new Launcher(bakedRoot);
            string bakedUsr = Path.Combine(lBaked.TitleDir, "USRDIR");
            WriteSizedFile(Path.Combine(bakedUsr, "PDIPFS\\K\\4D"), 160);
            WriteSizedFile(Path.Combine(bakedUsr, "PDIPFS\\9\\H4\\MS"), GameMods.VanillaTocSize);
            WriteSizedFile(Path.Combine(bakedUsr, "PDIPFS\\9\\9J\\S9"), 679510);
            WriteSizedFile(Path.Combine(bakedUsr, "PDIPFS\\9\\TZ\\UQ"), 315391);
            WriteSizedFile(Path.Combine(bakedUsr, "PDIPFS\\9\\V7\\4W"), 283648);
            List<string> hits = GameMods.DetectBakedPdipfsSignatures(bakedUsr);
            Check(hits.Count == 3, "baked Spec II + Career must report 3 signatures, got " + hits.Count);
            Check(hits.Contains("PDIPFS\\9\\9J\\S9") && hits.Contains("PDIPFS\\9\\TZ\\UQ") && hits.Contains("PDIPFS\\9\\V7\\4W"),
                  "baked signature list must include 9J\\S9, TZ\\UQ and V7\\4W");
            List<GameMod> listed = GameMods.List(lBaked, true);
            Check(listed.Count == 1 && listed[0].Complete && listed[0].Files == 3, "GameMods.List must auto-surface baked PDIPFS mod");
            Check(listed[0].Name.IndexOf("Spec II", StringComparison.OrdinalIgnoreCase) >= 0 &&
                  listed[0].Name.IndexOf("Career", StringComparison.OrdinalIgnoreCase) >= 0,
                  "auto-detected baked mod name should identify Spec II and Career");
            bool savedLang = L.English;
            try
            {
                L.English = true;
                string enWarn = GameMods.BakedPdipfsWarning(bakedUsr);
                Check(enWarn != null && enWarn.IndexOf("Mods contained in the game data", StringComparison.Ordinal) >= 0 &&
                      enWarn.IndexOf("PDIPFS\\9\\9J\\S9", StringComparison.Ordinal) >= 0,
                      "English baked warning must translate via L.T and include signature");
                L.English = false;
                string koWarn = GameMods.BakedPdipfsWarning(bakedUsr);
                Check(koWarn != null && koWarn.IndexOf("\uAC8C\uC784 \uB370\uC774\uD130", StringComparison.Ordinal) >= 0 &&
                      koWarn.IndexOf("PDIPFS\\9\\9J\\S9", StringComparison.Ordinal) >= 0,
                      "Korean baked warning must stay Korean and include signature");
            }
            finally
            {
                L.English = savedLang;
            }

            // 4. Non-vanilla K\4D when vanilla 9\H4\MS is missing or altered.
            string altTocRoot = Path.Combine(root, "pdipfs_alttoc");
            string altUsr = Path.Combine(altTocRoot, "USRDIR");
            WriteSizedFile(Path.Combine(altUsr, "PDIPFS\\K\\4D"), 160);
            WriteSizedFile(Path.Combine(altUsr, "PDIPFS\\9\\H4\\MS"), 123456);
            List<string> altHits = GameMods.DetectBakedPdipfsSignatures(altUsr);
            Check(altHits.Count == 1 && altHits[0] == "PDIPFS\\K\\4D", "non-vanilla K\\4D vs altered 9\\H4\\MS must flag PDIPFS\\K\\4D");
        }
    }
}
