// The setup's work (see Setup.cs for the plan): a Windows desktop nobody sees, the agent that drives RPCS3 on it,
// and the steps in order (SetupRunner). [GT6 0089]
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows.Automation;

namespace GT6Launcher
{
    // A Windows desktop of its own. A program started on it opens its windows there: they are never on the user's
    // screen and never take the keyboard. The desktop goes away with the last handle to it.
    public sealed class HiddenDesktop : IDisposable
    {
        [DllImport("user32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        static extern IntPtr CreateDesktopW(string name, IntPtr device, IntPtr devmode, int flags, uint access, IntPtr security);
        [DllImport("user32.dll")]
        static extern bool CloseDesktop(IntPtr desktop);

        public readonly string Name;
        IntPtr handle;

        public HiddenDesktop()
        {
            Name = "GT6Setup_" + Process.GetCurrentProcess().Id;
            handle = CreateDesktopW(Name, IntPtr.Zero, IntPtr.Zero, 0, 0x10000000 /* GENERIC_ALL */, IntPtr.Zero);
            if (handle == IntPtr.Zero)
                throw new Win32Exception(Marshal.GetLastWin32Error());
        }

        public const int TimedOut = -1, Cancelled = -2;

        // Runs a program on the desktop and waits for it; TimedOut / Cancelled when it had to be ended.
        public int Run(string exe, string arguments, string directory, int timeoutMs, Func<bool> cancelled)
        {
            using (Child child = Child.Start(exe, arguments, directory, Name, false, null, null, null))
            {
                var watch = Stopwatch.StartNew();
                while (!child.Wait(250))
                {
                    bool stop = cancelled != null && cancelled();
                    if (stop || watch.ElapsedMilliseconds > timeoutMs)
                    {
                        child.Kill();
                        return stop ? Cancelled : TimedOut;
                    }
                }
                return child.ExitCode;
            }
        }

        public void Dispose()
        {
            if (handle != IntPtr.Zero)
                CloseDesktop(handle);
            handle = IntPtr.Zero;
        }
    }

    // A program started with what the .NET Process class does not offer together: a desktop of its own, a main window
    // that stays hidden, its output straight into files, an environment of its own.
    public sealed class Child : IDisposable
    {
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        struct STARTUPINFO
        {
            public int cb;
            public string reserved, desktop, title;
            public int x, y, xSize, ySize, xChars, yChars, fill, flags;
            public short show, reserved2;
            public IntPtr reserved3, stdin, stdout, stderr;
        }

        [StructLayout(LayoutKind.Sequential)]
        struct PROCESS_INFORMATION
        {
            public IntPtr process, thread;
            public uint pid, tid;
        }

        [StructLayout(LayoutKind.Sequential)]
        struct SECURITY_ATTRIBUTES
        {
            public int length;
            public IntPtr descriptor;
            public int inherit;
        }

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        static extern bool CreateProcessW(string application, StringBuilder commandLine, IntPtr processSecurity, IntPtr threadSecurity, bool inherit, uint flags,
                                          IntPtr environment, string directory, ref STARTUPINFO startup, out PROCESS_INFORMATION information);
        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        static extern IntPtr CreateFileW(string name, uint access, uint share, ref SECURITY_ATTRIBUTES security, uint disposition, uint flags, IntPtr template);
        [DllImport("kernel32.dll")]
        static extern uint WaitForSingleObject(IntPtr handle, uint milliseconds);
        [DllImport("kernel32.dll")]
        static extern bool GetExitCodeProcess(IntPtr handle, out uint code);
        [DllImport("kernel32.dll")]
        static extern bool TerminateProcess(IntPtr handle, uint code);
        [DllImport("kernel32.dll")]
        static extern bool CloseHandle(IntPtr handle);
        [DllImport("kernel32.dll")]
        static extern uint ResumeThread(IntPtr thread);

        IntPtr process;
        public readonly int Id;

        Child(IntPtr process, int id)
        {
            this.process = process;
            Id = id;
        }

        // A file (or NUL) as a handle the new program inherits.
        static IntPtr Open(string name, bool write)
        {
            var security = new SECURITY_ATTRIBUTES { length = Marshal.SizeOf(typeof(SECURITY_ATTRIBUTES)), inherit = 1 };
            IntPtr file = CreateFileW(name, write ? 0x40000000u : 0x80000000u, 7, ref security, write && name != "NUL" ? 2u : 3u, 0x80, IntPtr.Zero);
            if (file == new IntPtr(-1))
                throw new Win32Exception(Marshal.GetLastWin32Error(), name);
            return file;
        }

        // desktop: null = this one. hidden: the program's first ShowWindow hides its window (as "start /min" would
        // minimise it). environment: null = this process's. outFile / errFile: the program's output goes there.
        public static Child Start(string exe, string arguments, string directory, string desktop, bool hidden,
                                  IDictionary<string, string> environment, string outFile, string errFile)
        {
            var startup = new STARTUPINFO();
            startup.cb = Marshal.SizeOf(typeof(STARTUPINFO));
            startup.desktop = desktop;
            if (hidden)
            {
                startup.flags |= 1;   // STARTF_USESHOWWINDOW
                startup.show = 0;     // SW_HIDE
            }
            var files = new List<IntPtr>();
            GCHandle block = default(GCHandle);
            try
            {
                bool inherit = false;
                if (outFile != null || errFile != null)
                {
                    files.Add(startup.stdin = Open("NUL", false));
                    files.Add(startup.stdout = Open(outFile ?? "NUL", true));
                    files.Add(startup.stderr = Open(errFile ?? "NUL", true));
                    startup.flags |= 0x100;   // STARTF_USESTDHANDLES
                    inherit = true;
                }
                uint flags = 0x08000000 | 0x4;   // CREATE_NO_WINDOW: no console window; CREATE_SUSPENDED: into the job first
                IntPtr environmentBlock = IntPtr.Zero;
                if (environment != null)
                {
                    var text = new StringBuilder();
                    foreach (KeyValuePair<string, string> pair in environment.OrderBy(p => p.Key, StringComparer.OrdinalIgnoreCase))
                        text.Append(pair.Key).Append('=').Append(pair.Value).Append('\0');
                    text.Append('\0');
                    block = GCHandle.Alloc(Encoding.Unicode.GetBytes(text.ToString()), GCHandleType.Pinned);
                    environmentBlock = block.AddrOfPinnedObject();
                    flags |= 0x400;           // CREATE_UNICODE_ENVIRONMENT
                }
                PROCESS_INFORMATION information;
                var command = new StringBuilder("\"" + exe + "\"" + (string.IsNullOrEmpty(arguments) ? "" : " " + arguments));
                if (!CreateProcessW(null, command, IntPtr.Zero, IntPtr.Zero, inherit, flags, environmentBlock, directory, ref startup, out information))
                    throw new Win32Exception(Marshal.GetLastWin32Error());
                SetupJob.Add(information.process);
                ResumeThread(information.thread);
                CloseHandle(information.thread);
                return new Child(information.process, (int)information.pid);
            }
            finally
            {
                foreach (IntPtr file in files)
                    CloseHandle(file);
                if (block.IsAllocated)
                    block.Free();
            }
        }

        public bool Wait(int milliseconds)
        {
            return WaitForSingleObject(process, (uint)milliseconds) == 0;
        }

        public bool Exited { get { return Wait(0); } }

        internal const int ExitUnavailable = -3;
        internal static int CheckedExitCode(bool observed, uint code)
        {
            // A failed query must never turn the zero-initialized output into a successful exit.
            return observed ? unchecked((int)code) : ExitUnavailable;
        }

        public int ExitCode
        {
            get
            {
                uint code;
                bool observed = GetExitCodeProcess(process, out code);
                return CheckedExitCode(observed, code);
            }
        }

        public void Kill()
        {
            if (!Exited)
            {
                TerminateProcess(process, 1);
                Wait(5000);
            }
        }

        public void Dispose()
        {
            if (process != IntPtr.Zero)
                CloseHandle(process);
            process = IntPtr.Zero;
        }
    }

    // The programs the setup starts are in a job that Windows ends with the launcher: a launcher that is closed, or ends
    // any other way, leaves no RPCS3 and no game behind (the agent's RPCS3 is in the job too, as the agent's child).
    static class SetupJob
    {
        [StructLayout(LayoutKind.Sequential)]
        struct BASIC
        {
            public long processTime, jobTime;
            public uint flags;
            public UIntPtr minimumSet, maximumSet;
            public uint processes;
            public UIntPtr affinity;
            public uint priority, scheduling;
        }

        [StructLayout(LayoutKind.Sequential)]
        struct IO
        {
            public ulong reads, writes, others, readBytes, writeBytes, otherBytes;
        }

        [StructLayout(LayoutKind.Sequential)]
        struct EXTENDED
        {
            public BASIC basic;
            public IO io;
            public UIntPtr processMemory, jobMemory, peakProcessMemory, peakJobMemory;
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
        static extern IntPtr CreateJobObjectW(IntPtr security, string name);
        [DllImport("kernel32.dll")]
        static extern bool SetInformationJobObject(IntPtr job, int infoClass, ref EXTENDED info, int length);
        [DllImport("kernel32.dll")]
        static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);

        static IntPtr job;
        static readonly object gate = new object();

        public static void Add(IntPtr process)
        {
            try
            {
                lock (gate)
                {
                    if (job == IntPtr.Zero)
                    {
                        job = CreateJobObjectW(IntPtr.Zero, null);
                        var info = new EXTENDED();
                        info.basic.flags = 0x2000;   // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
                        SetInformationJobObject(job, 9 /* JobObjectExtendedLimitInformation */, ref info, Marshal.SizeOf(typeof(EXTENDED)));
                    }
                }
                AssignProcessToJobObject(job, process);   // (best effort: the setup works without it)
            }
            catch (Exception)
            {
            }
        }
    }

    // The launcher exe in agent mode, started ON the hidden desktop (GT6 Launcher.exe --setup-agent <what> ...): it
    // starts RPCS3 there for one job, answers its dialog through UI Automation, waits for the line in RPCS3's log that
    // says the job is done, ends RPCS3 and exits with 0, or with the reason:
    public static class SetupAgent
    {
        public const int Ok = 0, NoDialog = 2, Timeout = 3, Failed = 4, WrongResult = 5, BadCall = 6;
        // ([GT6 0142] the key step: RPCS3 ended by itself - for any reason, for a missing DLL, on a CPU it cannot run on)
        public const int Exited = 7, ExitedNoDll = 8, ExitedCpu = 9, NoBoot = 10;   // (10: RPCS3 refused to boot the loader)

        internal static string ExecutableFailure(int agentExitCode, string path, string expected)
        {
            // Keep a nonzero status authoritative even if the child left a locked or stale file.
            string output = "unchecked";
            if (agentExitCode == Ok)
            {
                try
                {
                    if (Hashes.Sha256(path) == expected) return null;
                    output = "hash-mismatch";
                }
                catch (FileNotFoundException) { output = "missing"; }
                catch (DirectoryNotFoundException) { output = "missing"; }
                catch (UnauthorizedAccessException) { output = "access-denied"; }
                catch (IOException ex) { output = "read-failed " + ex.HResult.ToString("X8", CultureInfo.InvariantCulture); }
            }
            string status = agentExitCode == Child.ExitUnavailable ? "unavailable" : agentExitCode.ToString(CultureInfo.InvariantCulture);
            return "agent-exit=" + status + " output=" + output;
        }

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        static extern IntPtr FindWindowW(string className, string title);
        [DllImport("user32.dll")]
        static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
        [DllImport("user32.dll")]
        static extern bool PostMessageW(IntPtr window, uint message, IntPtr w, IntPtr l);

        static string logFile;

        static void Note(string text)
        {
            try
            {
                if (logFile != null)
                    File.AppendAllText(logFile, DateTime.Now.ToString("HH:mm:ss.fff") + " agent " + text + "\r\n");
            }
            catch (Exception)
            {
            }
        }

        internal static string FormatAgentEntry(string[] args)
        {
            string mode = "missing";
            if (args != null && args.Length > 0 && !string.IsNullOrEmpty(args[0]))
            {
                string raw = args[0];
                mode = (raw == "fw" || raw == "pkg" || raw == "dec" || raw == "key") ? raw : "unknown";
            }
            int count = args == null ? 0 : args.Length;
            return "entry: mode=" + mode + " argc=" + count.ToString(CultureInfo.InvariantCulture);
        }

        internal static string FormatAgentExit(string[] args, int rc)
        {
            string mode = "missing";
            if (args != null && args.Length > 0 && !string.IsNullOrEmpty(args[0]))
            {
                string raw = args[0];
                mode = (raw == "fw" || raw == "pkg" || raw == "dec" || raw == "key") ? raw : "unknown";
            }
            return "exit: mode=" + mode + " rc=" + rc.ToString(CultureInfo.InvariantCulture);
        }

        internal static string FormatKeyLoopSummary(string modeLabel, string reason, long logBytes, double seconds)
        {
            return "key: loop mode=" + modeLabel +
                   " reason=" + reason +
                   " logBytes=" + Math.Max(0L, logBytes).ToString(CultureInfo.InvariantCulture) +
                   " elapsed_s=" + seconds.ToString("0.0", CultureInfo.InvariantCulture);
        }

        internal static string FormatKeyProbeSummary(bool hasKey, int rc, int exitCode, double seconds)
        {
            return "key: probe klic=" + (hasKey ? "found" : "missing") +
                   " rc=" + rc.ToString(CultureInfo.InvariantCulture) +
                   " exit=0x" + unchecked((uint)exitCode).ToString("X8", CultureInfo.InvariantCulture) +
                   " elapsed_s=" + seconds.ToString("0.0", CultureInfo.InvariantCulture);
        }

        public static int Run(Launcher launcher, string[] args)
        {
            int rc = BadCall;
            try
            {
                Directory.CreateDirectory(launcher.LauncherLogsDir);
                logFile = Path.Combine(launcher.LauncherLogsDir, "setup.log");
                Note(FormatAgentEntry(args));
                if (args.Length >= 3 && args[0] == "fw")
                    rc = Firmware(args[1], args[2]);
                else if (args.Length >= 3 && args[0] == "pkg")
                    rc = Package(args[1], args[2]);
                else if (args.Length >= 3 && args[0] == "dec")
                {
                    bool ok = Decrypt(args[1], args[2], null);
                    Note("dec: completed ok=" + ok);
                    rc = ok ? Ok : Failed;
                }
                else if (args.Length >= 5 && args[0] == "key")
                    rc = Key(args[1], args[2], args[3], args[4]);
                Note(FormatAgentExit(args, rc));
                return rc;
            }
            catch (Exception error)
            {
                Note("failed: " + error.GetType().Name + ": " + Private(error.Message));
                return Failed;
            }
        }

        static Process Start(string tool, string arguments)
        {
            // (no shell, no desktop named: the child opens its windows on this process's desktop - the hidden one)
            var info = new ProcessStartInfo(Path.Combine(tool, "rpcs3.exe"), arguments) { WorkingDirectory = tool, UseShellExecute = false };
            return Process.Start(info);
        }

        static void End(Process process)
        {
            try
            {
                if (!process.HasExited)
                    process.Kill();
                process.WaitForExit(5000);
            }
            catch (Exception)
            {
            }
        }

        // RPCS3's log of this run (it starts the file anew each time), read while RPCS3 writes it.
        static string Log(string tool)
        {
            try
            {
                using (var f = new FileStream(Path.Combine(tool, "log", "RPCS3.log"), FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                using (var reader = new StreamReader(f, Encoding.UTF8))
                    return reader.ReadToEnd();
            }
            catch (IOException)
            {
                return "";
            }
        }

        static AutomationElement Named(AutomationElement window, string name)
        {
            return window.FindFirst(TreeScope.Descendants, new PropertyCondition(AutomationElement.NameProperty, name));
        }

        static bool Press(AutomationElement window, string name)
        {
            AutomationElement button = Named(window, name);
            object pattern;
            if (button == null || !button.TryGetCurrentPattern(InvokePattern.Pattern, out pattern))
                return false;
            ((InvokePattern)pattern).Invoke();
            return true;
        }

        static IntPtr WaitWindow(string title, Process process, int timeoutMs)
        {
            var watch = Stopwatch.StartNew();
            while (watch.ElapsedMilliseconds < timeoutMs && !process.HasExited)
            {
                IntPtr window = FindWindowW(null, title);
                if (window != IntPtr.Zero)
                    return window;
                Thread.Sleep(150);
            }
            return IntPtr.Zero;
        }

        // Some Wine desktops do not expose the installer dialog. Poll the
        // process log even if no window appears, including after a quick exit.
        internal static int FirmwareEvidence(string before, string current, bool installed)
        {
            if (String.IsNullOrEmpty(current)) return BadCall;
            if (!String.IsNullOrEmpty(before) && current.StartsWith(before, StringComparison.Ordinal))
                current = current.Substring(before.Length);
            const string success = "Successfully installed PS3 firmware";
            const string failure = "Firmware installation failed|Failed to install firmware";
            if (Regex.IsMatch(current, failure, RegexOptions.IgnoreCase)) return Failed;
            if (!installed || !current.Contains(success)) return BadCall;
            // A pre-existing success record on its own is never a new install.
            if (!String.IsNullOrEmpty(before))
                foreach (string line in current.Split('\n'))
                    if (line.Contains(success) && !before.Contains(line.TrimEnd('\r'))) return Ok;
            return String.IsNullOrEmpty(before) ? Ok : BadCall;
        }

        internal static bool FirmwareFilesPresent(string tool)
        {
            var a = new FileInfo(Path.Combine(tool, "dev_flash", "sys", "external", "libsre.sprx"));
            var b = new FileInfo(Path.Combine(tool, "dev_flash", "vsh", "etc", "version.txt"));
            return a.Exists && a.Length > 0 && b.Exists && b.Length > 0;
        }

        static IntPtr FirmwareWindow(int pid)
        {
            IntPtr box = FindWindowW(null, "RPCS3 Firmware Installer");
            uint owner;
            return box != IntPtr.Zero && GetWindowThreadProcessId(box, out owner) != 0 &&
                owner == (uint)pid ? box : IntPtr.Zero;
        }

        static int FirmwareAttempt(string tool, string args, bool allowDialog, out int exitCode, out bool sawDialog, out bool hasFiles)
        {
            exitCode = 0;
            sawDialog = false;
            hasFiles = false;
            string before = Log(tool);
            Process process = Start(tool, args);
            try
            {
                var watch = Stopwatch.StartNew();
                int answers = 0;
                double nextAnswer = 0;
                while (watch.Elapsed.TotalSeconds < 600)
                {
                    bool exited = process.HasExited;
                    hasFiles = FirmwareFilesPresent(tool);
                    int evidence = FirmwareEvidence(before, Log(tool), hasFiles);
                    if (evidence == Failed)
                    {
                        if (exited)
                            exitCode = process.ExitCode;
                        Note("firmware: RPCS3 reports a failure");
                        return Failed;
                    }
                    if (evidence == Ok && (!exited || process.ExitCode == 0))
                    {
                        if (exited)
                            exitCode = process.ExitCode;
                        Note("firmware: validated install, dialog=" + sawDialog + " answers=" + answers +
                             " elapsed_s=" + watch.Elapsed.TotalSeconds.ToString("0.0"));
                        return Ok;
                    }
                    if (exited)
                    {
                        exitCode = process.ExitCode;
                        Note("firmware: exited before validated install, exit=" + exitCode +
                            " dialog=" + sawDialog + " files=" + hasFiles);
                        return sawDialog ? Failed : NoDialog;
                    }
                    if (allowDialog)
                    {
                        IntPtr window = FirmwareWindow(process.Id);
                        if (!sawDialog && window != IntPtr.Zero)
                        {
                            sawDialog = true;
                            nextAnswer = watch.Elapsed.TotalSeconds + 0.30;
                        }
                        if (!sawDialog && watch.Elapsed.TotalSeconds >= 60)
                        {
                            Note("firmware: no question box or validated completion in 60 s, files=" + hasFiles);
                            return NoDialog;
                        }
                        if (answers < 6 && watch.Elapsed.TotalSeconds >= nextAnswer && window != IntPtr.Zero)
                        {
                            bool pressed = false;
                            if (answers % 2 == 1)
                            {
                                try { pressed = Press(AutomationElement.FromHandle(window), "Yes"); }
                                catch (Exception) { }
                            }
                            if (!pressed && FirmwareWindow(process.Id) == window)
                            {
                                PostMessageW(window, 0x100, (IntPtr)0x59, IntPtr.Zero);
                                PostMessageW(window, 0x101, (IntPtr)0x59, (IntPtr)unchecked((int)0xC0000001));
                            }
                            answers++;
                            nextAnswer = watch.Elapsed.TotalSeconds + 4;
                        }
                    }
                    Thread.Sleep(250);
                }
                Note("firmware: not installed in time");
                return Timeout;
            }
            finally
            {
                End(process);
                process.Dispose();
            }
        }

        static int Firmware(string tool, string pup)
        {
            try
            {
                int exitCode;
                bool sawDialog, hasFiles;
                int rc = FirmwareAttempt(tool, "--installfw \"" + pup + "\"", true, out exitCode, out sawDialog, out hasFiles);
                if (rc == NoDialog)
                {
                    Note("firmware: retrying headless");
                    rc = FirmwareAttempt(tool, "--headless --installfw \"" + pup + "\"", false, out exitCode, out sawDialog, out hasFiles);
                }
                if (rc != Ok)
                {
                    string tail = Tail(Log(tool));
                    if (tail.Length > 0)
                        Note("firmware RPCS3.log:\r\n" + tail);
                }
                return rc;
            }
            finally
            {
                RemoveToolLogs(tool);
            }
        }

        // Check package installation log evidence. Uses the pre-attempt log snapshot so
        // a previous package's "Successfully installed" line cannot satisfy this attempt.
        internal static int PackageEvidence(string before, string current, out string failure)
        {
            failure = "";
            if (string.IsNullOrEmpty(current))
                return BadCall;
            if (!string.IsNullOrEmpty(before) && current.StartsWith(before, StringComparison.Ordinal))
                current = current.Substring(before.Length);
            Match fail = Regex.Match(current,
                "Cannot install invalid package[^\r\n]*|Failed to install[^\r\n]*|Partially installed[^\r\n]*|Aborted installation of[^\r\n]*|Installation failed[^\r\n]*|PKG decryption failed[^\r\n]*",
                RegexOptions.IgnoreCase);
            if (fail.Success)
            {
                failure = fail.Value;
                return Failed;
            }
            const string success = "Successfully installed";
            if (!current.Contains(success))
                return BadCall;
            if (!string.IsNullOrEmpty(before))
                foreach (string line in current.Split('\n'))
                    if (line.Contains(success) && !before.Contains(line.TrimEnd('\r')))
                        return Ok;
            return string.IsNullOrEmpty(before) ? Ok : BadCall;
        }

        static int PackageAttempt(string tool, string args, bool allowDialog, string pkgName, out int exitCode, out bool sawDialog)
        {
            exitCode = 0;
            sawDialog = false;
            string before = Log(tool);
            Process process = Start(tool, args);
            try
            {
                var watch = Stopwatch.StartNew();
                bool startedInstall = !allowDialog;
                while (watch.Elapsed.TotalSeconds < 1800)
                {
                    bool exited = process.HasExited;
                    string failure;
                    int evidence = PackageEvidence(before, Log(tool), out failure);
                    if (evidence == Failed)
                    {
                        if (exited)
                            exitCode = process.ExitCode;
                        Note("package: " + Private(failure));
                        return Failed;
                    }
                    if (evidence == Ok && (!exited || process.ExitCode == 0))
                    {
                        if (exited)
                            exitCode = process.ExitCode;
                        Note("package: " + pkgName + " installed in " + watch.Elapsed.TotalSeconds.ToString("0.0", CultureInfo.InvariantCulture) + " s (dialog=" + sawDialog + ")");
                        Thread.Sleep(300);
                        return Ok;
                    }
                    if (exited)
                    {
                        exitCode = process.ExitCode;
                        Note("package: exited before validated install, exit=" + exitCode + " dialog=" + sawDialog);
                        return sawDialog ? Failed : NoDialog;
                    }
                    if (!startedInstall)
                    {
                        IntPtr window = FindWindowW(null, "PKG Installation");
                        if (window != IntPtr.Zero)
                        {
                            sawDialog = true;
                            AutomationElement dialog = AutomationElement.FromHandle(window);
                            foreach (string box in new[] { "Precompile caches", "Add desktop shortcut(s)", "Add Start menu shortcut(s)", "Add Steam Shortcut(s) (Steam must be closed)" })
                            {
                                AutomationElement check = Named(dialog, box);
                                object pattern;
                                if (check != null && check.TryGetCurrentPattern(TogglePattern.Pattern, out pattern) && ((TogglePattern)pattern).Current.ToggleState == ToggleState.On)
                                    ((TogglePattern)pattern).Toggle();
                            }
                            if (!Press(dialog, "Install"))
                            {
                                Note("package: no Install button");
                                return NoDialog;
                            }
                            startedInstall = true;
                        }
                        else if (watch.Elapsed.TotalSeconds >= 60)
                        {
                            Note("package: no dialog for " + pkgName);
                            return NoDialog;
                        }
                    }
                    Thread.Sleep(200);
                }
                Note("package: " + pkgName + " not installed in time");
                return Timeout;
            }
            finally
            {
                End(process);
                process.Dispose();
            }
        }

        // "PKG Installation": "Precompile caches" off (it would compile the game for the emulator), Install.
        // If the GUI dialog fails to open or crashes before installing (e.g. under Wine), retry once with
        // RPCS3's native "--headless --installpkg" CLI path (precompile_caches defaults to false, no shortcuts).
        static int Package(string tool, string package)
        {
            string name = Path.GetFileName(package);
            try
            {
                int exitCode;
                bool sawDialog;
                int rc = PackageAttempt(tool, "--installpkg \"" + package + "\"", true, name, out exitCode, out sawDialog);
                if (rc == NoDialog)
                {
                    Note("package: retrying headless for " + name);
                    rc = PackageAttempt(tool, "--headless --installpkg \"" + package + "\"", false, name, out exitCode, out sawDialog);
                }
                if (rc != Ok)
                {
                    string tail = Tail(Log(tool));
                    if (tail.Length > 0)
                        Note("package RPCS3.log:\r\n" + tail);
                }
                return rc;
            }
            finally
            {
                RemoveToolLogs(tool);
            }
        }

        [DllImport("kernel32.dll", SetLastError = true)]
        static extern bool AllocConsole();
        [DllImport("kernel32.dll")]
        static extern bool FreeConsole();
        [DllImport("kernel32.dll")]
        static extern bool GetConsoleMode(IntPtr input, out uint mode);
        [DllImport("kernel32.dll")]
        static extern bool SetConsoleMode(IntPtr input, uint mode);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
        static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr security, uint disposition, uint flags, IntPtr template);
        [DllImport("kernel32.dll")]
        static extern bool WriteConsoleInputW(IntPtr input, KeyRecord[] records, int count, out int written);
        [DllImport("kernel32.dll")]
        static extern bool FlushConsoleInputBuffer(IntPtr input);
        [DllImport("kernel32.dll")]
        static extern bool GetNumberOfConsoleInputEvents(IntPtr input, out uint count);
        [DllImport("kernel32.dll", SetLastError = true)]
        static extern uint GetConsoleCP();

        // #103. Only our temporary console receives ASCII input. With the Windows
        // UTF-8 beta enabled a fresh console can inherit CP 65001. The managed
        // setter updates the native CP and Framework's cached input encoding.
        internal static bool NeedsSetupInputEncoding(bool owned, uint codePage)
        {
            return owned && codePage == 65001;
        }

        static uint ReadSetupInputCP(out string observed)
        {
            uint cp = GetConsoleCP();
            int error = cp == 0 ? Marshal.GetLastWin32Error() : 0;
            observed = cp == 0 ? "0(win32=" + error.ToString(CultureInfo.InvariantCulture) + ")"
                               : cp.ToString(CultureInfo.InvariantCulture);
            return cp;
        }

        static Encoding PrepareSetupInput(bool owned, out string before, out string after, out string state)
        {
            before = after = "unmeasured";
            uint codePage = owned ? ReadSetupInputCP(out before) : 0;
            if (!NeedsSetupInputEncoding(owned, codePage))
            {
                state = !owned ? "not-owned" : codePage == 0 ? "read-failed" : "not-needed";
                return null;
            }
            Encoding previous = null;
            try
            {
                previous = Console.InputEncoding;
                Console.InputEncoding = Encoding.GetEncoding(437);
                uint actual = ReadSetupInputCP(out after);
                state = actual == 437 ? "changed" : actual == 0 ? "read-failed" : "mismatch";
            }
            catch (Exception ex)
            {
                // Keep the original setup path if this console cannot switch.
                ReadSetupInputCP(out after);
                state = "switch-failed " + ex.GetType().Name;
            }
            return previous;
        }

        static void RestoreSetupInput(Encoding previous, string initialCP)
        {
            string before, after, state;
            ReadSetupInputCP(out before);
            try
            {
                Console.InputEncoding = previous;
                uint actual = ReadSetupInputCP(out after);
                // Compare native observations. The Framework may have cached a different encoding.
                state = actual == 0 ? "read-failed" : after == initialCP ? "restored" : "mismatch";
            }
            catch (Exception ex)
            {
                ReadSetupInputCP(out after);
                state = "restore-failed " + ex.GetType().Name;
            }
            Note("setup console input restore CP " + before + " -> " + after + " state=" + state);
        }

        [DllImport("user32.dll")]
        static extern uint MapVirtualKeyW(uint code, uint mapType);
        [DllImport("kernel32.dll")]
        static extern bool GetConsoleScreenBufferInfo(IntPtr output, out ConsoleBufferInfo info);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
        static extern bool ReadConsoleOutputCharacterW(IntPtr output, [Out] char[] buffer, uint length, ConsoleCoord origin, out uint read);
        [DllImport("kernel32.dll")]
        static extern bool CloseHandle(IntPtr handle);

        [StructLayout(LayoutKind.Sequential)]
        struct ConsoleCoord
        {
            public short x, y;
        }

        [StructLayout(LayoutKind.Sequential)]
        struct ConsoleRect
        {
            public short left, top, right, bottom;
        }

        [StructLayout(LayoutKind.Sequential)]
        struct ConsoleBufferInfo
        {
            public ConsoleCoord size, cursor;
            public ushort attributes;
            public ConsoleRect window;
            public ConsoleCoord maxWindow;
        }

        [StructLayout(LayoutKind.Explicit, CharSet = CharSet.Unicode)]
        internal struct KeyRecord   // INPUT_RECORD holding a KEY_EVENT_RECORD
        {
            [FieldOffset(0)] public ushort eventType;
            [FieldOffset(4)] public int keyDown;
            [FieldOffset(8)] public ushort repeat;
            [FieldOffset(10)] public ushort virtualKey;
            [FieldOffset(12)] public ushort scanCode;
            [FieldOffset(14)] public char character;
            [FieldOffset(16)] public uint controlKeys;
        }

        internal static ushort KeyVirtualCode(char c)
        {
            if (c == '\r')
                return 0x0D;
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))
                return (ushort)c;
            if (c >= 'a' && c <= 'f')
                return (ushort)(c - 'a' + 'A');
            return 0;
        }

        internal static bool IsValidKlic(string key)
        {
            if (key == null || key.Length != 32)
                return false;
            bool allZero = true;
            for (int i = 0; i < key.Length; i++)
            {
                char c = key[i];
                bool hex = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
                if (!hex)
                    return false;
                if (c != '0')
                    allZero = false;
            }
            return !allZero;
        }

        internal static KeyRecord[] BuildKeyRecords(string line)
        {
            var records = new List<KeyRecord>();
            if (line == null)
                return records.ToArray();
            foreach (char c in line + "\r")
            {
                ushort vk = KeyVirtualCode(c);
                ushort scan = vk != 0 ? (ushort)MapVirtualKeyW(vk, 0) : (ushort)0;
                for (int down = 1; down >= 0; down--)
                    records.Add(new KeyRecord { eventType = 1, keyDown = down, repeat = 1, virtualKey = vk, scanCode = scan, character = c });
            }
            return records.ToArray();
        }

        // Types a line into this process's console (the one RPCS3 attaches to and reads from).
        // Sets console input mode to ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT (0x3) only so
        // ENABLE_ECHO_INPUT, ENABLE_VIRTUAL_TERMINAL_INPUT, mouse, and window flags cannot interfere,
        // and flushes any stray input events before queuing the keystroke records.
        static bool TypeIntoConsole(string line, out uint modeBefore, out uint modeAfter)
        {
            modeBefore = 0;
            modeAfter = 0;
            if (line == null)
                return false;
            IntPtr input = CreateFileW("CONIN$", 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
            if (input == new IntPtr(-1))
                return false;
            try
            {
                if (!GetConsoleMode(input, out modeBefore))
                    return false;
                modeAfter = 3u; // ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT
                if (!SetConsoleMode(input, modeAfter))
                    return false;
                FlushConsoleInputBuffer(input);
                KeyRecord[] records = BuildKeyRecords(line);
                int written;
                return WriteConsoleInputW(input, records, records.Length, out written) && written == records.Length;
            }
            finally
            {
                CloseHandle(input);
            }
        }

        static int ConsoleInputEventsLeft()
        {
            IntPtr input = CreateFileW("CONIN$", 0x80000000u, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
            if (input == new IntPtr(-1))
                return -1;
            try
            {
                uint count;
                return GetNumberOfConsoleInputEvents(input, out count) ? (int)count : -1;
            }
            finally
            {
                CloseHandle(input);
            }
        }

        // Write raw ASCII to the redirected stdin pipe without StreamWriter's
        // Console.InputEncoding preamble (on Windows UTF-8 CP=65001, .NET 4.8's
        // StandardInput writes a 3-byte UTF-8 BOM on Dispose/Flush even when
        // writing through BaseStream directly). Always dispose BaseStream directly
        // via WritePipeInputAndClose to avoid triggering StreamWriter.Dispose().
        internal static void WritePipeInput(Stream stream, string key)
        {
            if (stream == null || key == null)
                return;
            byte[] bytes = Encoding.ASCII.GetBytes(key + "\n");
            stream.Write(bytes, 0, bytes.Length);
            stream.Flush();
        }

        internal static void WritePipeInputAndClose(Stream rawStream, string key)
        {
            if (rawStream == null)
                return;
            try
            {
                WritePipeInput(rawStream, key);
            }
            finally
            {
                rawStream.Dispose();
            }
        }

        static string ReadConsoleTail(string key)
        {
            try
            {
                IntPtr output = CreateFileW("CONOUT$", 0x80000000u, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
                if (output == new IntPtr(-1))
                    return "";
                try
                {
                    ConsoleBufferInfo info;
                    if (!GetConsoleScreenBufferInfo(output, out info) || info.size.x <= 0 || info.size.y <= 0)
                        return "";
                    var kept = new List<string>();
                    var buf = new char[info.size.x];
                    int startRow = Math.Min(info.size.y - 1, Math.Max(0, Math.Max((int)info.cursor.y, (int)info.window.bottom)));
                    for (int row = startRow; row >= 0 && kept.Count < 10; row--)
                    {
                        uint read;
                        if (!ReadConsoleOutputCharacterW(output, buf, (uint)buf.Length, new ConsoleCoord { x = 0, y = (short)row }, out read) || read == 0)
                            continue;
                        string line = new string(buf, 0, (int)Math.Min(read, (uint)buf.Length)).TrimEnd();
                        if (line.Length == 0)
                            continue;
                        string safe = SafeLine(line, key);
                        if (safe.Length > 0)
                            kept.Insert(0, "    " + safe);
                    }
                    return string.Join("\r\n", kept.ToArray());
                }
                finally
                {
                    CloseHandle(output);
                }
            }
            catch (Exception)
            {
                return "";
            }
        }

        // The two streams can finish after WaitForExit(timeout). Keep only filtered lines and bound
        // the drain too, since a child of the tool may have inherited a write handle.
        internal sealed class DiagnosticTail
        {
            readonly Queue<string> lines = new Queue<string>();
            bool done;

            internal void Receive(string line, string key)
            {
                lock (lines)
                {
                    if (line == null)
                    {
                        done = true;
                        Monitor.PulseAll(lines);
                        return;
                    }
                    string safe = SafeLine(line, key);
                    if (safe.Length == 0)
                        return;
                    if (lines.Count == 10)
                        lines.Dequeue();
                    lines.Enqueue("    " + safe);
                }
            }

            internal string Finish()
            {
                lock (lines)
                {
                    if (!done)
                        Monitor.Wait(lines, 500);
                    return string.Join("\r\n", lines.ToArray());
                }
            }
        }

        static void RemoveToolLogs(string tool)
        {
            foreach (string name in new[] { "RPCS3.log", "RPCS3.log.gz" })
                for (int attempt = 0; attempt < 5; attempt++)
                {
                    try
                    {
                        File.Delete(Path.Combine(tool, "log", name));
                        break;
                    }
                    catch (DirectoryNotFoundException)
                    {
                        break; // No log directory was created.
                    }
                    catch (Exception)
                    {
                        if (attempt == 4)
                            Note("could not remove temporary " + name);
                        else
                            Thread.Sleep(75);
                    }
                }
        }

        internal static bool ShouldRetryKeyHeadless(int attemptCode)
        {
            return attemptCode == Exited || attemptCode == Timeout;
        }

        internal static bool ShouldRetryDecryptHeadless(bool timeout, int exitCode)
        {
            return !timeout && unchecked((uint)exitCode) == 0xC0000409u;
        }

        // The pinned GUI tool reopens CONIN$ after attaching. Keep the redirected pipe for
        // startup paths that use it. Only type into a console allocated by this agent.
        static bool Decrypt(string tool, string file, string key, int timeoutMs = 180000)
        {
            bool timeout;
            int exitCode;
            if (DecryptAttempt(tool, file, key, false, timeoutMs, out timeout, out exitCode))
                return true;
            if (ShouldRetryDecryptHeadless(timeout, exitCode))
            {
                Note("decrypt: retrying headless after exit 0x" + unchecked((uint)exitCode).ToString("X8"));
                return DecryptAttempt(tool, file, key, true, timeoutMs, out timeout, out exitCode);
            }
            return false;
        }

        static bool DecryptAttempt(string tool, string file, string key, bool headless, int timeoutMs, out bool timedOut, out int lastExitCode)
        {
            timedOut = false;
            lastExitCode = 0;
            var watch = Stopwatch.StartNew();
            var output = new DiagnosticTail();
            var error = new DiagnosticTail();
            bool ownConsole = false, queued = false, pipe = false, timeout = false, source = false;
            uint conModeBefore = 0, conModeAfter = 0;
            string conAlloc = "not-attempted", cpBefore = "unmeasured", cpAfter = "unmeasured", cpState = "not-run";
            Encoding previousInput = null;
            int conLeft = -1;
            long bytes = -1;
            string reason = "start", exit = "unavailable", stdout = "", stderr = "";
            bool success = false;
            try
            {
                var input = new FileInfo(file);
                source = input.Exists;
                if (!source)
                {
                    reason = "missing source";
                    return false;
                }
                bytes = input.Length;
                string made = Path.ChangeExtension(file, file.EndsWith(".sprx", StringComparison.OrdinalIgnoreCase) ? ".prx" : ".elf");
                // Both setup steps supply a new work directory. Never accept or delete an old result.
                if (File.Exists(made))
                {
                    reason = "pre-existing output";
                    return false;
                }
                if (key != null)
                {
                    ownConsole = AllocConsole();
                    int allocationError = ownConsole ? 0 : Marshal.GetLastWin32Error();
                    conAlloc = ownConsole ? "succeeded" : "failed win32=" + allocationError.ToString(CultureInfo.InvariantCulture);
                }
                previousInput = PrepareSetupInput(ownConsole, out cpBefore, out cpAfter, out cpState);
                Note("setup console input CP " + cpBefore + " -> " + cpAfter + " state=" + cpState + " allocation=" + conAlloc);
                queued = ownConsole && TypeIntoConsole(key, out conModeBefore, out conModeAfter);
                string args = (headless ? "--headless " : "") + "--decrypt \"" + file + "\"";
                var info = new ProcessStartInfo(Path.Combine(tool, "rpcs3.exe"), args)
                {
                    WorkingDirectory = tool, UseShellExecute = false, CreateNoWindow = true,
                    RedirectStandardInput = true, RedirectStandardOutput = true, RedirectStandardError = true,
                };
                using (Process process = Process.Start(info))
                {
                    try
                    {
                        process.OutputDataReceived += delegate(object sender, DataReceivedEventArgs e) { output.Receive(e.Data, key); };
                        process.ErrorDataReceived += delegate(object sender, DataReceivedEventArgs e) { error.Receive(e.Data, key); };
                        process.BeginOutputReadLine();
                        process.BeginErrorReadLine();
                        try
                        {
                            // Do NOT wrap process.StandardInput in a using block: StreamWriter.Dispose()
                            // flushes the Console.InputEncoding preamble (UTF-8 BOM) onto BaseStream even
                            // when all writes bypassed StreamWriter. Close BaseStream directly instead.
                            WritePipeInputAndClose(process.StandardInput.BaseStream, key);
                            pipe = true;
                        }
                        catch (IOException)
                        {
                            // Reopening stdin on CONIN$ can close the read end of the pipe.
                        }
                        timeout = !process.WaitForExit(timeoutMs);
                    }
                    finally
                    {
                        if (!process.HasExited)
                            End(process);
                        watch.Stop();
                        timedOut = timeout;
                        if (process.HasExited)
                        {
                            int code = process.ExitCode;
                            lastExitCode = code;
                            exit = code.ToString(CultureInfo.InvariantCulture) + " (0x" + unchecked((uint)code).ToString("X8") + ")";
                        }
                        stdout = output.Finish();
                        stderr = error.Finish();
                    }
                    if (timeout || process.ExitCode != 0)
                    {
                        reason = timeout ? "timeout" : "nonzero exit";
                        return false;
                    }
                }
                // The CLI can exit zero even if no file was written.
                for (int i = 0; i < 20 && !File.Exists(made); i++)
                    Thread.Sleep(150);
                var result = new FileInfo(made);
                reason = result.Exists ? "empty output" : "missing output";
                success = result.Exists && result.Length > 0;
                if (success)
                    Note("decrypt: succeeded headless=" + headless + " elapsed_s=" + watch.Elapsed.TotalSeconds.ToString("0.000", CultureInfo.InvariantCulture) +
                         " bytes=" + result.Length.ToString(CultureInfo.InvariantCulture));
                return success;
            }
            catch (Exception ex)
            {
                reason = ex.GetType().Name;
                return false;
            }
            finally
            {
                try
                {
                    if (!success)
                    {
                        if (ownConsole)
                            conLeft = ConsoleInputEventsLeft();
                        Note("decrypt: " + reason + ", exit=" + exit + ", elapsed_s=" + watch.Elapsed.TotalSeconds.ToString("0.000", CultureInfo.InvariantCulture) +
                            ", timeout=" + timeout + ", source=" + source + ", bytes=" + bytes + ", console=" + ownConsole + ", queued=" + queued + ", pipeClosed=" + pipe +
                            ", valid=" + IsValidKlic(key) + ", keyLen=" + (key == null ? -1 : key.Length) +
                            ", conAlloc=" + conAlloc + ", conCPBefore=" + cpBefore + ", conCPAfter=" + cpAfter + ", conCPState=" + cpState +
                            ", conMode=0x" + conModeBefore.ToString("X") + "->0x" + conModeAfter.ToString("X") + ", conLeft=" + conLeft);
                        if (stdout.Length > 0) Note("decrypt stdout:\r\n" + stdout);
                        if (stderr.Length > 0) Note("decrypt stderr:\r\n" + stderr);
                        if (ownConsole)
                        {
                            string conOut = ReadConsoleTail(key);
                            if (conOut.Length > 0) Note("decrypt console:\r\n" + conOut);
                        }
                        string tail = Tail(Log(tool), key);
                        if (tail.Length > 0) Note("decrypt RPCS3.log:\r\n" + tail);
                    }
                }
                catch (Exception)
                {
                    Note("decrypt: tool log unavailable");
                }
                finally
                {
                    if (previousInput != null)
                        RestoreSetupInput(previousInput, cpBefore);
                    if (ownConsole)
                        FreeConsole();
                    RemoveToolLogs(tool);
                }
            }
        }

        delegate bool EnumWindowProc(IntPtr hwnd, IntPtr lParam);

        [DllImport("user32.dll")]
        static extern bool EnumWindows(EnumWindowProc lpEnumFunc, IntPtr lParam);
        [DllImport("user32.dll")]
        static extern bool EnumChildWindows(IntPtr hWndParent, EnumWindowProc lpEnumFunc, IntPtr lParam);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        static extern int GetWindowTextLengthW(IntPtr hwnd);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        static extern int GetWindowTextW(IntPtr hwnd, StringBuilder lpString, int nMaxCount);

        static string ReadHwndText(IntPtr hwnd)
        {
            int len = GetWindowTextLengthW(hwnd);
            if (len <= 0)
                return "";
            if (len > 512)
                len = 512;
            var sb = new StringBuilder(len + 1);
            int got = GetWindowTextW(hwnd, sb, sb.Capacity);
            return got > 0 ? sb.ToString(0, Math.Min(got, sb.Length)).Trim() : "";
        }

        internal static string FormatWindowRecord(string title, IEnumerable<string> parts)
        {
            if (string.IsNullOrEmpty(title))
                return "";
            var text = new StringBuilder();
            text.Append("[").Append(title).Append("]");
            int count = 0;
            if (parts != null)
            {
                foreach (string name in parts)
                {
                    if (!string.IsNullOrEmpty(name) && count++ < 12)
                        text.Append(" | ").Append(name.Length > 300 ? name.Substring(0, 300) : name);
                }
            }
            return Private(text.ToString().Trim());
        }

        // [GT6 0142] The titles and texts of the windows on this (hidden) desktop: RPCS3's, and those of the second
        // rpcs3.exe it starts to show a fatal error. (Nothing else opens a window here.)
        // Use pure Win32 EnumWindows/EnumChildWindows rather than UIAutomationClient so Wine never crashes or exits
        // inside uiautomationcore.dll when probing desktop windows after an early tool exit (#104).
        static string Windows()
        {
            var text = new StringBuilder();
            try
            {
                uint self = (uint)Process.GetCurrentProcess().Id;
                EnumWindows(delegate(IntPtr hwnd, IntPtr lParam)
                {
                    uint owner;
                    GetWindowThreadProcessId(hwnd, out owner);
                    if (owner == self)
                        return true;
                    string title = ReadHwndText(hwnd);
                    if (string.IsNullOrEmpty(title))
                        return true;
                    var parts = new List<string>();
                    EnumChildWindows(hwnd, delegate(IntPtr child, IntPtr childParam)
                    {
                        if (parts.Count >= 12)
                            return false;
                        string part = ReadHwndText(child);
                        if (!string.IsNullOrEmpty(part))
                            parts.Add(part);
                        return true;
                    }, IntPtr.Zero);
                    string record = FormatWindowRecord(title, parts);
                    if (!string.IsNullOrEmpty(record))
                    {
                        if (text.Length > 0)
                            text.Append("  ");
                        text.Append(record);
                    }
                    return true;
                }, IntPtr.Zero);
            }
            catch (Exception)
            {
            }
            return text.ToString().Trim();
        }

        // The last lines of RPCS3's log for setup.log: its own messages only (they begin with a middle dot; the settings
        // it prints at a boot do not), no line that names a licence or a console identifier or gives a key, and none
        // with 32 hex digits in a row; the user's own folder out of the paths.
        internal static string Tail(string log, string key = null)
        {
            string[] lines = log.Replace("\r", "").Split('\n');
            var kept = new List<string>();
            for (int i = lines.Length - 1; i >= 0 && kept.Count < 30; i--)
            {
                string line = lines[i];
                if (!line.StartsWith("·", StringComparison.Ordinal))
                    continue;
                string safe = SafeLine(line, key);
                if (safe.Length > 0)
                    kept.Insert(0, "    " + safe);
            }
            return string.Join("\r\n", kept.ToArray());
        }

        // Inspect the entire line before clipping it. A value crossing the display limit
        // must not leave a prefix in setup.log.
        internal static string SafeLine(string line, string key)
        {
            if (string.IsNullOrWhiteSpace(line) || line.Length > 4096 ||
                (!string.IsNullOrEmpty(key) && line.IndexOf(key, StringComparison.OrdinalIgnoreCase) >= 0))
                return "";
            string safe = Private(line);
            return safe.Length > 260 ? safe.Substring(0, 260) : safe;
        }

        static string Private(string text)
        {
            try
            {
                const RegexOptions options = RegexOptions.IgnoreCase | RegexOptions.CultureInvariant;
                if (Regex.IsMatch(text, @"KLIC|PSID|IDPS|console.?id|licen[cs]e|\.rap\b|\bkey\b|[0-9a-f]{32}", options) ||
                    Regex.IsMatch(Regex.Replace(text, @"[\s:._-]", ""), @"[0-9a-f]{32}", options))
                    return "";
                text = Regex.Replace(text, @"%(USERPROFILE|USERNAME)%", "[...]", options);
                foreach (string home in new[] { Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), Environment.GetEnvironmentVariable("USERPROFILE") })
                    if (!string.IsNullOrEmpty(home))
                        text = Regex.Replace(text, Regex.Escape(home).Replace(@"\\", @"[\\/]"), "[...]", options);
                foreach (string user in new[] { Environment.UserName, Environment.GetEnvironmentVariable("USERNAME") })
                    if (!string.IsNullOrEmpty(user))
                        text = Regex.Replace(text, Regex.Escape(user), "[...]", options);
                return text;
            }
            catch (Exception)
            {
                return "";
            }
        }

        // The licence key of the main executable: the game's loader hands it to the system when it asks whether the
        // executable may run. RPCS3 runs the loader (interpreter, no picture) and writes that question into its log,
        // key included; it is ended at that line - before the game itself would start - and the key is used once, here.
        // [GT6 0142] (public issue #14: "the game's executable could not be prepared (code 3)" and nothing to go by -
        // code 3 stood both for RPCS3 ending by itself and for four minutes without the line, and RPCS3's log was
        // deleted either way.) When no key comes: whether RPCS3 ended by itself (and with which exit code) or was still
        // running, what its windows on this hidden desktop say - a box nobody sees is a reason it waits - and the end of
        // its log go into setup.log first, without any line that holds an identifier or a key. While RPCS3's log
        // still grows the wait goes on past the four minutes, up to eight (a slow disc).
        // When RPCS3 refuses to boot the loader it says so in its log and then shows a "fatal error" box (rpcs3.cpp,
        // --no-gui: report_fatal_error) - on this desktop nobody sees or answers it, which was the four minutes'
        // wait; the wait ends at that line now (code 10).
        static int KeyAttempt(string tool, string args, string modeLabel, out string key, out bool ended, out bool refused, out int exitCode, out double seconds, out string windows, out string tail)
        {
            key = null;
            ended = false;
            refused = false;
            exitCode = 0;
            seconds = 0;
            windows = "";
            tail = "";
            Process process = null;
            long size = -1;
            try
            {
                process = Start(tool, args);
                Note("key: rpcs3 started mode=" + modeLabel);
                var watch = Stopwatch.StartNew();
                double grew = 0;
                while (!process.HasExited && key == null)
                {
                    string log = Log(tool);
                    Match match = Regex.Match(log, "KLIC=0x([0-9A-Fa-f]{32})");
                    if (match.Success)
                    {
                        key = match.Groups[1].Value;
                        break;
                    }
                    double now = watch.Elapsed.TotalSeconds;
                    if (log.Length != size)
                    {
                        size = log.Length;
                        grew = now;
                    }
                    if (log.IndexOf("with cli argument failed", StringComparison.Ordinal) >= 0)
                    {
                        refused = true;
                        Thread.Sleep(700);   // (its box comes up right after the line)
                        break;
                    }
                    if (now >= 480 || (now >= 240 && now - grew > 30))
                        break;
                    Thread.Sleep(100);
                }
                seconds = watch.Elapsed.TotalSeconds;
                if (key == null)
                {
                    Thread.Sleep(300);
                    string log = Log(tool);
                    if (log.Length > size)
                        size = log.Length;
                    Match match = Regex.Match(log, "KLIC=0x([0-9A-Fa-f]{32})");   // (it ended right after the line)
                    if (match.Success)
                    {
                        key = match.Groups[1].Value;
                        Note(FormatKeyLoopSummary(modeLabel, "klic", size, seconds));
                    }
                    else
                    {
                        ended = process.HasExited;
                        if (ended)
                        {
                            try
                            {
                                exitCode = process.ExitCode;
                            }
                            catch (Exception)
                            {
                            }
                        }
                        // (RPCS3 shows a fatal error from a second rpcs3.exe and ends itself: the line decides)
                        refused = refused || log.IndexOf("with cli argument failed", StringComparison.Ordinal) >= 0;
                        string loopReason = refused ? "refused" : ended ? "exited" : "timeout";
                        Note(FormatKeyLoopSummary(modeLabel, loopReason, size, seconds));
                        windows = Windows();
                        tail = Tail(log);
                    }
                }
                else
                {
                    Note(FormatKeyLoopSummary(modeLabel, "klic", size, seconds));
                }
            }
            finally
            {
                try
                {
                    if (process != null)
                    {
                        End(process);
                        process.Dispose();
                    }
                }
                finally
                {
                    RemoveToolLogs(tool);
                }
            }
            if (key != null)
                return Ok;
            if (refused)
                return NoBoot;
            if (!ended)
                return Timeout;
            return (uint)exitCode == 0xC0000135u ? ExitedNoDll : (uint)exitCode == 0xC000001Du ? ExitedCpu : Exited;
        }

        static int Key(string tool, string loader, string self, string wantedSha256)
        {
            string key, windows, tail;
            bool ended, refused;
            int exitCode;
            double seconds;
            Note("key: starting --no-gui");
            int rc = KeyAttempt(tool, "--no-gui \"" + loader + "\"", "--no-gui", out key, out ended, out refused, out exitCode, out seconds, out windows, out tail);
            Note(FormatKeyProbeSummary(key != null, rc, exitCode, seconds));
            if (key == null && ShouldRetryKeyHeadless(rc))
            {
                Note("key: --no-gui did not yield a key (rc=" + rc + ", exit=0x" + unchecked((uint)exitCode).ToString("X8") +
                     ", elapsed_s=" + seconds.ToString("0.0", CultureInfo.InvariantCulture) + "); retrying --headless");
                rc = KeyAttempt(tool, "--headless \"" + loader + "\"", "--headless", out key, out ended, out refused, out exitCode, out seconds, out windows, out tail);
                Note(FormatKeyProbeSummary(key != null, rc, exitCode, seconds));
            }
            if (key == null)
            {
                Note(refused ? "key: RPCS3 refused to boot the loader (after " + seconds.ToString("0.0", CultureInfo.InvariantCulture) + " s)"
                     : ended ? "key: RPCS3 ended by itself after " + seconds.ToString("0.0", CultureInfo.InvariantCulture) + " s, exit code 0x" + exitCode.ToString("X8") + ", before the loader asked"
                             : "key: the loader did not get as far as asking in " + seconds.ToString("0", CultureInfo.InvariantCulture) + " s; RPCS3 was still running");
                if (windows != "")
                    Note("key: RPCS3's windows: " + windows);
                if (tail != "")
                    Note("key: the end of RPCS3's log (lines with identifiers left out):\r\n" + tail);
                return rc;
            }
            Note("key: starting decrypt");
            bool made = Decrypt(tool, self, key);
            key = null;
            string elf = Path.ChangeExtension(self, ".elf");
            if (!made)
            {
                Note("key: nothing decrypted");
                return Failed;
            }
            if (Hashes.Sha256(elf) != wantedSha256)
            {
                Note("key: the decrypted executable is not the expected one");
                return WrongResult;
            }
            Note("key: executable decrypted and checked");
            return Ok;
        }
    }

    public class SetupProgress
    {
        public int Step, Steps;
        public string Title = "", Detail = "";
        public double Fraction;          // of the whole setup, 0 - 1
    }

    public class SetupFailed : Exception
    {
        public SetupFailed(string message) : base(message)
        {
        }
    }

    // The steps, in order, on a worker thread. Each one is skipped when its result is already there and right, so a
    // setup that was interrupted goes on where it stopped.
    public class SetupRunner
    {
        readonly Launcher launcher;
        volatile bool cancel;
        public event Action<SetupProgress> Progress;
        readonly SetupProgress now = new SetupProgress();
        double done, weight;             // the share of the whole that is finished / the current step's share

        public SetupRunner(Launcher launcher)
        {
            this.launcher = launcher;
        }

        public string WorkDir { get { return Path.Combine(launcher.Dir, "_setup"); } }
        string ToolDir { get { return Path.Combine(WorkDir, "rpcs3"); } }
        string DiscDir { get { return Path.Combine(launcher.GameDir, "dev_bdvd"); } }
        string UsrDir { get { return Path.Combine(launcher.TitleDir, "USRDIR"); } }
        string LogFile { get { return Path.Combine(launcher.LauncherLogsDir, "setup.log"); } }

        public void Cancel()
        {
            cancel = true;
        }

        bool Cancelled()
        {
            return cancel;
        }

        void Check()
        {
            if (cancel)
                throw new OperationCanceledException();
        }

        internal void Note(string text)
        {
            try
            {
                Directory.CreateDirectory(launcher.LauncherLogsDir);
                File.AppendAllText(LogFile, DateTime.Now.ToString("HH:mm:ss.fff") + " " + text + "\r\n");
            }
            catch (Exception)
            {
            }
        }

        void Begin(string title, double share)
        {
            Check();
            lock (sync)
            {
                done += weight;
                weight = share;
                now.Step++;
                now.Title = title;
                now.Detail = "";
                now.Fraction = done;
                stepRate = new Rate(6000);
                Note("step " + now.Step + ": " + title);
                Report(true);
            }
        }

        void At(double fraction, string detail)
        {
            lock (sync)
            {
                now.Fraction = done + weight * Math.Max(0, Math.Min(1, fraction));
                if (detail != null)
                    now.Detail = detail;
                Report(false);
            }
        }

        // The progress is written by the step's thread and (FastIo) by the ticker; both under `sync`.
        readonly object sync = new object();
        long lastReport;

        void Report()
        {
            Report(false);
        }

        void Report(bool force)
        {
            lock (sync)
            {
                long tick = Environment.TickCount;
                if (!force && now.Fraction < 1 && tick - lastReport < (fast ? 90 : 120) && tick - lastReport >= 0 && now.Detail.Length > 0)
                    return;   // not more often than the eye follows
                lastReport = tick;
                Action<SetupProgress> handler = Progress;
                if (handler != null)
                {
                    string detail = now.Detail, extra = side != null ? side() : "";
                    if (!string.IsNullOrEmpty(extra))
                        detail = detail.Length > 0 ? detail + "  ·  " + extra : extra;
                    handler(new SetupProgress { Step = now.Step, Steps = now.Steps, Title = now.Title, Detail = detail, Fraction = now.Fraction });
                }
            }
        }

        // ---- [Setup] FastIo (launcher.ini; on unless "0"): the I/O of the setup overlapped where it was serial. ----
        // The update packages download (and check themselves) from the start of the setup, beside the disc's extraction
        // and the preparation of the tool, and RPCS3 installs package N while the later ones are still coming; the disc's
        // copy reads, hashes and writes at the same time; the bar moves with bytes (several times a second) and says the
        // speed and the time left. FastIo=0 is the old order: disc, tool, firmware, all downloads, all checks, installs.
        bool fast;
        Func<string> side;                      // text for what runs beside the current step
        readonly Stopwatch clock = Stopwatch.StartNew();
        Rate stepRate = new Rate(6000);
        Thread ticker;
        volatile bool tickerStop;
        JobQueue updateQueue;
        List<UpdatePackage> updateTodo;
        Dictionary<string, string> updatePaths;
        long updateTotal, updateGot;
        readonly Rate updateRate = new Rate(8000);
        bool updateStep;                        // the update step is the current one (the ticker then draws its bar)
        int updateInstalled;
        string updatePhase = "";

        // "1.20 GB / 12.49 GB  ·  45 MB/s  ·  about 3 min left"
        string Counted(long got, long all, Rate rate)
        {
            lock (sync)
            {
                rate.Add(clock.ElapsedMilliseconds, got);
                string text = FastIo.Bytes(got) + " / " + FastIo.Bytes(all);
                double speed = rate.PerSecond;
                if (speed > 0)
                {
                    text += "  ·  " + FastIo.Speed(speed);
                    if (got < all)
                    {
                        int minutes, seconds;
                        FastIo.Split((all - got) / speed, out minutes, out seconds);
                        text += "  ·  " + L.T("약 ") + (minutes > 0 ? minutes + L.T("분 남음") : seconds + L.T("초 남음"));
                    }
                }
                return text;
            }
        }

        string UpdateDownloadText()
        {
            return Counted(Interlocked.Read(ref updateGot), updateTotal, updateRate);
        }

        void Tick()
        {
            lock (sync)
            {
                if (updateStep)
                {
                    double download = updateTotal > 0 ? Math.Min(1.0, (double)Interlocked.Read(ref updateGot) / updateTotal) : 1;
                    double installed = updateTodo != null && updateTodo.Count > 0 ? (double)updateInstalled / updateTodo.Count : 1;
                    string text = updatePhase;
                    if (updateQueue != null && !updateQueue.AllDone)
                        text += "  ·  " + L.T("받는 중") + " " + UpdateDownloadText();
                    At(0.85 * download + 0.15 * installed, text);
                    Report(true);
                }
                else if (side != null)
                    Report(true);
            }
        }

        void StartTicker()
        {
            tickerStop = false;
            ticker = new Thread(delegate()
            {
                while (!tickerStop)
                {
                    try
                    {
                        Tick();
                    }
                    catch (Exception)
                    {
                    }
                    Thread.Sleep(250);
                }
            }) { IsBackground = true };
            ticker.Start();
        }

        void StopFast()
        {
            tickerStop = true;
            side = null;
            lock (sync)
                updateStep = false;
            if (updateQueue != null)
            {
                updateQueue.Stop();
                updateQueue = null;
                Fetch.OnTimeout = null;
            }
        }

        // 4 (fast). The packages still to install go into a queue of download-and-check jobs, in install order, several
        // at a time (launcher.ini [Setup] Downloads, 6; each job is the old Fetch.ToFile with its resume, then the
        // package's own hash check - on the job's thread, so that the checks overlap too).
        void StartUpdates()
        {
            string have = InstalledVersion;
            updateTodo = SetupFacts.Updates.Where(u => string.CompareOrdinal(u.Version, have) > 0).ToList();
            updateTotal = updateTodo.Sum(u => u.Size);
            updateGot = 0;
            updateInstalled = 0;
            updatePaths = new Dictionary<string, string>();
            var jobs = new List<JobQueue.Job>();
            foreach (UpdatePackage package in updateTodo)
            {
                UpdatePackage pkg = package;
                string cachedFile = Cached(pkg.FileName), local = Path.Combine(WorkDir, "dl", pkg.FileName);
                bool fetch;
                if (cachedFile != null && new FileInfo(cachedFile).Length == pkg.Size)
                {
                    updatePaths[pkg.Version] = cachedFile;
                    updateGot += pkg.Size;
                    fetch = false;
                }
                else
                {
                    updatePaths[pkg.Version] = local;
                    if (File.Exists(local) && new FileInfo(local).Length == pkg.Size)
                    {
                        updateGot += pkg.Size;
                        fetch = false;
                    }
                    else
                    {
                        if (File.Exists(local + ".part"))
                            updateGot += Math.Min(pkg.Size, new FileInfo(local + ".part").Length);
                        fetch = true;
                    }
                }
                string path = updatePaths[pkg.Version];
                bool download = fetch;
                jobs.Add(new JobQueue.Job
                {
                    Name = pkg.Version,
                    Work = delegate(Func<bool> stop)
                    {
                        Fetch.Stage = "update " + pkg.Version;
                        if (download)
                            Fetch.ToFile(pkg.Url, path, pkg.Size, delegate(long n) { Interlocked.Add(ref updateGot, n); }, stop);
                        if (stop())
                            throw new OperationCanceledException();
                        if (!Hashes.PackageIntact(path, pkg.Sha1))
                        {
                            if (path.StartsWith(WorkDir, StringComparison.OrdinalIgnoreCase))
                                File.Delete(path);
                            throw new SetupFailed(L.T("받은 업데이트 파일이 온전하지 않습니다 (") + pkg.Version + L.T("). 다시 시작하면 그 파일만 다시 받습니다."));
                        }
                    }
                });
            }
            int workers = 6;
            if (!int.TryParse(launcher.Value("Setup", "Downloads", "6"), out workers))
                workers = 6;
            workers = Math.Max(1, Math.Min(12, workers));
            Fetch.Connections = workers + 2;
            Note("updates: " + jobs.Count + " packages, " + FastIo.Bytes(updateTotal) + ", " + FastIo.Bytes(updateGot) + " there already, " + workers + " downloads at a time");
            updateQueue = new JobQueue(jobs, workers, Cancelled);
            // ([GT6 0211]) A timeout means the server (or the line) is throttling: half as many downloads at a time from now
            // on, down to one, at most once every 15 s (the downloads that are on stop and resume by themselves).
            JobQueue queue = updateQueue;
            long lastCut = 0;
            Fetch.OnTimeout = delegate
            {
                lock (queue)
                {
                    long now = Environment.TickCount & 0x7FFFFFFF;
                    if (lastCut != 0 && now - lastCut < 15000 && now >= lastCut)
                        return;
                    lastCut = now == 0 ? 1 : now;
                }
                int left = queue.Reduce();
                if (left > 0)
                    Note("downloads: timeout seen, now " + left + " at a time");
            };
            side = delegate { return updateQueue != null && !updateQueue.AllDone ? L.T("게임 업데이트를 받는 중") + " " + UpdateDownloadText() : ""; };
            updateQueue.Start();
        }

        SetupFailed UpdateFailure(Exception failure)
        {
            var failed = failure as SetupFailed;
            if (failed != null)
                return failed;
            Note("update download failed: " + failure.GetType().Name + ": " + failure.Message);
            // (the message of a FetchFailure ends with the address that failed)
            return new SetupFailed(L.T("게임 업데이트를 받지 못했습니다: ") + failure.Message + L.T(" (인터넷 연결을 확인하고 다시 시작하면 받던 곳부터 이어집니다.)") +
                                   L.T(" 로그: logs\\launcher\\setup.log - 위 주소를 브라우저에서 열어 보면 서버 문제인지 네트워크 문제인지 알 수 있습니다."));
        }

        // 4b (fast). RPCS3's installer takes the packages in order, each as soon as it is downloaded and checked.
        void UpdatesPipelined(HiddenDesktop desktop)
        {
            PointTool(Path.Combine(launcher.GameDir, "dev_hdd0"));
            side = null;
            lock (sync)
                updateStep = true;
            for (int i = 0; i < updateTodo.Count; i++)
            {
                UpdatePackage package = updateTodo[i];
                string count = " (" + (i + 1) + " / " + updateTodo.Count + ")";
                lock (sync)
                    updatePhase = L.T("받기를 기다리는 중") + " " + package.Version + count;
                while (true)
                {
                    Check();
                    if (updateQueue.Failure != null)
                        throw UpdateFailure(updateQueue.Failure);
                    if (updateQueue.WaitFor(i, 200))
                        break;
                }
                lock (sync)
                    updatePhase = L.T("설치하는 중") + " " + package.Version + count;
                int code = Agent(desktop, "pkg " + Quote(ToolDir) + " " + Quote(updatePaths[package.Version]), 2400000);
                if (code != SetupAgent.Ok || string.CompareOrdinal(InstalledVersion, package.Version) < 0)
                    throw new SetupFailed(L.T("업데이트 ") + package.Version + L.T("을 설치하지 못했습니다 (코드 ") + code + L.T("). logs\\launcher\\setup.log를 봐 주세요."));
                lock (sync)
                    updateInstalled = i + 1;
            }
            if (updateQueue.Failure != null)
                throw UpdateFailure(updateQueue.Failure);
            if (!UpdatesReady)
                throw new SetupFailed(L.T("업데이트를 설치했지만 게임 데이터가 1.22가 아닙니다 (지금 ") + InstalledVersion + ").");
            packagePaths = updatePaths;
            lock (sync)
                updateStep = false;
            At(1, null);
        }


        static string Gb(long bytes)
        {
            return (bytes / 1073741824.0).ToString("0.0") + " GB";
        }

        // What is there already. (The data file was checked against its hash when it was copied; a folder copied off a
        // disc may lack PS3_DISC.SFB and PS3LOGO.DAT.)
        public bool DiscReady
        {
            get
            {
                string volume = Path.Combine(DiscDir, "PS3_GAME", "USRDIR", "GT.VOL");
                return File.Exists(volume) && new FileInfo(volume).Length == SetupFacts.VolumeSize && File.Exists(Path.Combine(DiscDir, "PS3_GAME", "PARAM.SFO"));
            }
        }

        // [GT6 0142] (public issue #14.) The disc folder's mark. The game does not open PS3_DISC.SFB and a folder copied
        // off a disc may lack it (so step 1 lets it be missing) - but step 5 runs the game's loader in RPCS3, the loader
        // is a disc game's update, and RPCS3 takes game\dev_bdvd for its disc only with a PS3_DISC.SFB that begins
        // with ".SFB" (System.cpp: "Booting patch data" -> IsValidSfb); without one the boot is refused, RPCS3 shows a
        // box nobody sees and the step ended as "code 3" after four minutes. So a missing (or broken) one is written
        // here: the usual 0x600 bytes with the two entries of a disc's own file (HYBRID_FLAG, TITLE_ID). A good one is
        // left alone.
        internal static byte[] DiscMark()
        {
            var b = new byte[0x600];
            Action<int, string> text = delegate(int at, string s) { Encoding.ASCII.GetBytes(s).CopyTo(b, at); };
            Action<int, uint> number = delegate(int at, uint v) { b[at] = (byte)(v >> 24); b[at + 1] = (byte)(v >> 16); b[at + 2] = (byte)(v >> 8); b[at + 3] = (byte)v; };
            text(0, ".SFB");
            number(4, 0x00010000);
            text(0x20, "HYBRID_FLAG");
            number(0x30, 0x200);
            number(0x34, 0x20);
            text(0x40, "TITLE_ID");
            number(0x50, 0x220);
            number(0x54, 0x10);
            text(0x200, "g");
            text(0x220, GameFiles.TitleId.Substring(0, 4) + "-" + GameFiles.TitleId.Substring(4));
            return b;
        }

        internal static bool DiscMarkGood(string file)
        {
            try
            {
                using (var f = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
                {
                    var head = new byte[4];
                    return f.Read(head, 0, 4) == 4 && head[0] == '.' && head[1] == 'S' && head[2] == 'F' && head[3] == 'B';
                }
            }
            catch (IOException)
            {
                return false;
            }
            catch (UnauthorizedAccessException)
            {
                return false;
            }
        }

        void EnsureDiscMark()
        {
            string mark = Path.Combine(DiscDir, "PS3_DISC.SFB");
            if (DiscMarkGood(mark))
                return;
            bool was = File.Exists(mark);
            if (was)
                File.SetAttributes(mark, FileAttributes.Normal);   // (a file copied off a disc is often read-only)
            File.WriteAllBytes(mark, DiscMark());
            Note("disc: game\\dev_bdvd\\PS3_DISC.SFB " + (was ? "was not a disc's mark" : "was missing") + " - a stand-in is written (RPCS3 needs it to run the game's loader)");
        }

        public string InstalledVersion { get { return Sfo.Get(Sfo.Read(Path.Combine(launcher.TitleDir, "PARAM.SFO")), "APP_VER"); } }

        // The updates are in when the data says 1.22 and the 1.22 executable is there (in the patch folder the packages
        // leave, or in its final place once the game has merged them).
        public bool UpdatesReady
        {
            get
            {
                if (InstalledVersion != GameFiles.Version)
                    return false;
                string final = Path.Combine(UsrDir, "EMAIN.SELF"), patch = Path.Combine(UsrDir, SetupFacts.FinalSelf);
                return File.Exists(patch) || (File.Exists(final) && new FileInfo(final).Length == 9209104);
            }
        }

        public bool ExecutableReady { get { return File.Exists(launcher.Elf) && new FileInfo(launcher.Elf).Length == 23787792 && Hashes.Sha256(launcher.Elf) == SetupFacts.ElfSha256; } }

        public bool ModuleReady
        {
            get
            {
                string image = Path.Combine(launcher.GameDir, "firmware", "libsre_image.bin");
                return File.Exists(image) && Hashes.Sha256(image) == SetupFacts.LibsreImageSha256 && File.Exists(Path.Combine(launcher.GameDir, "firmware", "libsre.prx"));
            }
        }

        // The folders the update packages leave for the game to merge on its first start.
        public string[] PatchFolders
        {
            get
            {
                try
                {
                    return Directory.Exists(UsrDir) ? Directory.GetDirectories(UsrDir, "TPPS-*") : new string[0];
                }
                catch (Exception)
                {
                    return new string[0];
                }
            }
        }

        // The game's own installation is still to run (or to finish): the patch folders, their list (USRDIR\update.txt) or
        // the game's own mark of an installation under way (USRDIR\UPDATING, the last thing it removes when done).
        public bool InstallPending
        {
            get { return PatchFolders.Length > 0 || File.Exists(Path.Combine(UsrDir, "update.txt")) || File.Exists(Path.Combine(UsrDir, "UPDATING")); }
        }

        public bool Complete { get { return DiscReady && UpdatesReady && ExecutableReady && ModuleReady && !InstallPending; } }

        // Whether the play button has to wait for the setup: files missing, or the game's own installation not done
        // (the game would run it in its window and not come back from its restart).
        public static bool Needed(Launcher launcher)
        {
            return !GameFiles.Check(launcher).Ready || new SetupRunner(launcher).InstallPending;
        }

        // Free space needed on the launcher's drive for what is still to do (the temporary files included).
        public long SpaceNeeded
        {
            get
            {
                long need = 0;
                if (!DiscReady)
                    need += SetupFacts.VolumeSize;
                if (!UpdatesReady)
                    need += SetupFacts.UpdatesSize + 12L * 1073741824;      // the packages, and what they install
                if (PatchFolders.Length > 0 || !UpdatesReady)
                    need += 4L * 1073741824;                                 // the game's merge works beside its data
                return need + 1073741824;
            }
        }

        public long SpaceFree
        {
            get
            {
                try
                {
                    return new DriveInfo(Path.GetPathRoot(Path.GetFullPath(launcher.Dir))).AvailableFreeSpace;
                }
                catch (Exception)
                {
                    return long.MaxValue;
                }
            }
        }

        // A folder that may hold the downloads already (launcher.ini [Setup] Cache, for tests): its files and those of
        // its folders one level down.
        string cache;
        Dictionary<string, string> cached;

        string Cached(string fileName)
        {
            if (cached == null)
            {
                cached = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                try
                {
                    if (!string.IsNullOrEmpty(cache) && Directory.Exists(cache))
                        foreach (string dir in new[] { cache }.Concat(Directory.GetDirectories(cache)))
                            foreach (string file in Directory.GetFiles(dir))
                                if (!cached.ContainsKey(Path.GetFileName(file)))
                                    cached[Path.GetFileName(file)] = file;
                }
                catch (Exception)
                {
                }
            }
            string path;
            return cached.TryGetValue(fileName, out path) ? path : null;
        }

        // Everything. Throws SetupFailed with words for the user, or OperationCanceledException.
        public void Run(GameSource source)
        {
            cancel = false;
            done = weight = 0;
            now.Step = 0;
            cache = launcher.Value("Setup", "Cache", "");
            cached = null;
            bool needDisc = !DiscReady, needUpdates = !UpdatesReady, needExe = !ExecutableReady, needModule = !ModuleReady;
            bool needTool = needUpdates || needExe || needModule, gameInstall = needUpdates || InstallPending;
            fast = launcher.Value("Setup", "FastIo", "1") != "0";
            Fetch.Fast = fast;
            Fetch.Log = Note;   // ([GT6 0211]) every failed try of a download, with its address, goes into setup.log
            Fetch.OnTimeout = null;
            Fetch.Stage = "setup";
            now.Steps = (needDisc ? 1 : 0) + (needTool ? 2 : 0) + (needUpdates ? (fast ? 1 : 2) : 0) + (needExe ? 1 : 0) + (needModule ? 1 : 0) + (needTool ? 1 : 0) + (gameInstall ? 1 : 0);
            Note("setup starts: fastio " + fast + ", disc " + needDisc + ", updates " + needUpdates + " (installed " + InstalledVersion + "), executable " + needExe + ", module " + needModule +
                 ", patch folders " + PatchFolders.Length + ", cache '" + cache + "'");
            if (needDisc && (source == null || !source.Usable))
                throw new SetupFailed(L.T("게임 디스크(ISO 또는 폴더)를 먼저 골라 주세요."));
            if (SpaceFree < SpaceNeeded)
                throw new SetupFailed(L.T("디스크 공간이 부족합니다. 필요: ") + Gb(SpaceNeeded) + L.T(", 남은 공간: ") + Gb(SpaceFree));
            // ([GT6 0167]) before 12.5 GB of downloads: the game itself would stop at its first start on this CPU
            string cpuLacks = Cpu.Missing();
            Note("cpu: " + Cpu.Name() + (cpuLacks != null ? " - lacks " + cpuLacks : " - has what the game needs"));
            if (cpuLacks != null)
                throw new SetupFailed(L.T("이 PC의 CPU에는 게임에 필요한 명령이 없습니다: ") + cpuLacks + L.T(". 이 포트는 AVX2가 있는 CPU가 필요합니다 - 인텔 코어 4세대(2013년, Haswell) 이후 또는 AMD 라이젠 이후입니다. 펜티엄 · 셀러론 · 아톰에는 없는 모델이 많습니다."));
            // the shares of the whole (they add up to 1 whatever is skipped)
            double total = (needDisc ? 14 : 0) + (needTool ? 3 : 0) + (needUpdates ? 40 : 0) + (needExe ? 1 : 0) + (needModule ? 1 : 0) + (needTool ? 1 : 0) + (gameInstall ? 40 : 0);
            if (total <= 0)
                total = 1;
            try
            {
                if (fast)
                {
                    StartTicker();
                    if (needUpdates)
                        StartUpdates();   // the downloads begin now and run beside the disc's extraction and the tool's preparation
                }
                if (needDisc)
                {
                    Begin(L.T("디스크의 게임 파일을 꺼내는 중"), 14 / total);
                    Disc(source);
                }
                if (needTool)
                {
                    using (var desktop = new HiddenDesktop())
                    {
                        Begin(L.T("설치 도구를 준비하는 중"), 1 / total);
                        Tool();
                        Begin(L.T("시스템 파일을 준비하는 중"), 2 / total);
                        Firmware(desktop);
                        if (needUpdates && fast)
                        {
                            Begin(L.T("게임 업데이트를 받아 설치하는 중"), 40 / total);
                            UpdatesPipelined(desktop);
                        }
                        else if (needUpdates)
                        {
                            Begin(L.T("게임 업데이트를 받는 중"), 34 / total);
                            List<UpdatePackage> packages = Download();
                            Begin(L.T("게임 업데이트를 설치하는 중"), 6 / total);
                            Install(desktop, packages);
                        }
                        if (needExe)
                        {
                            Begin(L.T("게임 실행 파일을 준비하는 중"), 1 / total);
                            Executable(desktop);
                        }
                        if (needModule)
                        {
                            Begin(L.T("시스템 모듈을 준비하는 중"), 1 / total);
                            Module(desktop);
                        }
                        Begin(L.T("임시 파일을 지우는 중"), 1 / total);
                        CleanUp();
                    }
                }
                if (gameInstall)
                {
                    Begin(L.T("게임 데이터를 합치는 중 (게임의 첫 설치 단계)"), 40 / total);
                    GameInstall();
                }
                done += weight;
                weight = 0;
                now.Title = L.T("설치가 끝났습니다");
                now.Detail = "";
                now.Fraction = 1;
                Note("setup complete");
                Report();
            }
            catch (OperationCanceledException)
            {
                Note("cancelled");
                throw;
            }
            catch (SetupFailed error)
            {
                Note("FAILED: " + error.Message);
                throw;
            }
            catch (Exception error)
            {
                Note("FAILED: " + error);
                throw new SetupFailed(now.Title + L.T(" 단계에서 실패했습니다: ") + error.Message);
            }
            finally
            {
                StopFast();
            }
        }

        // 1. The disc's files into game\dev_bdvd (straight out of the image, nothing mounted); the data file is checked
        // against its hash while it is copied.
        void Disc(GameSource source)
        {
            Directory.CreateDirectory(DiscDir);
            List<IsoFile> files = source.IsIso ? Iso9660.List(source.Path) : null;
            var todo = new List<KeyValuePair<string, long>>();   // name below the disc's root, size
            long total = 0, copied = 0;
            foreach (string name in SetupFacts.DiscFiles)
            {
                long size;
                if (files != null)
                {
                    IsoFile file = Iso9660.Find(files, name);
                    if (file == null)
                        throw new SetupFailed(L.T("디스크 이미지에 이 파일이 없습니다: ") + name);
                    size = file.Size;
                }
                else
                {
                    string from = Path.Combine(source.Path, name.Replace('/', '\\'));
                    if (!File.Exists(from))
                    {
                        if (name == "PS3_DISC.SFB" || name.EndsWith("PS3LOGO.DAT"))
                            continue;   // a folder copied off a disc may lack them; the game does not open them
                        throw new SetupFailed(L.T("디스크 폴더에 이 파일이 없습니다: ") + name);
                    }
                    size = new FileInfo(from).Length;
                }
                string target = Path.Combine(DiscDir, name.Replace('/', '\\'));
                if (File.Exists(target) && new FileInfo(target).Length == size)
                    continue;
                todo.Add(new KeyValuePair<string, long>(name, size));
                total += size;
            }
            var buffer = new byte[fast ? 16 : 4 << 20];   // (the old loop's; the overlapped copy has its own blocks)
            using (Stream iso = files == null ? null : new FileStream(source.Path, FileMode.Open, FileAccess.Read, FileShare.Read, fast ? 1 << 16 : 1 << 20, FileOptions.SequentialScan))
            {
                foreach (KeyValuePair<string, long> item in todo)
                {
                    string name = item.Key, target = Path.Combine(DiscDir, name.Replace('/', '\\'));
                    bool volume = name.EndsWith("GT.VOL", StringComparison.OrdinalIgnoreCase);
                    Stream from = iso;
                    if (files != null)
                        iso.Seek(Iso9660.Find(files, name).Offset, SeekOrigin.Begin);
                    else
                        from = new FileStream(Path.Combine(source.Path, name.Replace('/', '\\')), FileMode.Open, FileAccess.Read, FileShare.Read, fast ? 1 << 16 : 1 << 20, FileOptions.SequentialScan);
                    Directory.CreateDirectory(Path.GetDirectoryName(target));
                    bool right = true;
                    try
                    {
                        using (var hash = new SHA256Cng())
                        using (var to = new FileStream(target + ".part", FileMode.Create, FileAccess.Write, FileShare.None, fast ? 1 << 16 : 1 << 20))
                        {
                            long left = item.Value;
                            if (fast)
                            {
                                // reading, hashing and writing at the same time (FastIo.Copy); the .part file gets its size at once
                                to.SetLength(item.Value);
                                try
                                {
                                    FastIo.Copy(from, to, item.Value, volume ? hash : null, delegate(long n)
                                    {
                                        copied += n;
                                        At((double)copied / Math.Max(1, total), Counted(copied, total, stepRate));
                                    }, Cancelled);
                                }
                                catch (EndOfStreamException)
                                {
                                    throw new SetupFailed(L.T("디스크를 끝까지 읽지 못했습니다 (파일이 온전하지 않습니다)."));
                                }
                                left = 0;
                            }
                            while (left > 0)
                            {
                                Check();
                                int n = from.Read(buffer, 0, (int)Math.Min(buffer.Length, left));
                                if (n <= 0)
                                    throw new SetupFailed(L.T("디스크를 끝까지 읽지 못했습니다 (파일이 온전하지 않습니다)."));
                                if (volume)
                                    hash.TransformBlock(buffer, 0, n, null, 0);
                                to.Write(buffer, 0, n);
                                left -= n;
                                copied += n;
                                At((double)copied / Math.Max(1, total), Gb(copied) + " / " + Gb(total));
                            }
                            if (volume)
                            {
                                hash.TransformFinalBlock(buffer, 0, 0);
                                right = Hashes.Hex(hash.Hash) == SetupFacts.VolumeSha256;
                            }
                        }
                    }
                    finally
                    {
                        if (files == null)
                            from.Dispose();
                    }
                    if (!right)
                    {
                        File.Delete(target + ".part");
                        Note("disc: GT.VOL has other bytes than the expected file");
                        throw new SetupFailed(L.T("디스크의 데이터 파일(GT.VOL)이 기대한 파일과 다릅니다. 이미지가 손상되었거나, 암호화된 채로 덤프한 이미지입니다."));
                    }
                    if (File.Exists(target))
                        File.Delete(target);
                    File.Move(target + ".part", target);
                }
            }
            if (!DiscReady)
                throw new SetupFailed(L.T("디스크의 파일을 다 꺼내지 못했습니다."));
        }

        // 2. RPCS3 into _setup\rpcs3, with settings that keep it silent and small.
        void Tool()
        {
            string exe = Path.Combine(ToolDir, "rpcs3.exe");
            if (!File.Exists(exe))
            {
                string name = SetupFacts.ToolUrl.Substring(SetupFacts.ToolUrl.LastIndexOf('/') + 1);
                string archive = Cached(name);
                if (archive == null)
                {
                    archive = Path.Combine(WorkDir, "dl", name);
                    if (!File.Exists(archive))
                    {
                        long got = 0;
                        Fetch.Stage = "tool";
                        Fetch.ToFile(SetupFacts.ToolUrl, archive, SetupFacts.ToolSize, delegate(long n)
                        {
                            got += n;
                            At(0.8 * got / SetupFacts.ToolSize, null);
                        }, Cancelled);
                    }
                }
                if (Hashes.Sha256(archive) != SetupFacts.ToolSha256)
                {
                    if (archive.StartsWith(WorkDir, StringComparison.OrdinalIgnoreCase))
                        File.Delete(archive);
                    throw new SetupFailed(L.T("받은 설치 도구 파일이 온전하지 않습니다. 다시 시도해 주세요."));
                }
                At(0.85, null);
                if (Directory.Exists(ToolDir))
                    Directory.Delete(ToolDir, true);
                Directory.CreateDirectory(ToolDir);
                // Windows' own tar reads the archive where it can (bsdtar: Windows 11 reads 7z). The tar of Windows 10 has no
                // 7z reader - the setup stopped there on a fully updated Windows 10 (issue 1 of the public repository) -:
                // there, and wherever tar fails, the launcher's own reader (SevenZip.cs) unpacks the same files.
                string tar = Path.Combine(Environment.SystemDirectory, "tar.exe");
                var info = new ProcessStartInfo(tar, "-xf \"" + archive + "\" -C \"" + ToolDir + "\"") { UseShellExecute = false, CreateNoWindow = true };
                bool extracted = false;
                if (File.Exists(tar))
                    using (Process p = Process.Start(info))
                    {
                        if (!p.WaitForExit(300000))
                        {
                            try
                            {
                                p.Kill();
                            }
                            catch (Exception)
                            {
                            }
                            p.WaitForExit(10000);
                        }
                        extracted = p.HasExited && p.ExitCode == 0 && File.Exists(exe);
                        if (!extracted)
                            Note("tool: tar did not unpack the archive" + (p.HasExited ? " (exit code " + p.ExitCode + ")" : ""));
                    }
                else
                    Note("tool: this Windows has no tar.exe");
                if (!extracted)
                    UnpackOwn(archive);
            }
            Directory.CreateDirectory(Path.Combine(ToolDir, "GuiConfigs"));
            File.WriteAllText(Path.Combine(ToolDir, "GuiConfigs", "CurrentSettings.ini"),
                "[main_window]\r\ninfoBoxEnabledWelcome=false\r\ninfoBoxEnabledInstallPKG=false\r\ninfoBoxEnabledInstallPUP=false\r\nconfirmationBoxBootGame=false\r\nconfirmationBoxExitGame=false\r\n\r\n[Meta]\r\ncheckUpdateStart=false\r\n");
            Directory.CreateDirectory(Path.Combine(ToolDir, "config"));
            // RPCS3 opens log\RPCS3.log before it makes its folders: without this one its first run has no log, and the
            // log is how the agent sees each job finish.
            Directory.CreateDirectory(Path.Combine(ToolDir, "log"));
            PointTool(Path.Combine(launcher.GameDir, "dev_hdd0"));
            At(1, null);
        }

        // The launcher's own 7z reader (SevenZip.cs). It unpacks beside the target folder and renames it when everything is
        // there, so that a setup that is stopped half way never leaves a folder that has rpcs3.exe but not the rest.
        void UnpackOwn(string archive)
        {
            string part = ToolDir + ".part";
            try
            {
                if (Directory.Exists(ToolDir))
                    Directory.Delete(ToolDir, true);   // what a tar that failed half way left
                if (Directory.Exists(part))
                    Directory.Delete(part, true);
                int files = SevenZip.Extract(archive, part, delegate(long bytes, long all)
                {
                    At(0.85 + 0.14 * bytes / Math.Max(1, all), null);
                }, Cancelled);
                if (!File.Exists(Path.Combine(part, "rpcs3.exe")))
                    throw new InvalidDataException("rpcs3.exe is not in the archive");
                Directory.Move(part, ToolDir);
                Note("tool: " + files + " files unpacked by the launcher's own 7z reader");
            }
            catch (OperationCanceledException)
            {
                throw;
            }
            catch (Exception ex)
            {
                Note("tool: the launcher's own 7z reader failed: " + ex);
                throw new SetupFailed(L.T("설치 도구의 압축을 풀지 못했습니다") + ": " + ex.Message);
            }
            finally
            {
                try
                {
                    if (Directory.Exists(part))
                        Directory.Delete(part, true);
                }
                catch (Exception)
                {
                }
            }
        }

        static string YamlPath(string path)
        {
            return "\"" + path.Replace('\\', '/').TrimEnd('/') + "/\"";
        }

        // Which folder is the tool's hard disc (config\vfs.yml: that line changed, the others kept), and where the disc
        // is (config\games.yml).
        void PointTool(string hdd0)
        {
            Directory.CreateDirectory(hdd0);
            string vfs = Path.Combine(ToolDir, "config", "vfs.yml"), line = "/dev_hdd0/: " + YamlPath(hdd0);
            string text = File.Exists(vfs) ? File.ReadAllText(vfs) : "";
            var entry = new Regex(@"(?m)^/dev_hdd0/:[^\r\n]*");
            text = entry.IsMatch(text) ? entry.Replace(text, line.Replace("$", "$$"), 1) : line + "\n" + text;
            File.WriteAllText(vfs, text);
            File.WriteAllText(Path.Combine(ToolDir, "config", "games.yml"), GameFiles.TitleId + ": " + YamlPath(DiscDir) + "\n");
        }

        // The tool's settings for the moment it runs the game's loader: interpreters (nothing is compiled), no picture,
        // no sound. RPCS3 writes its own full settings file the first time it runs; the four lines are changed in it.
        void QuietTool()
        {
            string file = Path.Combine(ToolDir, "config", "config.yml");
            if (!File.Exists(file))
                return;
            string text = File.ReadAllText(file);
            text = Regex.Replace(text, @"(?m)^  PPU Decoder: .*$", "  PPU Decoder: Interpreter (static)");
            text = Regex.Replace(text, @"(?m)^  SPU Decoder: .*$", "  SPU Decoder: Interpreter (static)");
            text = Regex.Replace(text, @"(?m)^(Video:\r?\n  Renderer: ).*$", "${1}\"Null\"");
            text = Regex.Replace(text, @"(?m)^(Audio:\r?\n  Renderer: ).*$", "${1}\"Null\"");
            File.WriteAllText(file, text);
        }

        int Agent(HiddenDesktop desktop, string arguments, int timeoutMs)
        {
            string exe = Process.GetCurrentProcess().MainModule.FileName;
            int code = desktop.Run(exe, "--setup-agent " + arguments, launcher.Dir, timeoutMs, Cancelled);
            EndTool();
            if (code == HiddenDesktop.Cancelled)
                throw new OperationCanceledException();
            return code;
        }

        // No RPCS3 of ours is left behind (the agent ends it; this is for an agent that was ended itself).
        void EndTool()
        {
            try
            {
                foreach (Process p in Process.GetProcessesByName("rpcs3"))
                {
                    try
                    {
                        if (p.MainModule.FileName.StartsWith(ToolDir, StringComparison.OrdinalIgnoreCase))
                        {
                            p.Kill();
                            p.WaitForExit(3000);
                        }
                    }
                    catch (Exception)
                    {
                    }
                }
            }
            catch (Exception)
            {
            }
        }

        static string Quote(string path)
        {
            return "\"" + path.TrimEnd('\\') + "\"";
        }

        // 3. The firmware into the tool (it needs it to run the game's loader, and libsre comes out of it).
        void Firmware(HiddenDesktop desktop)
        {
            if (SetupAgent.FirmwareFilesPresent(ToolDir))
            {
                At(1, null);
                return;
            }
            string pup = Cached("PS3UPDAT.PUP");
            if (pup != null && (new FileInfo(pup).Length != SetupFacts.FirmwareSize || Hashes.Sha256(pup) != SetupFacts.FirmwareSha256))
                pup = null;
            if (pup == null)
            {
                pup = Path.Combine(WorkDir, "dl", "PS3UPDAT.PUP");
                if (!File.Exists(pup) || new FileInfo(pup).Length != SetupFacts.FirmwareSize)
                {
                    long got = 0;
                    Action<long> progress = delegate(long n)
                    {
                        got += n;
                        At(0.8 * got / SetupFacts.FirmwareSize, Gb(got) + " / " + Gb(SetupFacts.FirmwareSize));
                    };
                    try
                    {
                        Fetch.Stage = "firmware";
                        Fetch.ToFile(SetupFacts.FirmwareUrl, pup, SetupFacts.FirmwareSize, progress, Cancelled);
                    }
                    catch (OperationCanceledException)
                    {
                        throw;
                    }
                    catch (Exception)
                    {
                        // Sony moved the file: its own list says where the current one is.
                        Fetch.Stage = "firmware list";
                        Match current = Regex.Match(Fetch.Text(SetupFacts.FirmwareList), @"CDN=(http[^;]+PS3UPDAT\.PUP)");
                        if (!current.Success)
                            throw new SetupFailed(L.T("PS3 시스템 소프트웨어를 받지 못했습니다 (소니 서버의 목록에서 주소를 찾지 못함)."));
                        got = 0;
                        Fetch.ToFile(current.Groups[1].Value, pup, 0, progress, Cancelled);
                    }
                }
            }
            At(0.85, L.T("설치하는 중"));
            int code = Agent(desktop, "fw " + Quote(ToolDir) + " " + Quote(pup), 900000);
            if (code != SetupAgent.Ok || !SetupAgent.FirmwareFilesPresent(ToolDir))
                throw new SetupFailed(L.T("PS3 시스템 소프트웨어를 설치하지 못했습니다 (코드 ") + code + L.T("). logs\\launcher\\setup.log를 봐 주세요."));
            QuietTool();
            At(1, null);
        }

        // 4a. The update packages still to install, downloaded (four at a time; each checks itself).
        List<UpdatePackage> Download()
        {
            string have = InstalledVersion;
            List<UpdatePackage> todo = SetupFacts.Updates.Where(u => string.CompareOrdinal(u.Version, have) > 0).ToList();
            long total = todo.Sum(u => u.Size), got = 0;
            var paths = new Dictionary<string, string>();
            var queue = new Queue<UpdatePackage>();
            foreach (UpdatePackage package in todo)
            {
                string cached = Cached(package.FileName);
                if (cached != null && new FileInfo(cached).Length == package.Size)
                {
                    paths[package.Version] = cached;
                    got += package.Size;
                    continue;
                }
                string local = Path.Combine(WorkDir, "dl", package.FileName);
                paths[package.Version] = local;
                if (File.Exists(local) && new FileInfo(local).Length == package.Size)
                    got += package.Size;
                else
                {
                    if (File.Exists(local + ".part"))
                        got += Math.Min(package.Size, new FileInfo(local + ".part").Length);
                    queue.Enqueue(package);
                }
            }
            At((double)got / Math.Max(1, total), Gb(got) + " / " + Gb(total));
            Exception failure = null;
            object gate = new object();
            var workers = new List<Thread>();
            for (int i = 0; i < 4; i++)
            {
                var worker = new Thread(delegate()
                {
                    while (true)
                    {
                        UpdatePackage package;
                        lock (gate)
                        {
                            if (queue.Count == 0 || failure != null || cancel)
                                return;
                            package = queue.Dequeue();
                        }
                        try
                        {
                            Fetch.Stage = "update " + package.Version;
                            Fetch.ToFile(package.Url, paths[package.Version], package.Size, delegate(long n)
                            {
                                lock (gate)
                                {
                                    got += n;
                                    At((double)got / Math.Max(1, total), Gb(got) + " / " + Gb(total));
                                }
                            }, Cancelled);
                        }
                        catch (Exception error)
                        {
                            lock (gate)
                                if (failure == null)
                                    failure = error;
                        }
                    }
                }) { IsBackground = true };
                workers.Add(worker);
                worker.Start();
            }
            foreach (Thread worker in workers)
                worker.Join();
            Check();
            if (failure != null)
                throw new SetupFailed(L.T("게임 업데이트를 받지 못했습니다: ") + failure.Message + L.T(" (인터넷 연결을 확인하고 다시 시작하면 받던 곳부터 이어집니다.)"));
            At(1, L.T("받은 파일을 검사하는 중"));
            foreach (UpdatePackage package in todo)
            {
                Check();
                if (!Hashes.PackageIntact(paths[package.Version], package.Sha1))
                {
                    if (paths[package.Version].StartsWith(WorkDir, StringComparison.OrdinalIgnoreCase))
                        File.Delete(paths[package.Version]);
                    throw new SetupFailed(L.T("받은 업데이트 파일이 온전하지 않습니다 (") + package.Version + L.T("). 다시 시작하면 그 파일만 다시 받습니다."));
                }
            }
            packagePaths = paths;
            return todo;
        }

        Dictionary<string, string> packagePaths = new Dictionary<string, string>();

        // 4b. Installed in order by RPCS3's own installer, straight into game\dev_hdd0.
        void Install(HiddenDesktop desktop, List<UpdatePackage> packages)
        {
            PointTool(Path.Combine(launcher.GameDir, "dev_hdd0"));
            for (int i = 0; i < packages.Count; i++)
            {
                Check();
                UpdatePackage package = packages[i];
                At((double)i / packages.Count, package.Version + "  (" + (i + 1) + " / " + packages.Count + ")");
                int code = Agent(desktop, "pkg " + Quote(ToolDir) + " " + Quote(packagePaths[package.Version]), 2400000);
                if (code != SetupAgent.Ok || string.CompareOrdinal(InstalledVersion, package.Version) < 0)
                    throw new SetupFailed(L.T("업데이트 ") + package.Version + L.T("을 설치하지 못했습니다 (코드 ") + code + L.T("). logs\\launcher\\setup.log를 봐 주세요."));
            }
            if (!UpdatesReady)
                throw new SetupFailed(L.T("업데이트를 설치했지만 게임 데이터가 1.22가 아닙니다 (지금 ") + InstalledVersion + ").");
            At(1, null);
        }

        // 5. game\EMAIN.ELF: the 1.22 executable (in the last patch folder, or already in its final place), decrypted.
        void Executable(HiddenDesktop desktop)
        {
            string self = Path.Combine(UsrDir, SetupFacts.FinalSelf);
            if (!File.Exists(self))
                self = Path.Combine(UsrDir, "EMAIN.SELF");
            string loader = Path.Combine(UsrDir, "EBOOT.BIN");
            if (!File.Exists(self) || !File.Exists(loader) || Hashes.Sha256(self) != SetupFacts.SelfSha256)
                throw new SetupFailed(L.T("1.22의 게임 실행 파일(EMAIN.SELF)을 찾지 못했거나 기대한 파일이 아닙니다."));
            // The loader runs on a tiny hard disc of its own, so that nothing can reach the game data from it.
            string small = Path.Combine(WorkDir, "stage"), title = Path.Combine(small, "dev_hdd0", "game", GameFiles.TitleId);
            if (Directory.Exists(small))
                Directory.Delete(small, true);
            Directory.CreateDirectory(Path.Combine(title, "USRDIR"));
            Directory.CreateDirectory(Path.Combine(small, "work"));
            File.Copy(Path.Combine(launcher.TitleDir, "PARAM.SFO"), Path.Combine(title, "PARAM.SFO"));
            if (File.Exists(Path.Combine(launcher.TitleDir, "ICON0.PNG")))
                File.Copy(Path.Combine(launcher.TitleDir, "ICON0.PNG"), Path.Combine(title, "ICON0.PNG"));
            File.Copy(loader, Path.Combine(title, "USRDIR", "EBOOT.BIN"));
            File.Copy(self, Path.Combine(title, "USRDIR", "EMAIN.SELF"));
            File.Copy(self, Path.Combine(small, "work", "EMAIN.SELF"));
            At(0.3, null);
            QuietTool();
            EnsureDiscMark();   // ([GT6 0142] RPCS3 boots the loader only with the disc folder marked as a disc)
            PointTool(Path.Combine(small, "dev_hdd0"));
            int code;
            try
            {
                code = Agent(desktop, "key " + Quote(ToolDir) + " " + Quote(Path.Combine(title, "USRDIR", "EBOOT.BIN")) + " " + Quote(Path.Combine(small, "work", "EMAIN.SELF")) + " " + SetupFacts.ElfSha256, 600000);
            }
            finally
            {
                PointTool(Path.Combine(launcher.GameDir, "dev_hdd0"));
            }
            string elf = Path.Combine(small, "work", "EMAIN.elf");
            string executableFailure = SetupAgent.ExecutableFailure(code, elf, SetupFacts.ElfSha256);
            if (executableFailure != null)
            {
                Note("executable: " + executableFailure);
                // ([GT6 0142] what is known of the reason, in words; the rest is in setup.log - see SetupAgent.Key)
                string why = code == SetupAgent.ExitedNoDll ? L.T(" 설치 도구(RPCS3)가 필요한 DLL이 없어 시작하지 못했습니다. 대개 Microsoft Visual C++ 2015-2022 재배포 패키지(x64)가 없을 때입니다 - 설치한 뒤 다시 해 주세요.")
                           : code == SetupAgent.ExitedCpu ? L.T(" 설치 도구(RPCS3)가 이 PC의 CPU에서 실행되지 않았습니다 (필요한 명령이 없습니다).")
                           : code == SetupAgent.NoBoot ? L.T(" 설치 도구(RPCS3)가 게임 로더의 부팅을 거부했습니다. RPCS3가 댄 이유를 setup.log에 적었습니다.")
                           : code == SetupAgent.Exited ? L.T(" 설치 도구(RPCS3)가 게임 로더를 실행하다가 스스로 종료했습니다. 종료 코드와 그 로그의 끝을 setup.log에 적었습니다.")
                           : code == SetupAgent.Timeout ? L.T(" 설치 도구(RPCS3)가 게임 로더를 제시간에 실행하지 못했습니다. 그때 떠 있던 창과 그 로그의 끝을 setup.log에 적었습니다.")
                           : code == SetupAgent.Ok ? L.T(" 설치 도우미가 실행 파일을 만들지 못한 채 코드 0으로 종료되었습니다. Wine 호환 환경이나 외부 보안 프로그램 간섭일 수 있습니다.") : "";
                throw new SetupFailed(L.T("게임 실행 파일을 준비하지 못했습니다 (") + executableFailure + L.T("). logs\\launcher\\setup.log를 봐 주세요.") + why);
            }
            Directory.CreateDirectory(launcher.GameDir);
            File.Copy(elf, launcher.Elf, true);
            Directory.Delete(small, true);
            At(1, null);
        }

        // 6. game\firmware: libsre decrypted, and as the exe loads it (placed at its address, relocations applied).
        void Module(HiddenDesktop desktop)
        {
            string from = Path.Combine(ToolDir, "dev_flash", "sys", "external", "libsre.sprx");
            string work = Path.Combine(WorkDir, "module");
            if (Directory.Exists(work))
                Directory.Delete(work, true);
            Directory.CreateDirectory(work);
            string sprx = Path.Combine(work, "libsre.sprx"), prx = Path.Combine(work, "libsre.prx");
            File.Copy(from, sprx);
            int code = Agent(desktop, "dec " + Quote(ToolDir) + " " + Quote(sprx), 300000);
            if (code != SetupAgent.Ok || !File.Exists(prx))
                throw new SetupFailed(L.T("시스템 모듈을 준비하지 못했습니다 (코드 ") + code + ").");
            if (Hashes.Sha256(prx) != SetupFacts.LibsreSha256)
                throw new SetupFailed(L.T("받은 PS3 시스템 소프트웨어의 모듈이 이 포트가 쓰는 것(4.93)과 다릅니다. 런처의 새 버전이 필요합니다."));
            byte[] image = Prx.Relocate(File.ReadAllBytes(prx), SetupFacts.LibsreBase);
            if (Hashes.Sha256(image) != SetupFacts.LibsreImageSha256)
                throw new SetupFailed(L.T("시스템 모듈을 배치한 결과가 기대와 다릅니다."));
            string firmware = Path.Combine(launcher.GameDir, "firmware");
            Directory.CreateDirectory(firmware);
            File.Copy(prx, Path.Combine(firmware, "libsre.prx"), true);
            File.WriteAllBytes(Path.Combine(firmware, "libsre_image.bin"), image);
            Directory.Delete(work, true);
            At(1, null);
        }

        // 7. The tool, the firmware file and the packages are gone again; what the tool left in the game's hard disc too.
        void CleanUp()
        {
            EndTool();
            for (int attempt = 0; attempt < 5 && Directory.Exists(WorkDir); attempt++)
            {
                try
                {
                    Directory.Delete(WorkDir, true);
                }
                catch (Exception)
                {
                    Thread.Sleep(600);
                }
            }
            try
            {
                // RPCS3's memory file (sparse): it is ended at each step, so it does not remove it itself.
                File.Delete(Path.Combine(Path.GetTempPath(), "rpcs3_vm_sparse.tmp"));
            }
            catch (Exception)
            {
            }
            try
            {
                string locks = Path.Combine(launcher.GameDir, "dev_hdd0", "game", "＄locks");   // RPCS3's "$locks" (full-width $)
                if (Directory.Exists(locks))
                    Directory.Delete(locks, true);
                Directory.CreateDirectory(Path.Combine(launcher.GameDir, "dev_hdd1"));
            }
            catch (Exception)
            {
            }
            At(1, null);
        }

        // Preserve non-empty previous setup logs before CREATE_ALWAYS truncates them on retry.
        internal static void RotateLogFile(string logPath)
        {
            if (string.IsNullOrEmpty(logPath))
                return;
            try
            {
                if (!File.Exists(logPath))
                    return;
                var info = new FileInfo(logPath);
                if (info.Length <= 0)
                    return;
                string ext = Path.GetExtension(logPath);
                string prevPath = Path.ChangeExtension(logPath, ".prev" + ext);
                File.Copy(logPath, prevPath, true);
            }
            catch (Exception)
            {
            }
        }

        // Pre-flight check for very deep install folders that risk path truncation during merge.
        internal static string CheckPathLengthWarning(string dir)
        {
            if (string.IsNullOrEmpty(dir))
                return null;
            if (dir.Length > 180)
                return "Install folder path is " + dir.Length + " characters long (> 180); moving the folder to a shorter path such as C:\\GT6 is recommended.";
            return null;
        }

        // Track consecutive zero-progress merge exits on the same remaining patch count so
        // repeated retries against corrupt partial dev_hdd0 state surface a clean recovery path.
        internal static bool RecordMergeFailure(string statePath, int leftFiles, int mergedFiles)
        {
            int prevLeft = -1;
            int streak = 0;
            try
            {
                if (File.Exists(statePath))
                {
                    string[] parts = File.ReadAllText(statePath, Encoding.ASCII).Trim().Split('|');
                    if (parts.Length == 2)
                    {
                        int.TryParse(parts[0], out prevLeft);
                        int.TryParse(parts[1], out streak);
                    }
                }
            }
            catch (Exception)
            {
            }
            if (mergedFiles <= 0 && prevLeft == leftFiles && streak >= 1)
                streak++;
            else if (mergedFiles <= 0)
                streak = 1;
            else
                streak = 0;
            try
            {
                string parent = Path.GetDirectoryName(statePath);
                if (!string.IsNullOrEmpty(parent))
                    Directory.CreateDirectory(parent);
                File.WriteAllText(statePath, leftFiles + "|" + streak, new UTF8Encoding(false));
            }
            catch (Exception)
            {
            }
            return streak >= 2;
        }

        internal static void ResetMergeFailureState(string statePath)
        {
            try
            {
                if (!string.IsNullOrEmpty(statePath) && File.Exists(statePath))
                    File.Delete(statePath);
            }
            catch (Exception)
            {
            }
        }

        internal static string FormatGameInstallFailure(int exitCode, string errTail, int startFiles, int leftFiles, bool repeatedZeroProgress, string dir)
        {
            uint status = unchecked((uint)exitCode);
            string hex = "0x" + status.ToString("X8");
            int merged = Math.Max(0, startFiles - leftFiles);
            Diagnosis diag = Diagnosis.Of(exitCode, errTail);

            var sb = new StringBuilder();
            sb.Append("The game closed while merging its data (code ").Append(exitCode).Append(" / ").Append(hex).Append("). ");
            sb.Append("Progress: merged ").Append(merged).Append(" of ").Append(startFiles).Append(" patch files (").Append(leftFiles).Append(" remaining).");
            if (diag != null)
            {
                if (!string.IsNullOrEmpty(diag.Title))
                    sb.Append("\nDiagnosis: ").Append(diag.Title).Append(".");
                if (!string.IsNullOrEmpty(diag.Detail))
                    sb.Append("\n").Append(diag.Detail);
            }

            // Surface the last few non-empty diagnostic lines from setup_game_err.txt.
            if (!string.IsNullOrEmpty(errTail))
            {
                string[] raw = errTail.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries);
                var picked = new List<string>();
                for (int i = raw.Length - 1; i >= 0 && picked.Count < 10; i--)
                {
                    string line = raw[i].Trim();
                    if (line.Length == 0)
                        continue;
                    if (line.IndexOf("[gt6-fatal]", StringComparison.OrdinalIgnoreCase) >= 0 ||
                        line.IndexOf("[crash]", StringComparison.OrdinalIgnoreCase) >= 0 ||
                        line.IndexOf("ERROR:", StringComparison.OrdinalIgnoreCase) >= 0 ||
                        line.IndexOf("FAIL", StringComparison.OrdinalIgnoreCase) >= 0)
                        picked.Add(line);
                }
                if (picked.Count == 0)
                {
                    for (int i = Math.Max(0, raw.Length - 10); i < raw.Length; i++)
                    {
                        string line = raw[i].Trim();
                        if (line.Length > 0)
                            picked.Add(line);
                    }
                }
                else
                {
                    picked.Reverse();
                }
                if (picked.Count > 0)
                {
                    string joined = string.Join("\n", picked.ToArray());
                    if (diag == null || string.IsNullOrEmpty(diag.Detail) || diag.Detail.IndexOf(picked[picked.Count - 1], StringComparison.Ordinal) < 0)
                        sb.Append("\nLast log lines:\n").Append(joined);
                }
            }

            string pathWarn = CheckPathLengthWarning(dir);
            if (!string.IsNullOrEmpty(pathWarn))
                sb.Append("\n").Append(pathWarn);

            if (repeatedZeroProgress)
            {
                sb.Append("\nRecovery: repeated merge attempts made zero progress (possible corrupt partial merge in game\\dev_hdd0\\game\\BCES01893 or stale USRDIR\\UPDATING). Delete game\\dev_hdd0\\game\\BCES01893 and start setup again to rebuild the update data cleanly.");
            }
            else if (diag != null && !string.IsNullOrEmpty(diag.Advice))
            {
                sb.Append("\n").Append(diag.Advice);
            }
            if (status == 0xC0000409u)
                sb.Append("\nA Windows fail-fast exit can leave no line in the game's own log. Please attach logs\\launcher\\setup_game_err.txt and setup_game_err.prev.txt to your GitHub issue together with the \"Application Error\" entry for GT6Recomp.exe from the Windows Event Viewer (Windows Logs > Application).");
            sb.Append("\nLogs: logs\\launcher\\setup_game_err.txt (previous run saved to setup_game_err.prev.txt).");
            return sb.ToString();
        }

        // The environment additions of the headless first-start merge run (testable without a process).
        internal static void ApplyMergeRunEnvironment(Dictionary<string, string> environment)
        {
            environment.Remove("PS3_USRDIR_OVERLAY");   // no mod may stand in while the game merges its own files
            environment.Remove("PS3_FSLOG");            // set at all (the bat's "0" too) = a line for every file operation
            environment.Remove("PS3_VERBOSE");
            environment["GT6_DATA_INSTALL"] = "1";      // signal headless first-start data merge mode
            environment["GT6_CPU_CHECK_QUIET"] = "1";   // ([GT6 0232]) the exe's own CPU check reports by its exit code, no message box here
            environment["PS3_STDIO_UNBUFFERED"] = "1"; // every game line at once: a Windows fail-fast exit (0xC0000409) loses the buffered tail (public issue #66)
            environment["PS3_MUTE"] = "1";
            environment["PAD_NO_KEYBOARD"] = "1";        // what the user types meanwhile goes elsewhere
            environment["PS3_OSK_TEXT"] = "Player";      // and no text box can open
        }

        // 8. The game's own installation: on a first start it merges the update packages' patch folders into its data
        // (about ten minutes). The game runs for that hidden, muted and with the keyboard off; the patch files going
        // away are the progress. Its last step is removing its mark USRDIR\UPDATING; then it waits for a button
        // ("Installation complete.") and is ended here (its own restart does not come back natively).
        void GameInstall()
        {
            if (!InstallPending)
            {
                At(1, null);
                return;
            }
            int start = Math.Max(1, CountPatchFiles());
            GameBuild build = launcher.Build;
            string problem = Game.Problem(launcher, build);
            if (problem != null)
                throw new SetupFailed(problem);
            Directory.CreateDirectory(launcher.LauncherLogsDir);
            string outPath = Path.Combine(launcher.LauncherLogsDir, "setup_game_out.txt");
            string errPath = Path.Combine(launcher.LauncherLogsDir, "setup_game_err.txt");
            string mergeStatePath = Path.Combine(launcher.LauncherLogsDir, "setup_merge_state.txt");
            RotateLogFile(outPath);
            RotateLogFile(errPath);
            string pathWarn = CheckPathLengthWarning(launcher.Dir);
            if (pathWarn != null)
                Note("warning: " + pathWarn);
            var environment = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            foreach (System.Collections.DictionaryEntry pair in Environment.GetEnvironmentVariables())
                environment[(string)pair.Key] = (string)pair.Value;
            foreach (string name in build.Unset)
                environment.Remove(name);
            foreach (KeyValuePair<string, string> pair in build.Env)
                environment[pair.Key] = pair.Value;
            ApplyMergeRunEnvironment(environment);
            Note("game installation: " + start + " patch files, " + build.ExeName);
            using (Child game = Child.Start(build.Exe, "", launcher.Dir, null, true, environment, outPath, errPath))
            {
                try
                {
                    var watch = Stopwatch.StartNew();
                    int last = -1;
                    long lastChange = 0, finishedAt = -1;
                    while (true)
                    {
                        Check();
                        bool exited = game.Wait(1000);
                        int left = CountPatchFiles();
                        if (left != last)
                        {
                            last = left;
                            lastChange = watch.ElapsedMilliseconds;
                        }
                        string word = left > 0 ? L.T("남은 파일 ") + left.ToString("N0") : L.T("마무리하는 중");
                        if (fast && left > 0)
                        {
                            lock (sync)
                            {
                                stepRate.Add(clock.ElapsedMilliseconds, start - left);
                                double speed = stepRate.PerSecond;
                                if (speed > 0)
                                {
                                    int minutes, seconds;
                                    FastIo.Split(left / speed, out minutes, out seconds);
                                    word += "  ·  " + L.T("약 ") + (minutes > 0 ? minutes + L.T("분 남음") : seconds + L.T("초 남음"));
                                }
                            }
                        }
                        At(1.0 - (double)left / start, word);
                        if (!InstallPending)
                        {
                            if (finishedAt < 0)
                                finishedAt = watch.ElapsedMilliseconds;
                            else if (watch.ElapsedMilliseconds - finishedAt > 3000)
                                break;
                        }
                        else if (exited && (unchecked((uint)game.ExitCode) == 0xC000001Du || unchecked((uint)game.ExitCode) == Cpu.ExitCode))   // ([GT6 0167]; [GT6 0232] the exe's own check)
                            throw new SetupFailed((unchecked((uint)game.ExitCode) == Cpu.ExitCode ? L.T("게임이 시작하자마자 CPU를 검사하고 멈췄습니다.") + Cpu.OwnReport(Logs.Tail(Path.Combine(launcher.LauncherLogsDir, "setup_game_err.txt"), 50))
                                                                                                      : L.T("게임이 이 PC의 CPU에 없는 명령에서 멈췄습니다 (0xC000001D).")) + Cpu.MissingText() + L.T(" 이 포트는 AVX2가 있는 CPU가 필요합니다 - 인텔 코어 4세대(2013년, Haswell) 이후 또는 AMD 라이젠 이후입니다."));
                        else if (exited)
                        {
                            string errTail = Logs.Tail(errPath, 40);
                            int merged = Math.Max(0, start - left);
                            bool repeatedZero = RecordMergeFailure(mergeStatePath, left, merged);
                            Note("game installation failed: exit=" + game.ExitCode + " (0x" + unchecked((uint)game.ExitCode).ToString("X8") +
                                 ") merged=" + merged + "/" + start + " left=" + left + " repeatedZero=" + repeatedZero);
                            throw new SetupFailed(FormatGameInstallFailure(game.ExitCode, errTail, start, left, repeatedZero, launcher.Dir));
                        }
                        else if (watch.ElapsedMilliseconds - lastChange > 900000)
                            throw new SetupFailed(L.T("게임이 데이터를 합치다가 15분 동안 진행이 없었습니다. logs\\launcher\\setup_game_err.txt를 봐 주세요."));
                    }
                    ResetMergeFailureState(mergeStatePath);
                    Note("game installation done in " + watch.ElapsedMilliseconds / 1000 + " s");
                }
                finally
                {
                    game.Kill();
                }
            }
            At(1, null);
        }

        int CountPatchFiles()
        {
            int count = 0;
            foreach (string folder in PatchFolders)
            {
                try
                {
                    count += Directory.EnumerateFiles(folder, "*", SearchOption.AllDirectories).Count();
                }
                catch (Exception)
                {
                }
            }
            return count;
        }

        // --setup [<iso or disc folder>]: the whole setup without a window (tests, and people who prefer it); the steps
        // and the progress go to logs\launcher\setup.log. Exit code 0 = done, 1 = failed, 2 = cancelled.
        public static int RunHeadless(Launcher launcher, string sourcePath)
        {
            var runner = new SetupRunner(launcher);
            GameSource source = null;
            if (!string.IsNullOrEmpty(sourcePath))
                source = GameFinder.Inspect(sourcePath);
            else if (!runner.DiscReady)
                source = GameFinder.Find(launcher, null).FirstOrDefault(s => s.Usable);
            if (source != null)
                runner.Note("source: " + source.Path + (source.Usable ? "" : " - " + source.Problem));
            int lastPercent = -1;
            long lastNote = 0;
            runner.Progress += delegate(SetupProgress p)
            {
                int percent = (int)(p.Fraction * 100);
                long tick = Environment.TickCount;
                if (percent != lastPercent && (tick - lastNote > 10000 || tick < lastNote || percent >= 100))
                {
                    lastPercent = percent;
                    lastNote = tick;
                    runner.Note("progress " + percent + "%  " + p.Title + (p.Detail.Length > 0 ? "  " + p.Detail : ""));
                }
            };
            try
            {
                runner.Run(source);
                return 0;
            }
            catch (SetupFailed)
            {
                return 1;
            }
            catch (OperationCanceledException)
            {
                return 2;
            }
        }
    }

    // A decrypted PRX placed at its load base with its relocations applied (as ps3recomp's tools/lift_prx.py; the same
    // code as in the launcher of an earlier port).
    public static class Prx
    {
        public static byte[] Relocate(byte[] d, uint baseAddress)
        {
            Func<int, ulong> be64 = delegate(int o) { ulong v = 0; for (int i = 0; i < 8; i++) v = v << 8 | d[o + i]; return v; };
            Func<int, uint> be32 = delegate(int o) { return (uint)(d[o] << 24 | d[o + 1] << 16 | d[o + 2] << 8 | d[o + 3]); };
            if (d.Length < 0x40 || d[0] != 0x7F || d[1] != 'E' || d[4] != 2 || d[5] != 2)
                throw new InvalidDataException("not a decrypted PRX");
            int phoff = (int)be64(0x20), phnum = d[0x38] << 8 | d[0x39];
            var loads = new List<ulong[]>();   // offset, vaddr, filesz, memsz
            ulong relaOff = 0, relaSize = 0;
            for (int i = 0; i < phnum; i++)
            {
                int o = phoff + i * 0x38;
                uint type = be32(o);
                if (type == 1)
                    loads.Add(new[] { be64(o + 8), be64(o + 16), be64(o + 32), be64(o + 40) });
                else if (type == 0x700000A4)
                {
                    relaOff = be64(o + 8);
                    relaSize = be64(o + 32);
                }
            }
            ulong top = loads.Max(l => l[1] + l[3]);
            var img = new byte[top];
            var segBase = new List<ulong>();
            foreach (ulong[] l in loads)
            {
                Array.Copy(d, (long)l[0], img, (long)l[1], (long)l[2]);
                segBase.Add(baseAddress + l[1]);
            }
            Action<ulong, ulong, int> put = delegate(ulong at, ulong value, int bytes)
            {
                for (int i = 0; i < bytes; i++)
                    img[at + (ulong)i] = (byte)(value >> (8 * (bytes - 1 - i)));
            };
            for (ulong i = 0; i < relaSize / 24; i++)
            {
                int o = (int)(relaOff + i * 24);
                ulong offset = be64(o), ptr = be64(o + 16);
                int indexValue = d[o + 10], indexAddr = d[o + 11];
                uint type = be32(o + 12);
                ulong target = segBase[indexAddr] - baseAddress + offset;
                ulong value = (indexValue == 0xFF ? 0 : segBase[indexValue]) + ptr;
                switch (type)
                {
                    case 1: put(target, value & 0xFFFFFFFF, 4); break;                    // ADDR32
                    case 4: put(target, value & 0xFFFF, 2); break;                        // ADDR16_LO
                    case 5: put(target, (value >> 16) & 0xFFFF, 2); break;                // ADDR16_HI
                    case 6: put(target, ((value + 0x8000) >> 16) & 0xFFFF, 2); break;     // ADDR16_HA
                    case 44: put(target, value, 8); break;                                // REL64
                    default: throw new InvalidDataException("relocation type " + type);
                }
            }
            return img;
        }
    }
}
