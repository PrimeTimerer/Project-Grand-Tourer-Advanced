// [GT6 0261] The launcher's own crash report. The launcher of 2026-12-03 morning closed before its window opened (a
// duplicated translation key made the language table's static constructor throw) and nobody could tell why: Windows
// only kept ".NET Runtime" in its event log. Now every unhandled exception - on any thread, in the window's dispatcher,
// or one that escapes Main - is written to logs\launcher\crash.txt with the version, the exe, Windows / .NET and the
// whole exception (inner exceptions and stacks included). With a window, a message names the file and asks for it on
// GitHub; the modes without a window (--update, --selftest, the setup helpers ...) only write the file.
// Nothing here uses the language table (L): it may be what failed. The texts are English and Korean side by side.
using System;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Threading.Tasks;

namespace GT6Launcher
{
    public static class Crash
    {
        static bool quiet;
        static Exception lastReported;

        public static string Dir
        {
            get { return Path.Combine(AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\', '/'), "logs", "launcher"); }
        }

        public static string FilePath
        {
            get { return Path.Combine(Dir, "crash.txt"); }
        }

        // Called first in Main: quietMode = a mode without a window (no message box then).
        public static void Install(bool quietMode)
        {
            quiet = quietMode;
            AppDomain.CurrentDomain.UnhandledException += delegate(object sender, UnhandledExceptionEventArgs e)
            {
                Report(e.ExceptionObject as Exception, "unhandled exception (any thread)");
            };
            TaskScheduler.UnobservedTaskException += delegate(object sender, UnobservedTaskExceptionEventArgs e)
            {
                Write(e.Exception, "unobserved task exception (the launcher went on)");
                e.SetObserved();
            };
        }

        // Writes the report and, with a window, tells the user where it is. Returns the report's path (or null).
        public static string Report(Exception error, string where)
        {
            if (error != null && ReferenceEquals(error, lastReported))
                return FilePath;   // the same exception seen by a second handler
            lastReported = error;
            string path = Write(error, where);
            if (!quiet)
            {
                try
                {
                    System.Windows.Forms.MessageBox.Show(
                        "GT6 Launcher stopped because of an error.\n" +
                        "Details: " + (path ?? FilePath) + "\n" +
                        "Please attach that file to an issue on GitHub.\n\n" +
                        "런처가 오류로 멈췄습니다.\n" +
                        "자세한 내용: " + (path ?? FilePath) + "\n" +
                        "이 파일을 GitHub 이슈에 첨부해 주세요.\n\n" +
                        (error != null ? Root(error).GetType().Name + ": " + Root(error).Message : ""),
                        "GT6 Launcher", System.Windows.Forms.MessageBoxButtons.OK, System.Windows.Forms.MessageBoxIcon.Error);
                }
                catch (Exception)
                {
                }
            }
            return path;
        }

        static Exception Root(Exception error)
        {
            while (error.InnerException != null)
                error = error.InnerException;
            return error;
        }

        static string Write(Exception error, string where)
        {
            try
            {
                Directory.CreateDirectory(Dir);
                var text = new StringBuilder();
                text.Append("==== ").Append(DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss")).Append(" GT6 Launcher stopped: ").Append(where).Append("\r\n");
                text.Append("version ").Append(Version()).Append(", exe ").Append(Exe()).Append("\r\n");
                text.Append("args: ").Append(string.Join(" ", Environment.GetCommandLineArgs())).Append("\r\n");
                text.Append(WindowsVersion()).Append(Environment.Is64BitOperatingSystem ? " x64" : " x86")
                    .Append(", .NET ").Append(Environment.Version).Append(", UI language ").Append(System.Globalization.CultureInfo.CurrentUICulture.Name).Append("\r\n");
                text.Append(error != null ? error.ToString() : "(no exception object)").Append("\r\n\r\n");
                string file = FilePath;
                if (File.Exists(file) && new FileInfo(file).Length > 512 * 1024)
                    File.Delete(file);   // only the recent ones are of use
                File.AppendAllText(file, text.ToString(), new UTF8Encoding(false));
                return file;
            }
            catch (Exception)
            {
                return null;
            }
        }

        // Environment.OSVersion says 6.2.9200 on every Windows 10 / 11 (an exe without a manifest); the registry has the real one.
        static string WindowsVersion()
        {
            try
            {
                using (var key = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"SOFTWARE\Microsoft\Windows NT\CurrentVersion"))
                    return string.Format("{0} {1} build {2}.{3}", key.GetValue("ProductName"), key.GetValue("DisplayVersion") ?? key.GetValue("ReleaseId"),
                                         key.GetValue("CurrentBuild"), key.GetValue("UBR"));
            }
            catch (Exception)
            {
                return "Windows " + Environment.OSVersion.Version;
            }
        }

        static string Version()
        {
            try
            {
                string v = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "version.txt");
                return File.Exists(v) ? File.ReadAllText(v).Trim() : "(no version.txt)";
            }
            catch (Exception)
            {
                return "?";
            }
        }

        static string Exe()
        {
            try
            {
                string exe = System.Reflection.Assembly.GetEntryAssembly().Location;
                string hash;
                using (var sha = SHA256.Create())
                using (FileStream f = File.OpenRead(exe))
                    hash = BitConverter.ToString(sha.ComputeHash(f), 0, 4).Replace("-", "");
                return Path.GetFileName(exe) + " " + File.GetLastWriteTime(exe).ToString("yyyy-MM-dd HH:mm") + " sha256 " + hash;
            }
            catch (Exception)
            {
                return "?";
            }
        }
    }
}
