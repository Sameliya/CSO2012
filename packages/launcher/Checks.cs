using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows.Forms;

namespace Reunion
{
    internal static class Checks
    {
        private static int count;
        private static void Require(bool ok, string explanation)
        {
            if (!ok) throw new InvalidOperationException(explanation);
            count++;
        }

        private sealed class TestHandler : HttpMessageHandler
        {
            internal int Code;
            internal string Json;
            protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token)
            {
                if (Code == -1) throw new HttpRequestException("offline");
                if (request.Method == HttpMethod.Post)
                {
                    Require(request.RequestUri.AbsolutePath == "/api/auth/register", "Unexpected registration path");
                    Require(request.Content.Headers.ContentType.MediaType == "application/json", "Expected JSON");
                    string body = await request.Content.ReadAsStringAsync().ConfigureAwait(false);
                    var fields = new JavaScriptSerializer().Deserialize<Dictionary<string,string>>(body);
                    Require(fields.Count == 2 && fields["username"] == "Test_01" && fields["password"] == "A\"bc\\def",
                        "Incorrect JSON escaping or unexpected field");
                }
                else Require(request.RequestUri.AbsolutePath == "/api/status", "Unexpected status path");
                return new HttpResponseMessage((HttpStatusCode)Code) { Content = new StringContent(Json) };
            }
        }

        private static void TestRoomChatKeys()
        {
            foreach (var burst in new[] { false, true })
            {
                var keys = new RoomChatKeys();
                var sent = new List<byte>();
                Action drain = () => {
                    while (keys.Count != 0)
                    {
                        var key = keys.Dequeue();
                        if (key != 0) sent.Add(key);
                    }
                };
                Action<string> type = text => {
                    foreach (char c in text)
                    {
                        keys.Enqueue((byte)c);
                        if (!burst) drain();
                    }
                    drain();
                };
                for (int i = 0; i <= 11; i++)
                {
                    keys.Clear(false);
                    sent.Clear();
                    string command = "/bot " + i + "\r";
                    type(command);
                    Require(sent.SequenceEqual(System.Text.Encoding.ASCII.GetBytes(command)) && !keys.Blocked,
                        "Valid room command dropped");
                }
                foreach (string text in new[] { "/bot 100", "/bot 111", "/bot 10 ", "/bot 11" + new string('1', 50) })
                {
                    keys.Clear(false);
                    sent.Clear();
                    type(text + "\r");
                    keys.Clear(true); // refocusing the same native input cannot clear the error
                    type("\r");
                    Require(keys.Blocked && sent.Count <= 7 && !sent.Contains(13), "Truncated BOT command submitted");
                    type("\b");
                    Require(!keys.Blocked && sent.Last() == 8, "Cannot correct overlong BOT input");
                }
                keys.Clear(false);
                sent.Clear();
                type("/bot 10");
                keys.Enqueue(0); // unsupported printable suffix
                type("\r");
                Require(keys.Blocked && !sent.Contains(13), "Ignored suffix submitted a BOT command");
                type("\b1\r");
                Require(sent.SequenceEqual(System.Text.Encoding.ASCII.GetBytes("/bot 10\b1\r")),
                    "Corrected BOT command did not reach the original control");
            }
        }

        private static void TestRoomBalance()
        {
            byte[] packet;
            using (var stream = new MemoryStream())
            using (var data = new BinaryWriter(stream))
            {
                data.Write((byte)0x54);
                data.Write(7); data.Write(8765); data.Write(4294967317L);
                data.Write(3); data.Write(9);
                data.Write(new byte[] { 2, 6, 7, 0, 4, 9, 0, 0 });
                packet = stream.ToArray();
            }
            const string name = "角色7 金币8765 经验4294967317 箱3 芯片9";
            Action<byte[], string> expect = (bytes, title) => {
                var balance = new RoomBalance();
                using (var input = new MemoryStream(bytes))
                {
                    Require(balance.ReadPage(input) == 4 && balance.Caption == title && input.ReadByte() == 9,
                            "Unexpected owner balance, score or page boundary");
                }
            };
            Action<byte[]> reject = bytes => {
                var balance = new RoomBalance();
                using (var input = new MemoryStream(bytes))
                {
                    try
                    {
                        do { balance.ReadPage(input); } while (input.Position < input.Length);
                    }
                    catch (InvalidDataException) { count++; return; }
                    catch (EndOfStreamException) { count++; return; }
                    throw new InvalidOperationException("Invalid balance prefix accepted");
                }
            };
            expect(new byte[] { 4, 9, 0, 0 }, null);
            expect(packet, name + " · 上局奖励到账 人类6 僵尸7");
            var opening = (byte[])packet.Clone();
            opening[25] = opening[26] = opening[27] = 0;
            expect(opening, name);
            opening[25] = 1;
            expect(opening, name + " · 上局提前退出");
            var limits = new byte[31];
            limits[0] = 0x54; limits[1] = 1; limits[29] = 4; limits[30] = 9;
            expect(limits, "角色1 金币0 经验0 箱0 芯片0");
            for (int i = 1; i <= 24; i++) limits[i] = 255;
            int[] highBytes = { 4, 8, 16, 20, 24 };
            foreach (int high in highBytes) limits[high] = 127;
            expect(limits, "角色2147483647 金币2147483647 经验9223372036854775807 箱2147483647 芯片2147483647");
            for (int length = 1; length < 30; length++) reject(packet.Take(length).ToArray());
            foreach (int high in highBytes)
            {
                var bad = (byte[])packet.Clone();
                bad[high] = 128;
                reject(bad);
            }
            foreach (int index in new[] { 1, 25, 26, 27, 28, 29 })
            {
                var bad = (byte[])packet.Clone();
                bad[index] = index == 1 ? (byte)0 : (byte)(bad[index] + 1);
                reject(bad);
            }
            foreach (byte status in new byte[] { 0, 1 })
            {
                var bad = (byte[])packet.Clone();
                bad[25] = status;
                reject(bad);
            }
            reject(packet.Take(29).Concat(packet).ToArray()); // duplicate before the first page
            reject(new byte[] { 4 }.Concat(packet).ToArray()); // after a guest frame
            reject(packet.Take(30).Concat(packet).ToArray()); // after a registered frame
        }

        private static void TestContract()
        {
            TestRoomChatKeys();
            TestRoomBalance();
            TestLocalPlay();
            Require(Master.ValidUsername("Test_01") && Master.ValidUsername("abcd") && Master.ValidUsername(new string('a',16)), "Name boundaries");
            Require(!Master.ValidUsername("中文账号") && !Master.ValidUsername("abc") && !Master.ValidUsername("hello\n") &&
                !Master.ValidUsername(new string('a',17)), "Invalid name accepted");
            Require(Master.ValidPassword("A\"bc\\def") && Master.ValidPassword(new string('!',32)), "Password boundaries");
            Require(!Master.ValidPassword("abcd efgh") && !Master.ValidPassword("abcdefg") &&
                !Master.ValidPassword(new string('!',33)) && !Master.ValidPassword("abcdefg\u007f"), "Invalid password accepted");
            foreach (var pair in new [] {
                new [] { "--api", "http://example.com/" }, new [] { "--api", "https://name@example.com" },
                new [] { "--api", "file:///C:/temp" }, new [] { "--api", "http://127.0.0.1:8080/path" },
                new [] { "--game-host", "127.0.0.1 -x" }, new [] { "--lobby-port", "65536" } })
            {
                bool refused = false;
                try { Settings.Parse(pair); } catch (ArgumentException) { refused = true; }
                Require(refused, "Invalid input accepted " + pair[0]);
            }

            var viewer = OriginalLobby.StartInfo(false);
            Require(Path.GetFileName(viewer.FileName) == "powershell.exe" && !viewer.UseShellExecute && viewer.CreateNoWindow &&
                viewer.Arguments == "-NoProfile -File \"scripts\\open-reunion.ps1\" -OriginalLobby" &&
                File.Exists(Path.Combine(viewer.WorkingDirectory, "scripts", "open-reunion.ps1")), "Fixed original lobby entry");
            var solo = OriginalLobby.StartInfo(false, LauncherEntry.SoloLobby);
            var soloCheck = OriginalLobby.StartInfo(true, LauncherEntry.SoloLobby);
            Require(solo.FileName == viewer.FileName && solo.WorkingDirectory == viewer.WorkingDirectory &&
                    solo.Arguments == "-NoProfile -File \"scripts\\open-reunion.ps1\" -SoloLobby" &&
                    !solo.UseShellExecute && solo.CreateNoWindow, "Fixed solo lobby entry");
            Require(soloCheck.Arguments == solo.Arguments + " -Check" &&
                    !soloCheck.UseShellExecute && soloCheck.CreateNoWindow &&
                    !soloCheck.EnvironmentVariables.ContainsKey("CSO_PG_PASSWORD") &&
                    !soloCheck.EnvironmentVariables.ContainsKey("CSO_CHECK_PASSWORD"), "Hidden solo lobby entry");
            var map = OriginalLobby.StartInfo(true, LauncherEntry.View);
            Require(map.Arguments.EndsWith("-OriginalView -Check") && !map.Arguments.Contains("OriginalLobby") &&
                    map.CreateNoWindow && !map.UseShellExecute, "Original in-game view entry");
            Require(viewer.EnvironmentVariables["PATHEXT"].Contains(".EXE") &&
                    viewer.EnvironmentVariables["PSModulePath"].EndsWith("Modules"), "Lobby PowerShell environment");
            Require(!viewer.EnvironmentVariables.ContainsKey("CSO_PG_PASSWORD") &&
                    !viewer.EnvironmentVariables.ContainsKey("CSO_CHECK_PASSWORD"), "Lobby inherited database settings");
            var config = Settings.Parse(new [] { "--api","http://127.0.0.1:8080/" });
            var missing = new ClientFiles(config, Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "missing-test"));
            Require(missing.Check() != null, "Missing client accepted");
            var files = new ClientFiles(config, ClientFiles.DefaultRoot);
            if (Directory.Exists(files.Root))
            {
                var error = files.Check();
                Require(error == null, error);
                Console.WriteLine("Client files: native module hashes and NAR sizes passed");
            }
            var command = files.Command(new Availability());
            Require(!command.UseShellExecute && Path.GetFileName(command.FileName) == "cstrike-online.exe" &&
                command.WorkingDirectory == Path.Combine(files.Root, "Bin") && command.Arguments == "-ip 127.0.0.1 -lobbyport 19001", "Command mismatch");
            Require(!command.EnvironmentVariables.ContainsKey("CSO_PG_PASSWORD"), "Unexpected database variable");
            var handler = new TestHandler { Code = 200, Json = "{\"registration\":true,\"gameReady\":false}" };
            using (var master = new Master(config.Api, handler))
            {
                var status = master.Status().GetAwaiter().GetResult();
                Require(status.Online && status.Registration && !status.Game, "Registration and game flags");
                string notice = Launcher.NotReady(status, null);
                Require(notice != null && notice.Contains("大厅尚未就绪") && notice.Contains("无法登录或对局") &&
                    notice.Contains("可以注册本机账号"), "Original login and registration status");
                handler.Json = "{\"registration\":true,\"gameReady\":false,\"lobbyReady\":true,\"lobbyPort\":19001}";
                var lobby = master.Status().GetAwaiter().GetResult();
                Require(lobby.LobbyOnline && !lobby.Game && lobby.LobbyPort == 19001, "Lobby-only status");
                notice = Launcher.NotReady(lobby, null);
                Require(notice.Contains("127.0.0.1:19001") && notice.Contains("登录和对局尚未接通") &&
                    notice.Contains("可以注册本机账号"), "Actual lobby address with separate game status");
                Require(Launcher.NotReady(status, "missing") == "missing", "Local file issue takes priority");
                Require(!Launcher.NotReady(new Availability { Online = true }, null).Contains("可以注册"), "Registration disabled");
                status.Game = true;
                Require(Launcher.NotReady(status, "missing") == "missing" && Launcher.NotReady(status, null).Contains("原版客户端联调尚未就绪"),
                    "A positive server flag alone cannot start the original client");
                handler.Json = "{\"registration\":true,\"gameReady\":true,\"lobbyPort\":34123}";
                var dynamicPort = master.Status().GetAwaiter().GetResult();
                Require(files.Command(dynamicPort).Arguments == "-ip 127.0.0.1 -lobbyport 34123", "Runtime lobby port");
                var explicitPort = new ClientFiles(Settings.Parse(new [] { "--lobby-port", "35123" }), files.Root);
                Require(explicitPort.Command(dynamicPort).Arguments == "-ip 127.0.0.1 -lobbyport 35123", "Explicit port precedence");
                handler.Json = "{\"registration\":true,\"gameReady\":true,\"client\":\"unexpected\",\"lobbyPort\":34123}";
                Require(!master.Status().GetAwaiter().GetResult().Online, "Unrecognized client accepted");
                handler.Json = "{\"registration\":true,\"gameReady\":true,\"lobbyPort\":65536}";
                Require(!master.Status().GetAwaiter().GetResult().Game, "Invalid server port accepted");
                handler.Json = "{\"registration\":null,\"gameReady\":true}";
                Require(!master.Status().GetAwaiter().GetResult().Game, "Malformed status accepted");
                handler.Json = "invalid";
                Require(!master.Status().GetAwaiter().GetResult().Online, "Unexpected status accepted");
                foreach (var pair in new Dictionary<int, Registration> {
                    {201,Registration.Success}, {200,Registration.Unknown}, {302,Registration.Unknown},
                    {400,Registration.Invalid}, {409,Registration.Duplicate}, {429,Registration.Busy},
                    {503,Registration.Unavailable}, {-1,Registration.Offline} })
                {
                    handler.Code = pair.Key;
                    handler.Json = "{\"ok\":true,\"username\":\"Test_01\"}";
                    var result = master.Register("Test_01","A\"bc\\def").GetAwaiter().GetResult();
                    Require(result == pair.Value, "Registration mapping " + pair.Key);
                }
                handler.Code = 201;
                handler.Json = "{\"ok\":true,\"username\":\"mismatch\"}";
                Require(master.Register("Test_01","A\"bc\\def").GetAwaiter().GetResult() == Registration.Unknown, "Mismatched receipt");
            }
        }

        private sealed class PlayRequest : MemoryStream
        {
            internal int FlushCount;
            public override void Flush()
            {
                Require(Length == 1 && GetBuffer()[0] == 0x50, "Expected exactly one play request byte");
                FlushCount++;
            }
        }

        private static void TestLocalPlay()
        {
            const string url = "http://127.0.0.1:8080/";
            Require(LocalPlay.Parse(new[] { "--api", url, "--local-play" }).Api.AbsoluteUri == url,
                    "Missing local launch entry");
            Require(LocalPlay.Parse(new[] { "--local-play", "--api", "http://127.0.0.1:65535/" }).Api.Port == 65535,
                    "Local play with explicit port");
            foreach (var address in new[] { "https://127.0.0.1:8080/", "https://example.com:443/", "http://127.1:8080/",
                "http://localhost:8080/", "http://127.0.0.1/", "http://127.0.0.1:0/", "http://127.0.0.1:65536/",
                "http://127.0.0.1:8080/test/../", "http://guest@127.0.0.1:8080/", url + "?x", url + "#x" })
                Require(LocalPlay.Parse(new[] { "--api", address, "--local-play" }) == null, "Unexpected local URL");
            foreach (var args in new[] { new[] { "--local-play" }, new[] { "--api", url },
                new[] { "--api", url, "--local-play", "--check-window" }, new[] { "--local-play", "--local-play", url },
                new[] { "--local-play", "--check-solo-lobby", url }, new[] { "--local-play", "--lobby-port", "123" } })
                Require(LocalPlay.Parse(args) == null, "Mixed launch modes");

            for (int value = -1; value <= 256; value++)
            {
                var packet = value < 0 ? new byte[0] : value == 256 ? new byte[] { 3, 0 } : new[] { (byte)value };
                using (var requests = new PlayRequest())
                using (var response = new MemoryStream(packet))
                {
                    bool invalid = false;
                    try
                    {
                        var reply = LocalPlay.Request(response, requests);
                        Require((int)reply == value, "Wrong play result");
                    }
                    catch (InvalidDataException) { invalid = true; }
                    Require(invalid == (value < 0 || value > 3), "Invalid reply accepted");
                    Require(requests.FlushCount == 1 && requests.Length == 1, "Play request not flushed");
                }
            }
            using (var file = File.OpenRead(Application.ExecutablePath))
            {
                var handle = file.SafeFileHandle.DangerousGetHandle();
                Require(!LocalPlay.PreparePipes(handle, IntPtr.Zero) && !LocalPlay.PreparePipes(IntPtr.Zero, handle) &&
                        !LocalPlay.PreparePipes(handle, handle), "Only two different pipe handles may be used");
            }
            // Exercise both inherited Win32 handles repeatedly. Neither the real
            // launcher nor the master, login form or game is needed here.
            var start = new System.Diagnostics.ProcessStartInfo {
                FileName = Application.ExecutablePath, Arguments = "--check-local-play-pipe",
                UseShellExecute = false, CreateNoWindow = true,
                RedirectStandardInput = true, RedirectStandardOutput = true
            };
            // .NET Framework applies the console encoding to redirected stdin.
            // The test sends raw packets, so the redirected writer must not emit a BOM.
            var inputEncoding = Console.InputEncoding;
            System.Diagnostics.Process worker;
            try
            {
                Console.InputEncoding = new System.Text.UTF8Encoding(false);
                worker = System.Diagnostics.Process.Start(start);
            }
            finally { Console.InputEncoding = inputEncoding; }
            using (worker)
            {
                try
                {
                    var channel = worker.StandardOutput.BaseStream;
                    foreach (byte code in new byte[] { 0, 1, 2, 3 })
                    {
                        var packet = new byte[2];
                        var read = channel.ReadAsync(packet, 0, packet.Length);
                        Require(read.Wait(5000) && read.Result == 1 && packet[0] == 0x50, "Malformed pipe request");
                        worker.StandardInput.BaseStream.WriteByte(code);
                        worker.StandardInput.BaseStream.Flush();
                    }
                    Require(worker.WaitForExit(5000) && worker.ExitCode == 0 && channel.ReadByte() == -1,
                            "Incomplete play handshake");
                }
                finally { if (!worker.HasExited) worker.Kill(); }
            }
        }

        private static void Render(Form form, string file)
        {
            // Windows otherwise clamps simulated 125% and 150% layouts
            // to the current screen size when it creates the window handle.
            var expectedSize = form.ClientSize;
            bool oversized = expectedSize.Width > Screen.PrimaryScreen.Bounds.Width ||
                expectedSize.Height > Screen.PrimaryScreen.Bounds.Height;
            if (oversized) form.TopLevel = false;
            Require(form.Handle != IntPtr.Zero && !form.Visible, "Window should stay hidden");
            if (oversized) form.ClientSize = expectedSize;
            Require(form.ClientSize == expectedSize, "Windows resized the hidden layout " + file + " to " + form.ClientSize);
            foreach (Control control in form.Controls)
            {
                Require(control.Handle != IntPtr.Zero && form.ClientRectangle.Contains(control.Bounds),
                    "Control outside client area " + file + " " + control.Bounds);
                foreach (Control other in form.Controls)
                    if (control.TabIndex < other.TabIndex) Require(!control.Bounds.IntersectsWith(other.Bounds), "Control overlap");
            }
            using (var image = new Bitmap(form.Width, form.Height))
            {
                form.DrawToBitmap(image, form.ClientRectangle);
                image.Save(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, file), ImageFormat.Png);
            }
        }

        private static void TestLayouts()
        {
            var config = new Settings();
            using (var master = new Master(config.Api, new TestHandler()))
            {
                foreach (int scale in new[] {100,125,150})
                {
                    float ratio = scale / 100f;
                    using (var form = new Launcher(config, master, ratio))
                    using (var registration = new RegistrationWindow(master, config.Api, ratio))
                    {
                        Require(form.ClientSize == new Size((int)(780 * ratio), (int)(660 * ratio)), "Unexpected window size");
                        var state = new Availability { Online = true, Registration = true, LobbyOnline = true,
                            LobbyPort = 19001, GameStatus = "大厅在线 · 原版待接入" };
                        form.ShowState(state);
                        using (var font = new Font("Microsoft YaHei UI", 12 * ratio, GraphicsUnit.Pixel))
                        {
                            var flags = TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix;
                        Require(TextRenderer.MeasureText(state.GameStatus, font, Size.Empty, flags).Width <= Launcher.GameStatusWidth * ratio,
                                "Game status trimmed at " + scale);
                            foreach (var line in Launcher.NotReady(state, null).Split(new[] { "\r\n" }, StringSplitOptions.RemoveEmptyEntries))
                                Require(TextRenderer.MeasureText(line, font, Size.Empty, flags).Width <= 400 * ratio,
                                    "Lobby notice line too long at " + scale);
                        }
                        Render(form, "launcher-" + scale + ".png");
                        var inputs = registration.Controls.OfType<TextBox>().OrderBy(c => c.TabIndex).ToArray();
                        Require(inputs.Length == 3 && inputs[0] == registration.ActiveControl &&
                            !inputs[0].UseSystemPasswordChar && inputs[1].UseSystemPasswordChar && inputs[2].UseSystemPasswordChar,
                            "Field order or password masking");
                        Render(registration, "registration-" + scale + ".png");
                    }
                }
            }
        }

        private static void TestService(string origin, bool write)
        {
            var config = Settings.Parse(new [] { "--api", origin });
            Require(config.Api.Host == "127.0.0.1", "Integration checks require a loopback server");
            var start = new System.Diagnostics.ProcessStartInfo
            {
                FileName = typeof(Launcher).Assembly.Location,
                Arguments = "--api " + config.Api.AbsoluteUri + " --check-window",
                UseShellExecute = false, CreateNoWindow = true,
                WindowStyle = System.Diagnostics.ProcessWindowStyle.Hidden
            };
            using (var process = System.Diagnostics.Process.Start(start))
            {
                Require(process != null && process.WaitForExit(12000) && process.ExitCode == 0, "Product startup failed");
                Console.WriteLine("Reunion.exe: standalone process, hidden window rendering and HTTP status passed");
            }
            using (var master = new Master(config.Api))
            {
                var status = master.Status().GetAwaiter().GetResult();
                Require(status.Online, "Cannot reach local service");
                Console.WriteLine("Registration: {0}, game: {1}", status.Registration, status.Game);
                if (!write) return;
                Require(status.Registration, "Registration unavailable");
                string user = "gui_" + Guid.NewGuid().ToString("N").Substring(0,10);
                string pass = Guid.NewGuid().ToString("N");
                using (var dialog = new RegistrationWindow(master, config.Api, 1))
                {
                    Require(dialog.Handle != IntPtr.Zero, "Registration window handle");
                    dialog.Controls["账号"].Text = user;
                    dialog.Controls["密码"].Text = pass;
                    dialog.Controls["确认密码"].Text = "mismatch";
                    SubmitForm(dialog);
                    Require(dialog.Result == null && dialog.Feedback.Contains("不一致"), "Invalid confirmation accepted");
                    dialog.Controls["确认密码"].Text = pass;
                    SubmitForm(dialog);
                    Require(dialog.Result == Registration.Success && dialog.Feedback.Contains("成功"), "Expected HTTP 201 and UI success");
                    Require(dialog.Controls.OfType<Button>().Any(b => b.Text == "完成" && b.AccessibleName == b.Text),
                        "Registration confirmation must announce the updated button name");
                    Require(dialog.Controls["密码"].Text.Length == 0 && dialog.Controls["确认密码"].Text.Length == 0,
                        "Password fields retained after success");
                    Require(!dialog.Visible, "Registration window should stay hidden");
                }
                using (var dialog = new RegistrationWindow(master, config.Api, 1))
                {
                    Require(dialog.Handle != IntPtr.Zero, "Duplicate registration window handle");
                    dialog.Controls["账号"].Text = user.ToUpperInvariant();
                    dialog.Controls["密码"].Text = pass;
                    dialog.Controls["确认密码"].Text = pass;
                    SubmitForm(dialog);
                    Require(dialog.Result == Registration.Duplicate && dialog.Feedback.Contains("已存在"), "Expected HTTP 409 and UI feedback");
                }
                Console.WriteLine("WinForms: confirmation mismatch, HTTP 201, password clearing, case-insensitive duplicate HTTP 409 passed");
            }
        }

        private static void SubmitForm(RegistrationWindow window)
        {
            var submit = window.Submit();
            var timeout = System.Diagnostics.Stopwatch.StartNew();
            while (!submit.IsCompleted)
            {
                if (timeout.Elapsed > TimeSpan.FromSeconds(10)) throw new TimeoutException("Registration test timed out");
                Application.DoEvents();
                Thread.Sleep(10);
            }
            submit.GetAwaiter().GetResult();
        }

        [STAThread]
        private static int Main(string[] args)
        {
            try
            {
                Application.EnableVisualStyles();
                Application.SetCompatibleTextRenderingDefault(false);
                Require(Path.GetFileName(typeof(Launcher).Assembly.Location) == "Reunion.exe",
                    "Tests must load the product executable");
                Require(typeof(Launcher).Assembly.GetManifestResourceNames().SequenceEqual(new[] { "client.json" }),
                    "Only the original file manifest belongs in the launcher executable");
                if (args.Length == 1 && args[0] == "--check-local-play-pipe")
                {
                    foreach (var expected in new[] { PlayReply.Done, PlayReply.Failed, PlayReply.UnsupportedLoadout, PlayReply.Guest })
                        if (LocalPlay.Request() != expected) return 1;
                    return 0;
                }
                if (args.Length == 1 && args[0] == "--check-local-play")
                {
                    TestLocalPlay();
                    Console.WriteLine("Local launcher play requests: {0} assertions passed.", count);
                    return 0;
                }
                if (args.Length == 1 && args[0] == "--check-room-keys")
                {
                    TestRoomChatKeys();
                    Console.WriteLine("Room chat keys: {0} assertions passed.", count);
                    return 0;
                }
                if (args.Length == 1 && args[0] == "--check-room-balance")
                {
                    TestRoomBalance();
                    Console.WriteLine("Room balance: {0} assertions passed.", count);
                    return 0;
                }
                if (args.Length == 1 && args[0] == "--check-view-entry") return OriginalLobby.Open(true, LauncherEntry.View);
                if (args.Length == 1 && args[0] == "--check-lobby-entry") return OriginalLobby.Open(true);
                if (args.Length == 1 && args[0] == "--check-solo-entry") return OriginalLobby.Open(true, LauncherEntry.SoloLobby);
                if (args.Length == 0) { TestContract(); TestLayouts(); }
                else TestService(args[0], args.Length == 2 && args[1] == "--register");
                Console.WriteLine("Launcher: {0} assertions passed, no game process started.", count);
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(error); return 1; }
        }
    }
}
