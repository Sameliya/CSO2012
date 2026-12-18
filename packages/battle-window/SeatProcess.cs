using System;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;

namespace Reunion.Battle
{
    // The game receives one numeric pipe. Credentials and sockets remain
    // in the parent. Only the AppContainer supervisor starts a child.
    internal static class SeatProcess
    {
        private const string Header = "Sandbox: AppContainer, zero capabilities, read-only Bin, x86";
        private const string Trailer = "Sandbox: exit=0x00000000, timeout=no";
        private static readonly Regex VerifySeat = new Regex(
            @"\ASeat: [12] (?:frames=[0-9]{1,6} round=(?:[1-9]|1[0-3]) ammo=[0-3] icons=[0-9]{1,3} shots=[0-9]{1,4} reload=[0-9]{1,4} actors=[0-3] retained=[01]|frame=[0-9]{1,6} departing=[01] ct=[0-3] t=[0-3])\z",
            RegexOptions.CultureInvariant);
        private static readonly Regex VerifyKit = new Regex(
            @"\ASeat kit: seat=[12] mask=[1-3] (?:frame=[0-9]{1,6} weapon=(?:16|26) clip=[0-9]{1,2} reserve=[0-9]{1,2}|weapon=(?:16|26) ammo=[0-3] icons=[0-9]{1,3} hands=[0-9]{1,6} remoteModels=[0-9]{1,6} shots=[0-9]{1,6} reload=[0-9]{1,6} localAudio=[0-9]{1,6} remoteAudio=[0-9]{1,6} reloadAudio=[0-9]{1,6})\z",
            RegexOptions.CultureInvariant);

        private static void Check(bool value)
        {
            if (!value) throw new InvalidDataException("对局数据不完整，连接已停止。");
        }

        private static string Install(OriginalFiles.Paths paths, string directory, string name)
        {
            paths.DirectoryPath(directory, true);
            var path = Path.Combine(directory, name);
            using (var source = Assembly.GetExecutingAssembly().GetManifestResourceStream(name))
            using (var hash = SHA256.Create())
            {
                if (source == null) throw new InvalidDataException("加入器缺少项目宿主，请重新解压玩家包。");
                if (!File.Exists(path))
                {
                    string temp = Path.Combine(directory, ".build-" + Guid.NewGuid().ToString("N") + ".tmp");
                    try
                    {
                        using (var output = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                        {
                            source.CopyTo(output);
                            output.Flush(true);
                        }
                        File.Move(temp, path);
                    }
                    finally { File.Delete(temp); }
                    source.Position = 0;
                }
                var handle = paths.Read(path);
                if (handle.Length != source.Length || !String.Equals(
                        Convert.ToBase64String(hash.ComputeHash(source)), Convert.ToBase64String(hash.ComputeHash(handle)),
                        StringComparison.Ordinal))
                    throw new IOException("程序版本不同或文件损坏，请将新版解压到新的文件夹，再选择原包。");
                return path;
            }
        }

        private static string PlayCommand(int seat, string mode, int kitMask)
        {
            string command = "game-net-seat" + seat;
            if (mode == "check" || mode == "both")
                command = "game-duo-seat" + seat + "-check" + (mode == "both" ? "-both" : "");
            else if (mode == "probe") command += "-probe";
            else Check(mode == "network");
            return kitMask == 0 ? command : command + "-kit" + kitMask;
        }

        internal static ProcessStartInfo StartInfo(string file, string directory, string command)
        {
            var info = new ProcessStartInfo(file, command) {
                WorkingDirectory = directory, UseShellExecute = false, CreateNoWindow = true,
                RedirectStandardInput = true, RedirectStandardOutput = true, RedirectStandardError = true,
                StandardOutputEncoding = Encoding.ASCII, StandardErrorEncoding = Encoding.ASCII
            };
            info.EnvironmentVariables.Clear();
            foreach (var key in new[] { "SystemRoot", "Windir", "Temp", "Tmp", "Path", "OS",
                                         "UserProfile", "LocalAppData", "AppData" })
            {
                string value = Environment.GetEnvironmentVariable(key);
                if (value != null) info.EnvironmentVariables[key] = value;
            }
            return info;
        }

        private static bool Valid(float x, int limit) { return Math.Abs(x) <= limit; }
        private static void Diagnostic(string line, int seat, int kitMask, Action<string> checkLog)
        {
            Check(line != null && line.Length <= 8192 && !line.StartsWith("Duo:", StringComparison.Ordinal) &&
                !line.StartsWith("Host error", StringComparison.Ordinal) && !line.StartsWith("Sandbox:", StringComparison.Ordinal) &&
                !line.StartsWith("UI: unsupported", StringComparison.Ordinal) && !line.StartsWith("World: unsupported", StringComparison.Ordinal) &&
                line != "Host: clean exit");
            if (line.StartsWith("Seat kit:", StringComparison.Ordinal))
            {
                Check(kitMask != 0 && line.StartsWith("Seat kit: seat=" + seat + " mask=" + kitMask + " ",
                    StringComparison.Ordinal) && VerifyKit.IsMatch(line));
                if (checkLog != null) checkLog(line);
            }
            else if (checkLog != null && VerifySeat.IsMatch(line)) checkLog(line);
        }
        private static byte[] ReadInput(StreamReader reader, int seat, int serial, bool final, int kitMask,
                                        Action<string> checkLog)
        {
            string prefix = "Duo: command " + seat + " " + serial + " ";
            for (int n = 0; n < 5000; ++n)
            {
                var line = reader.ReadLine();
                if (line != null && line.StartsWith(prefix, StringComparison.Ordinal))
                {
                    string code = line.Substring(prefix.Length);
                    Check(code.Length == 44);
                    var bytes = Convert.FromBase64String(code);
                    Check(bytes.Length == 32 && code == Convert.ToBase64String(bytes) &&
                          BitConverter.ToUInt32(bytes, 0) == 0x32434c44 &&
                          BitConverter.ToInt32(bytes, 4) == seat && BitConverter.ToInt32(bytes, 8) == serial &&
                          BitConverter.ToUInt16(bytes, 12) <= 2 && (BitConverter.ToUInt16(bytes, 12) == 2) == final &&
                          BitConverter.ToUInt16(bytes, 14) <= 0x3fff &&
                          Valid(BitConverter.ToSingle(bytes, 16), 90) && Valid(BitConverter.ToSingle(bytes, 20), 720) &&
                          Valid(BitConverter.ToSingle(bytes, 24), 500) && Valid(BitConverter.ToSingle(bytes, 28), 500));
                    return bytes;
                }
                Diagnostic(line, seat, kitMask, checkLog);
            }
            throw new IOException("游戏窗口没有返回操作数据。");
        }

        private static ushort Play(Process child, BattleLink connection, int kitMask, Action<string> status,
                                   Action<string> checkLog)
        {
            var output = child.StandardOutput;
            Check(output.ReadLine() == Header);
            var pipe = child.StandardInput.BaseStream;
            int seat = connection.Seat, tick = 0, round = 0;
            for (int serial = 1; serial <= 100000; ++serial)
            {
                byte[] state = connection.Read(serial <= 3 ? 38000 : 10000);
                Check(state.Length >= 36 && state.Length <= 49152 && BitConverter.ToUInt32(state, 0) == 0x32564c44 &&
                      BitConverter.ToInt32(state, 4) == seat && BitConverter.ToInt32(state, 8) == serial);
                int next = BitConverter.ToInt32(state, 12), stage = BitConverter.ToInt32(state, 16);
                uint flags = BitConverter.ToUInt32(state, 20), mask = BitConverter.ToUInt32(state, 24);
                Check(next > tick && next <= 183000 && stage >= 1 && stage >= round && stage <= round + 1 &&
                      stage <= 13 && flags <= 15 && ((flags & 8) == 0 || stage == 13) &&
                      (mask == 7 || mask == (seat == 1 ? 5 : 6)));
                tick = next;
                round = stage;
                pipe.Write(BitConverter.GetBytes(state.Length), 0, 4);
                pipe.Write(state, 0, state.Length);
                pipe.Flush();
                var action = ReadInput(output, seat, serial, (flags & 8) != 0, kitMask, checkLog);
                connection.Send(action);
                if (serial == 3) status("玩家 " + seat + " 已进图。按 Esc 释放鼠标，再按一次离场。");
                ushort close = BitConverter.ToUInt16(action, 12);
                if (close == 0) continue;
                child.StandardInput.Close();
                for (int n = 0; n < 5000; ++n)
                {
                    var line = output.ReadLine();
                    if (line == "Host: clean exit")
                    {
                        Check(output.ReadLine() == Trailer && output.ReadLine() == null);
                        return close;
                    }
                    Diagnostic(line, seat, kitMask, checkLog);
                }
                break;
            }
            throw new IOException("未收到完整的退出记录。");
        }

        private static int ModeMask(string token, string type, int seat, string mode, bool account)
        {
            string suffix = "/" + seat + "/" + mode;
            if (token == "CSO2012-" + type + suffix) return 0;
            string prefix = "CSO2012-2" + suffix + "/";
            if (type == "1" && account && token.Length == prefix.Length + 1 &&
                token.StartsWith(prefix, StringComparison.Ordinal))
            {
                int mask = token[prefix.Length] - '0';
                if (mask >= 1 && mask <= 3) return mask;
            }
            throw new InvalidDataException("房间模式与加入器不匹配，请向房主确认本场邀请和玩家包版本。");
        }

        private static int ReadMode(BattleLink link, string type, string mode, CancellationToken cancel)
        {
            string token = Encoding.ASCII.GetString(link.Read(200000, cancel));
            return ModeMask(token, type, link.Seat, mode, link.IsAccount);
        }

        internal static string Run(string root, string invitation, string mode, Action<string> status,
                                   CancellationToken cancel, Action starting, Action<string> checkLog,
                                   Func<Stream, Func<byte[], int>, Action, bool> signIn = null,
                                   Action<string> showBalance = null, Func<BattlePreparation, bool> prepare = null)
        {
            using (var paths = OriginalFiles.Open(root, null, cancel))
            {
                var directory = paths.HostDirectory;
                Install(paths, Path.Combine(directory, "runtime"), "cso2012-ds.exe");
                string supervisor = Install(paths, Path.Combine(directory, "build"), "host-check.exe");
                using (var link = BattleLink.Join(invitation, cancel, mode != "network"))
                {
                    status("已连接，等待另一名玩家加入…");
                    if (link.IsAccount)
                    {
                        if (signIn == null || showBalance == null)
                            throw new InvalidDataException("账号房间需要新版加入器。");
                        ReadMode(link, "A1", mode, cancel);
                        status("正在准备原版登录窗口…");
                        using (var frame = OriginalLogin.Render(StartInfo(supervisor, root, "game-login")))
                        {
                            cancel.ThrowIfCancellationRequested();
                            bool interrupted = false;
                            bool accepted = signIn(frame, packet => BattleAccount.Authenticate(link, packet, cancel, prepare != null),
                                delegate { interrupted = true; link.Dispose(); });
                            if (!accepted)
                            {
                                if (!interrupted)
                                {
                                    try { link.Send(new byte[51]); } catch (IOException) { }
                                }
                                if (checkLog != null) checkLog("Account sign-in cancelled.");
                                return "已取消账号登录。如需再加入，请让房主重新开房。";
                            }
                        }
                        showBalance(BattleAccount.ReadProfile(link, cancel, checkLog));
                        if (prepare == null) status("账号已登录，等待另一名玩家登录…");
                        else
                        {
                            var preparation = new BattlePreparation(link, cancel, root, supervisor, paths);
                            if (!prepare(preparation)) return BattlePreparation.Cancelled;
                            showBalance(preparation.Ready());
                            status("已准备，等待另一名玩家准备…");
                        }
                    }
                    int kitMask;
                    try { kitMask = ReadMode(link, "1", mode, cancel); }
                    catch (IOException error)
                    {
                        if (prepare != null && link.IsAccount && (error.Message == BattleLink.TimedOut || error.Message == BattleLink.Lost))
                            throw new IOException(BattlePreparation.Ended);
                        throw;
                    }
                    starting();
                    cancel.ThrowIfCancellationRequested();
                    status("两名玩家已到齐，正在载入生命之树…");
                    ushort close;
                    using (var child = Process.Start(StartInfo(supervisor, root, PlayCommand(link.Seat, mode, kitMask))))
                    {
                        Task<string> errors = child.StandardError.ReadToEndAsync();
                        try { close = Play(child, link, kitMask, status, checkLog); }
                        finally
                        {
                            try { child.StandardInput.Close(); } catch (IOException) {}
                            // The supervisor owns the job and drops its read grant on exit.
                            child.WaitForExit();
                        }
                        Check(child.ExitCode == 0 && errors.GetAwaiter().GetResult().Length == 0);
                    }
                    if (!link.IsAccount) return "已离开对局。下一场请使用新的邀请。";
                    if (close != 2) return "已中途离场。本场离场席没有奖励。";
                    status("对局已结束，正在确认账号奖励…");
                    return BattleAccount.ReadReceipt(link, showBalance, checkLog);
                }
            }
        }
    }
}
