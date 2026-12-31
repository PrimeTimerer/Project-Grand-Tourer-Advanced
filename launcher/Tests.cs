// Self-test checks invoked by --selftest (Core.cs:Program.SelfTest).
// Keeps test artifacts in a temporary directory. Set GT6_SELFTEST_KEEP=1 to retain it for inspection.
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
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
                TestRumbleSyncRight(root);
                TestBakedPdipfsDetection(root);
                TestDiagnosis0xC0000409();
                TestSetupLogRotationOnRetry(root);
                TestFirmwareEvidence217(root);
                TestPackageEvidence104();
                TestExecutableResult104(root);
                TestHeadlessFallback104();
                TestDecryptDiagnostics();
                TestMergeErrorFormattingAndRecovery(root);
                TestMergeRunEnvironment();
                TestMergeFailureTailAndEventViewer(root);
                TestAudioBufferFloorInBatSamples(root);
                TestAudioBufferFloorInPackageBat();
                TestSmoothLodMenuSettings(root);
                TestAaLowEndPercentPathAndReadOnlyMods(root);
                TestUpdateSha256Digest(root);
                return 0;
            }
            finally
            {
                try
                {
                    if (Environment.GetEnvironmentVariable("GT6_SELFTEST_KEEP") != "1" && Directory.Exists(root))
                        Directory.Delete(root, true);
                }
                catch (Exception)
                {
                }
            }
        }

        static void TestFirmwareEvidence217(string root)
        {
            string tool = Path.Combine(root, "firmware217");
            string module = Path.Combine(tool, "dev_flash", "sys", "external", "libsre.sprx");
            string version = Path.Combine(tool, "dev_flash", "vsh", "etc", "version.txt");
            Directory.CreateDirectory(Path.GetDirectoryName(module));
            Directory.CreateDirectory(Path.GetDirectoryName(version));
            File.WriteAllText(module, "fixture");
            Check(!SetupAgent.FirmwareFilesPresent(tool), "missing firmware version");
            File.WriteAllText(version, "");
            Check(!SetupAgent.FirmwareFilesPresent(tool), "empty firmware version");
            File.WriteAllText(version, "fixture");
            Check(SetupAgent.FirmwareFilesPresent(tool), "both firmware files present");
            const string good = "00:01 Successfully installed PS3 firmware";
            const string retry = "00:02 Successfully installed PS3 firmware";
            const string fail = "Firmware installation failed";
            Check(SetupAgent.FirmwareEvidence("", good, true) == SetupAgent.Ok, "headless firmware install");
            Check(SetupAgent.FirmwareEvidence("", good, false) != SetupAgent.Ok, "firmware files missing");
            Check(SetupAgent.FirmwareEvidence(good, good + "\ninitializing", true) != SetupAgent.Ok, "stale install marker");
            Check(SetupAgent.FirmwareEvidence(good, "init\n" + good, true) != SetupAgent.Ok, "old success in rewritten log");
            Check(SetupAgent.FirmwareEvidence(good, retry, true) == SetupAgent.Ok, "fresh marker after restart");
            Check(SetupAgent.FirmwareEvidence(fail, fail + "\n" + retry, true) == SetupAgent.Ok, "old failure before append");
            Check(SetupAgent.FirmwareEvidence("", good + "\n" + fail, true) == SetupAgent.Failed, "explicit failure wins");
            Check(SetupAgent.FirmwareEvidence("", "", true) != SetupAgent.Ok, "no evidence");
        }

        static void TestPackageEvidence104()
        {
            string failure;
            const string ok1 = "00:01 Successfully installed update01.pkg (title_id=BCES01893, version=01.01).";
            const string ok2 = "00:02 Successfully installed update02.pkg (title_id=BCES01893, version=01.02).";
            const string invalid = "Cannot install invalid package: 'bad.pkg'";
            const string partial = "Partially installed bad.pkg (title_id=BCES01893).";
            const string aborted = "Aborted installation of bad.pkg.";
            Check(SetupAgent.PackageEvidence("", "", out failure) == SetupAgent.BadCall, "empty package log");
            Check(SetupAgent.PackageEvidence("", ok1, out failure) == SetupAgent.Ok, "fresh headless package install");
            Check(SetupAgent.PackageEvidence(ok1, ok1 + "\ninitializing", out failure) == SetupAgent.BadCall, "stale package install marker");
            Check(SetupAgent.PackageEvidence(ok1, "init\n" + ok1, out failure) == SetupAgent.BadCall, "old package success in rewritten log");
            Check(SetupAgent.PackageEvidence(ok1, ok2, out failure) == SetupAgent.Ok, "fresh package success after restart");
            Check(SetupAgent.PackageEvidence("", invalid, out failure) == SetupAgent.Failed && failure.Contains("invalid package"), "invalid package failure");
            Check(SetupAgent.PackageEvidence("", partial, out failure) == SetupAgent.Failed && failure.Contains("Partially installed"), "partial package failure");
            Check(SetupAgent.PackageEvidence("", aborted, out failure) == SetupAgent.Failed && failure.Contains("Aborted installation"), "aborted package failure");
            Check(SetupAgent.PackageEvidence("", ok1 + "\n" + invalid, out failure) == SetupAgent.Failed, "explicit package failure wins");
        }

        static void TestExecutableResult104(string root)
        {
            string path = Path.Combine(root, "result104.dat");
            byte[] sample = { 4, 22, 9 };
            string digest = Hashes.Sha256(sample);
            Check(Child.CheckedExitCode(true, 0) == 0 && Child.CheckedExitCode(true, 0xC0000409u) == -1073740791,
                "preserve observed success and signed failure");
            Check(SetupAgent.ExecutableFailure(Child.CheckedExitCode(false, 0), path, digest) == "agent-exit=unavailable output=unchecked",
                "unknown child status never counts as success");
            Check(SetupAgent.ExecutableFailure(SetupAgent.Ok, path, digest) == "agent-exit=0 output=missing",
                "zero exit with missing executable output is diagnosed separately");
            File.WriteAllBytes(path, sample);
            Check(SetupAgent.ExecutableFailure(SetupAgent.Ok, path, digest) == null,
                "zero exit with matching executable output succeeds");
            Check(SetupAgent.ExecutableFailure(SetupAgent.Ok, path, "different") == "agent-exit=0 output=hash-mismatch",
                "zero exit with mismatched executable output is diagnosed separately");
            using (File.Open(path, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
            {
                Check(SetupAgent.ExecutableFailure(7, path, digest) == "agent-exit=7 output=unchecked",
                    "a locked output does not mask a nonzero process exit");
                Check(SetupAgent.ExecutableFailure(0, path, digest).StartsWith("agent-exit=0 output=read-failed ", StringComparison.Ordinal),
                    "a locked output is distinguished from a missing file");
            }
        }

        static void TestHeadlessFallback104()
        {
            Check(SetupAgent.ShouldRetryKeyHeadless(SetupAgent.Exited), "key retries headless on early Qt exit");
            Check(SetupAgent.ShouldRetryKeyHeadless(SetupAgent.Timeout), "key retries headless on hidden-window timeout");
            Check(!SetupAgent.ShouldRetryKeyHeadless(SetupAgent.Ok), "key does not retry after success");
            Check(!SetupAgent.ShouldRetryKeyHeadless(SetupAgent.NoBoot), "key does not retry when RPCS3 explicitly refused boot");
            Check(!SetupAgent.ShouldRetryKeyHeadless(SetupAgent.ExitedNoDll), "key does not retry missing MSVC DLL");
            Check(!SetupAgent.ShouldRetryKeyHeadless(SetupAgent.ExitedCpu), "key does not retry unsupported CPU");
            Check(SetupAgent.ShouldRetryDecryptHeadless(false, unchecked((int)0xC0000409u)), "decrypt retries headless on 0xC0000409");
            Check(!SetupAgent.ShouldRetryDecryptHeadless(true, unchecked((int)0xC0000409u)), "decrypt does not retry headless on timeout");
            Check(!SetupAgent.ShouldRetryDecryptHeadless(false, 0), "decrypt does not retry headless on zero exit");
            Check(!SetupAgent.ShouldRetryDecryptHeadless(false, 1), "decrypt does not retry headless on generic error");
        }

        static void TestDecryptDiagnostics()
        {
            string sample = Guid.NewGuid().ToString("N");
            string other = Guid.NewGuid().ToString("N");
            foreach (string line in new[] { "KLiC=0x" + sample, "IDPS", "psid", "file.rap", "license",
                "a" + other.ToUpperInvariant() + "b", new string('x', 250) + other, other.Insert(16, "-") })
                Check(SetupAgent.SafeLine(line, sample) == "", "sensitive tool output must be omitted before clipping");
            Check(SetupAgent.SafeLine("prefix ProbeValue suffix", "probevalue") == "", "explicit value must be suppressed");
            string tail = SetupAgent.Tail("configuration\n\u00b7 " + sample + "\n\u00b7 error 17\n");
            Check(tail.StartsWith("    \u00b7", StringComparison.Ordinal) && !tail.Contains("\n") && !tail.Contains(sample),
                "only a safe message from the tool log may survive");
            string saved = Environment.GetEnvironmentVariable("USERNAME");
            try
            {
                Environment.SetEnvironmentVariable("USERNAME", "qZ");
                Check(SetupAgent.SafeLine("prefixQzsuffix", null).IndexOf("qz", StringComparison.OrdinalIgnoreCase) < 0,
                    "even short account names must be filtered inside another word");
            }
            finally
            {
                Environment.SetEnvironmentVariable("USERNAME", saved);
            }
            var stream = new SetupAgent.DiagnosticTail();
            stream.Receive("oldest", null);
            for (int i = 0; i < 10; i++)
                stream.Receive(new string('z', 300), null);
            stream.Receive(other, null);
            stream.Receive(null, null);
            string[] kept = stream.Finish().Split('\n');
            Check(kept.Length == 10 && kept[0].Trim().Length == 260 && !kept[9].Contains(other),
                "redirected output must retain at most ten clipped, safe lines");
            Check(SetupAgent.NeedsSetupInputEncoding(true, 65001) &&
                  !SetupAgent.NeedsSetupInputEncoding(false, 65001) &&
                  !SetupAgent.NeedsSetupInputEncoding(true, 0) &&
                  !SetupAgent.NeedsSetupInputEncoding(true, 437) &&
                  !SetupAgent.NeedsSetupInputEncoding(true, 949),
                  "only an agent-owned UTF-8 console may change input encoding");
            Check(Marshal.SizeOf(typeof(SetupAgent.KeyRecord)) == 20, "KeyRecord must match 20-byte INPUT_RECORD");
            Check(SetupAgent.KeyVirtualCode('0') == (ushort)'0' && SetupAgent.KeyVirtualCode('9') == (ushort)'9' &&
                  SetupAgent.KeyVirtualCode('a') == (ushort)'A' && SetupAgent.KeyVirtualCode('F') == (ushort)'F' &&
                  SetupAgent.KeyVirtualCode('\r') == 0x0D && SetupAgent.KeyVirtualCode('z') == 0,
                  "KeyVirtualCode must map hex digits and carriage return");
            string preserved = SetupAgent.SafeLine("DECRYPT: Failed to create C:\\GT6\\_setup\\stage\\work\\EMAIN.elf", sample);
            Check(preserved.Length > 0 && preserved.IndexOf("EMAIN.elf", StringComparison.Ordinal) >= 0,
                "staged decrypt error line without key word must be preserved");
            Check(SetupAgent.SafeLine("DECRYPT: Failed to create C:\\GT6\\_setup\\key\\work\\EMAIN.elf", sample) == "",
                "line containing key word must be stripped");
            using (var ms = new MemoryStream())
            {
                var sw = new StreamWriter(ms, new UTF8Encoding(true));
                SetupAgent.WritePipeInputAndClose(sw.BaseStream, sample);
                byte[] raw = ms.ToArray();
                Check(raw.Length == sample.Length + 1 && raw[0] == (byte)sample[0] && raw[raw.Length - 1] == (byte)'\n',
                    "WritePipeInputAndClose must emit raw ASCII key + LF with zero leading or trailing UTF-8 BOM");
                Check(!(raw.Length >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF),
                    "WritePipeInputAndClose must never emit a leading UTF-8 BOM");
                Check(!(raw.Length >= 3 && raw[raw.Length - 3] == 0xEF && raw[raw.Length - 2] == 0xBB && raw[raw.Length - 1] == 0xBF),
                    "WritePipeInputAndClose must never emit a trailing UTF-8 BOM from StreamWriter.Dispose");
            }
            Check(SetupAgent.IsValidKlic(sample), "valid 32-hex sample must pass IsValidKlic");
            Check(!SetupAgent.IsValidKlic(null) && !SetupAgent.IsValidKlic("") && !SetupAgent.IsValidKlic(sample.Substring(1)), "wrong length must fail IsValidKlic");
            Check(!SetupAgent.IsValidKlic(new string('0', 32)), "all-zero key must fail IsValidKlic");
            Check(!SetupAgent.IsValidKlic("g" + sample.Substring(1)), "non-hex char must fail IsValidKlic");
            Check(SetupAgent.FormatAgentEntry(new[] { "key", "a", "b", "c", "d" }) == "entry: mode=key argc=5",
                "FormatAgentEntry must log known mode and arg count");
            Check(SetupAgent.FormatAgentEntry(new[] { "X:\\path\\secret\\" + sample, "x" }) == "entry: mode=unknown argc=2",
                "FormatAgentEntry must sanitize unknown modes and never echo paths or keys");
            Check(SetupAgent.FormatAgentEntry(null) == "entry: mode=missing argc=0",
                "FormatAgentEntry must handle null args");
            string probeLine = SetupAgent.FormatKeyProbeSummary(true, SetupAgent.Ok, 0, 5.74);
            Check(probeLine == "key: probe klic=found rc=0 exit=0x00000000 elapsed_s=5.7",
                "FormatKeyProbeSummary must report klic status, rc, hex exit, and elapsed seconds");
            Check(SetupAgent.FormatKeyProbeSummary(false, SetupAgent.Exited, -1, 1.2).IndexOf(sample, StringComparison.OrdinalIgnoreCase) < 0,
                "FormatKeyProbeSummary must never contain key bytes");
            Check(SetupAgent.FormatAgentExit(new[] { "key", "a", "b", "c", "d" }, SetupAgent.Exited) == "exit: mode=key rc=7",
                "FormatAgentExit must log known mode and return code");
            Check(SetupAgent.FormatAgentExit(new[] { "C:\\secret\\" + sample }, SetupAgent.Failed) == "exit: mode=unknown rc=4",
                "FormatAgentExit must sanitize unknown modes");
            Check(SetupAgent.FormatKeyLoopSummary("--no-gui", "exited", 1024, 5.42) == "key: loop mode=--no-gui reason=exited logBytes=1024 elapsed_s=5.4",
                "FormatKeyLoopSummary must format loop telemetry without paths or keys");
            Check(SetupAgent.FormatWindowRecord("RPCS3 Fatal", new[] { "OK", new string('x', 350) }).StartsWith("[RPCS3 Fatal] | OK | ", StringComparison.Ordinal) &&
                  SetupAgent.FormatWindowRecord("RPCS3 Fatal", new[] { sample }) == "",
                "FormatWindowRecord must format safe window text and filter secrets");
            SetupAgent.KeyRecord[] recs = SetupAgent.BuildKeyRecords(sample);
            Check(recs.Length == (sample.Length + 1) * 2 && recs[0].eventType == 1 && recs[0].keyDown == 1 && recs[1].keyDown == 0 &&
                  recs[recs.Length - 2].character == '\r' && recs[recs.Length - 2].virtualKey == 0x0D,
                  "BuildKeyRecords must produce keyDown/keyUp pairs ending with CR");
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

        static void TestRumbleSyncRight(string root)
        {
            Check(Settings.Default("RumbleSyncRight") == "0", "RumbleSyncRight default must be 0");
            string dir = Path.Combine(root, "rumble_sync_right");
            Directory.CreateDirectory(dir);
            var lDefault = new Launcher(dir);
            Check(!lDefault.On("RumbleSyncRight"), "fresh Launcher must leave RumbleSyncRight off");
            Dictionary<string, string> envDefault = Settings.Overrides(lDefault, null);
            Check(!envDefault.ContainsKey("PAD_RUMBLE_SYNC_RIGHT_0245"),
                "default RumbleSyncRight=0 must omit PAD_RUMBLE_SYNC_RIGHT_0245");

            lDefault.SetSetting("RumbleSyncRight", "1");
            var lReloaded = new Launcher(dir);
            Check(lReloaded.On("RumbleSyncRight"), "RumbleSyncRight=1 must persist across launcher.ini reload");
            Dictionary<string, string> envOn = Settings.Overrides(lReloaded, null);
            Check(envOn.ContainsKey("PAD_RUMBLE_SYNC_RIGHT_0245") && envOn["PAD_RUMBLE_SYNC_RIGHT_0245"] == "1",
                "RumbleSyncRight=1 must emit PAD_RUMBLE_SYNC_RIGHT_0245=1");

            lReloaded.SetSetting("RumbleSyncRight", "0");
            var lCleared = new Launcher(dir);
            Check(!lCleared.On("RumbleSyncRight"), "RumbleSyncRight=0 must persist across launcher.ini reload");
            Dictionary<string, string> envOff = Settings.Overrides(lCleared, null);
            Check(!envOff.ContainsKey("PAD_RUMBLE_SYNC_RIGHT_0245"),
                "RumbleSyncRight reset to 0 must omit PAD_RUMBLE_SYNC_RIGHT_0245");

            bool savedLang = L.English;
            try
            {
                L.English = true;
                const string koTitle = "\uC624\uB978\uCABD \uC9C4\uB3D9 \uBAA8\uD130 \uC88C\uC6B0 \uB3D9\uAE30\uD654";
                Check(L.T(koTitle) == "Sync right rumble motor to left motor",
                    "English translation missing for RumbleSyncRight toggle");
            }
            finally
            {
                L.English = savedLang;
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

        static void TestDiagnosis0xC0000409()
        {
            const int code = -1073740791; // 0xC0000409 STATUS_STACK_BUFFER_OVERRUN
            Diagnosis withFatal = Diagnosis.Of(code, "[info] merging\n[gt6-fatal] invalid CRT parameter (tid=42)\n");
            Check(withFatal != null, "0xC0000409 diagnosis must be non-null");
            Check(withFatal.Title.IndexOf("0xC0000409", StringComparison.Ordinal) >= 0,
                  "0xC0000409 diagnosis title must mention hex code");
            Check(withFatal.Detail.IndexOf("-1073740791", StringComparison.Ordinal) >= 0 &&
                  withFatal.Detail.IndexOf("0xC0000409", StringComparison.Ordinal) >= 0 &&
                  withFatal.Detail.IndexOf("[gt6-fatal] invalid CRT parameter", StringComparison.Ordinal) >= 0,
                  "0xC0000409 diagnosis detail must include decimal, hex, and [gt6-fatal] line");
            Check(withFatal.Advice.IndexOf("setup_game_err.txt", StringComparison.Ordinal) >= 0 &&
                  withFatal.Advice.IndexOf("BCES01893", StringComparison.Ordinal) >= 0,
                  "0xC0000409 advice must mention setup_game_err.txt and partial merge recovery");

            Diagnosis emptyLog = Diagnosis.Of(code, "");
            Check(emptyLog != null &&
                  emptyLog.Detail.IndexOf("0xC0000409", StringComparison.Ordinal) >= 0 &&
                  !string.IsNullOrEmpty(emptyLog.Advice),
                  "0xC0000409 diagnosis must still provide actionable guidance when stderr log is empty");
        }

        static void TestSetupLogRotationOnRetry(string root)
        {
            string logDir = Path.Combine(root, "rotate_logs");
            Directory.CreateDirectory(logDir);
            string errPath = Path.Combine(logDir, "setup_game_err.txt");
            string prevPath = Path.Combine(logDir, "setup_game_err.prev.txt");

            // Non-existent log: RotateLogFile must be a clean no-op.
            SetupRunner.RotateLogFile(errPath);
            Check(!File.Exists(prevPath), "rotating missing log must not create .prev.txt");

            // Non-empty crash log: rotated into .prev.txt.
            File.WriteAllText(errPath, "[gt6-fatal] first crash evidence\n", new UTF8Encoding(false));
            SetupRunner.RotateLogFile(errPath);
            Check(File.Exists(prevPath) &&
                  File.ReadAllText(prevPath, Encoding.UTF8).IndexOf("first crash evidence", StringComparison.Ordinal) >= 0,
                  "rotating non-empty setup_game_err.txt must copy bytes into setup_game_err.prev.txt");

            // Subsequent empty log must NOT wipe non-empty .prev.txt.
            File.WriteAllText(errPath, "", new UTF8Encoding(false));
            SetupRunner.RotateLogFile(errPath);
            Check(File.ReadAllText(prevPath, Encoding.UTF8).IndexOf("first crash evidence", StringComparison.Ordinal) >= 0,
                  "rotating empty setup_game_err.txt must preserve prior non-empty .prev.txt");
        }

        static void TestMergeErrorFormattingAndRecovery(string root)
        {
            const int code = -1073740791; // 0xC0000409
            string unicodeDir = Path.Combine(root, "\uAC8C\uC784_GT6");
            Check(SetupRunner.CheckPathLengthWarning(unicodeDir) == null,
                  "short Unicode path must not trigger >180 char warning or throw");
            string deepDir = Path.Combine(root, new string('a', 190));
            string deepWarn = SetupRunner.CheckPathLengthWarning(deepDir);
            Check(deepWarn != null && deepWarn.IndexOf("> 180", StringComparison.Ordinal) >= 0,
                  "path >180 chars must emit length warning");

            string statePath = Path.Combine(root, "merge_state", "setup_merge_state.txt");
            bool firstFail = SetupRunner.RecordMergeFailure(statePath, 10291, 0);
            Check(!firstFail, "first zero-progress merge failure must not immediately trigger repeated flag");
            bool secondFail = SetupRunner.RecordMergeFailure(statePath, 10291, 0);
            Check(secondFail, "second consecutive zero-progress failure at same file count must trigger recovery flag");

            string msg = SetupRunner.FormatGameInstallFailure(
                code,
                "[boot] started\n[gt6-fatal] invalid CRT parameter (tid=7)\n",
                10291, 10291, secondFail, deepDir);
            Check(msg.IndexOf("-1073740791", StringComparison.Ordinal) >= 0 &&
                  msg.IndexOf("0xC0000409", StringComparison.Ordinal) >= 0,
                  "merge failure message must include both decimal and hex exit code");
            Check(msg.IndexOf("merged 0 of 10291", StringComparison.Ordinal) >= 0,
                  "merge failure message must include merge progress counts");
            Check(msg.IndexOf("[gt6-fatal] invalid CRT parameter", StringComparison.Ordinal) >= 0,
                  "merge failure message must surface diagnostic stderr line");
            Check(msg.IndexOf("BCES01893", StringComparison.Ordinal) >= 0 &&
                  msg.IndexOf("UPDATING", StringComparison.Ordinal) >= 0,
                  "repeated zero-progress failure must provide BCES01893 / UPDATING clean recovery steps");
            Check(msg.IndexOf("setup_game_err.prev.txt", StringComparison.Ordinal) >= 0,
                  "merge failure message must mention preserved setup_game_err.prev.txt");

            SetupRunner.ResetMergeFailureState(statePath);
            Check(!File.Exists(statePath), "ResetMergeFailureState must remove merge failure state file");
            Check(!SetupRunner.RecordMergeFailure(statePath, 10291, 0),
                  "after reset, first failure must start streak back at 1");
        }

        // Public issue #66: the headless merge run must write every game line at once (a fail-fast exit loses the buffered tail).
        static void TestMergeRunEnvironment()
        {
            var env = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            env["PS3_FSLOG"] = "1";
            SetupRunner.ApplyMergeRunEnvironment(env);
            string v;
            Check(env.TryGetValue("PS3_STDIO_UNBUFFERED", out v) && v == "1", "merge run environment must set PS3_STDIO_UNBUFFERED=1");
            Check(env.TryGetValue("GT6_DATA_INSTALL", out v) && v == "1", "merge run environment must set GT6_DATA_INSTALL=1");
            Check(!env.ContainsKey("PS3_FSLOG"), "merge run environment must remove PS3_FSLOG");
        }

        static void TestMergeFailureTailAndEventViewer(string root)
        {
            var lines = new List<string>();
            for (int i = 1; i <= 12; i++)
                lines.Add("tail line number " + i.ToString("D2"));
            string tail = string.Join("\n", lines.ToArray()) + "\n";
            string dir = Path.Combine(root, "tailcheck");
            string failFast = SetupRunner.FormatGameInstallFailure(unchecked((int)0xC0000409), tail, 100, 90, false, dir);
            for (int i = 3; i <= 12; i++)
                Check(failFast.IndexOf("tail line number " + i.ToString("D2"), StringComparison.Ordinal) >= 0, "failure message must show tail line " + i);
            Check(failFast.IndexOf("tail line number 01", StringComparison.Ordinal) < 0 &&
                  failFast.IndexOf("tail line number 02", StringComparison.Ordinal) < 0,
                  "failure message must show only the last 10 tail lines");
            Check(failFast.IndexOf("setup_game_err.txt", StringComparison.Ordinal) >= 0 &&
                  failFast.IndexOf("setup_game_err.prev.txt", StringComparison.Ordinal) >= 0 &&
                  failFast.IndexOf("Event Viewer", StringComparison.Ordinal) >= 0 &&
                  failFast.IndexOf("Application Error", StringComparison.Ordinal) >= 0,
                  "0xC0000409 failure message must ask for both logs and the Event Viewer Application Error entry");
            string other = SetupRunner.FormatGameInstallFailure(1, tail, 100, 90, false, dir);
            Check(other.IndexOf("Event Viewer", StringComparison.Ordinal) < 0, "other exit codes must not mention the Event Viewer");
            Check(other.IndexOf("tail line number 12", StringComparison.Ordinal) >= 0, "other exit codes must still show the tail");
        }

        // Public issue #59: patch 0136 made 60 ms the audio buffer default; a bat that sets less defeats it.
        const int AudioBufferFloorMs = 60;

        static bool AudioBufferBelowFloor(GameBuild b)
        {
            string v;
            int ms;
            return b.Env.TryGetValue("PS3_AUDIO_BUF_MS", out v) && int.TryParse(v, out ms) && ms < AudioBufferFloorMs;
        }

        static GameBuild ReadBatSample(string root, string name, string setLine)
        {
            string dir = Path.Combine(root, name);
            Directory.CreateDirectory(dir);
            File.WriteAllText(Path.Combine(dir, "PLAY_GT6.bat"), string.Join("\r\n", new[]
            {
                "@echo off",
                setLine,
                "\"%~dp0GT6Recomp.exe\" >\"logs\\play_out.txt\" 2>\"logs\\play_err.txt\""
            }), new UTF8Encoding(false));
            return GameBuild.Read(new Launcher(dir), "release");
        }

        static void TestAudioBufferFloorInBatSamples(string root)
        {
            Check(AudioBufferBelowFloor(ReadBatSample(root, "abuf40", "set \"PS3_AUDIO_BUF_MS=40\"")), "set PS3_AUDIO_BUF_MS=40 must be below the 60 ms floor");
            Check(!AudioBufferBelowFloor(ReadBatSample(root, "abuf60", "set \"PS3_AUDIO_BUF_MS=60\"")), "set PS3_AUDIO_BUF_MS=60 must be fine");
            Check(!AudioBufferBelowFloor(ReadBatSample(root, "abufnone", "rem no audio setting")), "a bat without PS3_AUDIO_BUF_MS must be fine");
        }

        // A PLAY_GT6.bat lying beside the running launcher (a package; absent in the build folder) must not set less than 60 ms.
        static void TestAudioBufferFloorInPackageBat()
        {
            string dir = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\');
            if (!File.Exists(Path.Combine(dir, "PLAY_GT6.bat")))
                return;
            GameBuild b = GameBuild.Read(new Launcher(dir), "release");
            string v;
            b.Env.TryGetValue("PS3_AUDIO_BUF_MS", out v);
            Check(!AudioBufferBelowFloor(b), "the package PLAY_GT6.bat must not set PS3_AUDIO_BUF_MS below 60 (is " + v + ")");
        }
        static void TestSmoothLodMenuSettings(string root)
        {
            string dir = Path.Combine(root, "smooth_lod");
            Directory.CreateDirectory(dir);
            File.WriteAllBytes(Path.Combine(dir, "GT6Recomp.exe"), Encoding.ASCII.GetBytes("stub ScreenSmoothLod ScreenRealRes binary"));
            File.WriteAllText(Path.Combine(dir, "PLAY_GT6.bat"),
                "@echo off\r\n\"%~dp0GT6Recomp.exe\" >\"logs\\play_out.txt\" 2>\"logs\\play_err.txt\"\r\n",
                new UTF8Encoding(false));
            GameBuild b = GameBuild.Read(new Launcher(dir), "release");
            Check(b.SmoothLod, "exe with ScreenSmoothLod must set SmoothLod capability");
            string settings = Path.Combine(dir, "GT6Menu.settings.json");
            Check(MenuSettings.SmoothLod(settings) == 1, "missing settings file must default SmoothLod to 1 (Showroom Full)");
            MenuSettings.SetSmoothLod(settings, 3);
            Check(MenuSettings.SmoothLod(settings) == 3, "SetSmoothLod(3) must persist Max FPS (Coarse) mode");
            MenuSettings.SetResolution(settings, true, 1);
            Check(MenuSettings.SmoothLod(settings) == 3 && MenuSettings.RealRes(settings) == 1,
                "SetResolution must preserve ScreenSmoothLod");
            MenuSettings.SetSmoothLod(settings, 99);
            Check(MenuSettings.SmoothLod(settings) == 3, "out-of-range SmoothLod must clamp to 3");
            MenuSettings.SetSmoothLod(settings, 0);
            Check(MenuSettings.SmoothLod(settings) == 0, "SetSmoothLod(0) must persist Auto mode");
        }

        static void TestAaLowEndPercentPathAndReadOnlyMods(string root)
        {
            // 1. AA=off, AA=spu, and LowEnd=1 must explicitly force LD_GPU_AA=0 so stale bat/env LD_GPU_AA=1 cannot stay active.
            string aaDir = Path.Combine(root, "aa_overrides");
            Directory.CreateDirectory(aaDir);
            var la = new Launcher(aaDir);
            la.SetSetting("AA", "off");
            Dictionary<string, string> envOff = Settings.Overrides(la, null);
            Check(envOff.ContainsKey("GT6_AA") && envOff["GT6_AA"] == "off", "AA=off must emit GT6_AA=off");
            Check(envOff.ContainsKey("LD_GPU_AA") && envOff["LD_GPU_AA"] == "0", "AA=off must emit LD_GPU_AA=0");
            la.SetSetting("AA", "spu");
            Dictionary<string, string> envSpu = Settings.Overrides(la, null);
            Check(envSpu.ContainsKey("GT6_AA") && envSpu["GT6_AA"] == "spu", "AA=spu must emit GT6_AA=spu");
            Check(envSpu.ContainsKey("LD_GPU_AA") && envSpu["LD_GPU_AA"] == "0", "AA=spu must emit LD_GPU_AA=0");
            la.SetSetting("AA", "");
            la.SetSetting("LowEnd", "1");
            string savedSync = Environment.GetEnvironmentVariable("LD_SYNC_INTERVAL");
            string savedLowEndSync = Environment.GetEnvironmentVariable("GT6_LOWEND_SYNC_0229");
            try
            {
                Environment.SetEnvironmentVariable("LD_SYNC_INTERVAL", null);
                Environment.SetEnvironmentVariable("GT6_LOWEND_SYNC_0229", null);
                Dictionary<string, string> envLow = Settings.Overrides(la, null);
                Check(envLow.ContainsKey("GT6_AA") && envLow["GT6_AA"] == "off", "LowEnd=1 must emit GT6_AA=off");
                Check(envLow.ContainsKey("LD_GPU_AA") && envLow["LD_GPU_AA"] == "0", "LowEnd=1 must emit LD_GPU_AA=0");
                Check(envLow.ContainsKey("PS3_AUDIO_BUF_MS") && envLow["PS3_AUDIO_BUF_MS"] == "80", "LowEnd=1 must keep the 80 ms audio buffer");
                Check(!envLow.ContainsKey("LD_SYNC_INTERVAL"), "LowEnd must leave the normal presentation pacing unchanged by default");

                foreach (string requested in new[] { "0", "1", "2", "3", "4", "auto" })
                {
                    Environment.SetEnvironmentVariable("LD_SYNC_INTERVAL", requested);
                    Dictionary<string, string> envSync = Settings.Overrides(la, null);
                    Check(envSync.ContainsKey("LD_SYNC_INTERVAL") && envSync["LD_SYNC_INTERVAL"] == requested,
                        "LowEnd must preserve supported explicit LD_SYNC_INTERVAL=" + requested);
                }
                Environment.SetEnvironmentVariable("LD_SYNC_INTERVAL", "2x");
                Dictionary<string, string> envInvalidSync = Settings.Overrides(la, null);
                Check(envInvalidSync.ContainsKey("LD_SYNC_INTERVAL") && envInvalidSync["LD_SYNC_INTERVAL"] == "1",
                    "invalid LowEnd sync interval must use default interval 1");

                Environment.SetEnvironmentVariable("LD_SYNC_INTERVAL", "3");
                Environment.SetEnvironmentVariable("GT6_LOWEND_SYNC_0229", "0");
                Dictionary<string, string> envLegacySync = Settings.Overrides(la, null);
                Check(envLegacySync.ContainsKey("LD_SYNC_INTERVAL") && envLegacySync["LD_SYNC_INTERVAL"] == "0",
                    "GT6_LOWEND_SYNC_0229=0 must restore the former LowEnd sync interval");

                la.SetSetting("Cap30", "1");
                Dictionary<string, string> envLowCap = Settings.Overrides(la, null);
                Check(!envLowCap.ContainsKey("LD_SYNC_INTERVAL"), "Cap30 must not receive the LowEnd sync override");
                la.SetSetting("Cap30", "0");
            }
            finally
            {
                Environment.SetEnvironmentVariable("LD_SYNC_INTERVAL", savedSync);
                Environment.SetEnvironmentVariable("GT6_LOWEND_SYNC_0229", savedLowEndSync);
            }

            // 2. An install folder containing '%' must not drop %~dp0-expanded bat variables, while %ERRORLEVEL% is still skipped.
            string pctDir = Path.Combine(root, "GT6%20Port");
            Directory.CreateDirectory(pctDir);
            File.WriteAllBytes(Path.Combine(pctDir, "GT6Recomp.exe"), Encoding.ASCII.GetBytes("stub binary"));
            File.WriteAllText(Path.Combine(pctDir, "PLAY_GT6.bat"), string.Join("\r\n", new[]
            {
                "@echo off",
                "set \"PS3_VFS_ROOT=%~dp0game\\dev_bdvd\"",
                "set \"GT6_EXIT=%ERRORLEVEL%\"",
                "\"%~dp0GT6Recomp.exe\" >\"logs\\play_out.txt\" 2>\"logs\\play_err.txt\""
            }), new UTF8Encoding(false));
            GameBuild pb = GameBuild.Read(new Launcher(pctDir), "release");
            Check(pb.Env.ContainsKey("PS3_VFS_ROOT") && pb.Env["PS3_VFS_ROOT"] == pctDir + "\\game\\dev_bdvd",
                  "install folder with literal '%' must keep %~dp0-expanded PS3_VFS_ROOT");
            Check(!pb.Env.ContainsKey("GT6_EXIT"), "other %VAR% references like %ERRORLEVEL% must still be skipped");

            // 3. ModStore.Prepare must cleanly replace a read-only file from an earlier mod when a later mod overrides it.
            string modDir = Path.Combine(root, "ro_mods");
            Directory.CreateDirectory(modDir);
            var lm = new Launcher(modDir);
            string m1 = Path.Combine(lm.ModsDir, "mod_a", "USRDIR", "PDIPFS", "test.bin");
            string m2 = Path.Combine(lm.ModsDir, "mod_b", "USRDIR", "PDIPFS", "test.bin");
            Directory.CreateDirectory(Path.GetDirectoryName(m1));
            Directory.CreateDirectory(Path.GetDirectoryName(m2));
            File.WriteAllText(m1, "first");
            File.SetAttributes(m1, FileAttributes.ReadOnly);
            File.WriteAllText(m2, "second");
            ModStore.SetEnabled(lm, "mod_a", true);
            ModStore.SetEnabled(lm, "mod_b", true);
            try
            {
                string active = ModStore.Prepare(lm);
                Check(active != null && File.ReadAllText(Path.Combine(active, "PDIPFS", "test.bin")) == "second",
                      "ModStore.Prepare must overwrite read-only file from earlier mod");
            }
            finally
            {
                if (File.Exists(m1))
                    File.SetAttributes(m1, FileAttributes.Normal);
            }
        }

        static void TestUpdateSha256Digest(string root)
        {
            string dir = Path.Combine(root, "update_sha256");
            Directory.CreateDirectory(dir);
            File.WriteAllText(Path.Combine(dir, "version.txt"), "20261117-0000", new UTF8Encoding(false));
            string zipPath = Path.Combine(root, "GT6_PC_20261226-1200.zip");
            using (ZipArchive z = ZipFile.Open(zipPath, ZipArchiveMode.Create))
            {
                ZipArchiveEntry entry = z.CreateEntry(Launcher.ExeName);
                using (StreamWriter w = new StreamWriter(entry.Open()))
                    w.Write("stub");
            }
            byte[] zipBytes = File.ReadAllBytes(zipPath);
            string goodSha;
            using (SHA256 sha = SHA256.Create())
                goodSha = BitConverter.ToString(sha.ComputeHash(zipBytes)).Replace("-", "").ToLowerInvariant();
            string badSha = new string('0', 64);
            string feedPath = Path.Combine(root, "latest_sha256.json");
            string escapedZip = zipPath.Replace("\\", "\\\\");
            string jsonTemplate = "{{\"tag_name\":\"v20261226-1200\",\"name\":\"GT6 Test\",\"assets\":[{{\"name\":\"GT6_PC_20261226-1200.zip\",\"browser_download_url\":\"{0}\",\"size\":{1},\"digest\":\"sha256:{2}\"}}]}}";

            var launcher = new Launcher(dir);
            launcher.SetState("UpdateFeed", feedPath);

            // 1. Mismatch must fail and leave no update\ready behind.
            File.WriteAllText(feedPath, string.Format(jsonTemplate, escapedZip, zipBytes.Length, badSha), new UTF8Encoding(false));
            ReleaseInfo badInfo = PortUpdate.Check(launcher);
            Check(badInfo.Error == null && badInfo.Newer && badInfo.ZipSha256 == badSha,
                  "PortUpdate.Check must parse sha256 digest from UpdateFeed");
            bool threw = false;
            try
            {
                PortUpdate.Download(launcher, badInfo, delegate(string s) { });
            }
            catch (InvalidDataException)
            {
                threw = true;
            }
            Check(threw, "PortUpdate.Download must reject SHA-256 mismatch");
            Check(PortUpdate.Ready(launcher) == null, "SHA-256 mismatch must not leave update\\ready behind");

            // 2. Match must succeed and stage update\ready\ready.txt.
            File.WriteAllText(feedPath, string.Format(jsonTemplate, escapedZip, zipBytes.Length, goodSha), new UTF8Encoding(false));
            ReleaseInfo goodInfo = PortUpdate.Check(launcher);
            Check(goodInfo.Error == null && goodInfo.Newer && goodInfo.ZipSha256 == goodSha,
                  "PortUpdate.Check must parse matching sha256 digest");
            PortUpdate.Download(launcher, goodInfo, delegate(string s) { });
            string[] ready = PortUpdate.Ready(launcher);
            Check(ready != null && ready[0] == "20261226-1200", "SHA-256 match must stage update\\ready");
        }
    }
}
