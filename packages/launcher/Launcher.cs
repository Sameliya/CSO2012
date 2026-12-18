using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using System.Windows.Forms;

[assembly: AssemblyTitle("2012 怀旧启动器")]
[assembly: AssemblyVersion("0.1.0.0")]
[assembly: System.Runtime.CompilerServices.InternalsVisibleTo("LauncherChecks")]

namespace Reunion
{
    internal enum PlayReply : byte { Done, Failed, UnsupportedLoadout, Guest }

    // The local master owns these two standard handles. The launcher never
    // sends command text, identities or game login fields on this channel.
    internal static class LocalPlay
    {
        [DllImport("kernel32.dll")]
        private static extern IntPtr GetStdHandle(int id);
        [DllImport("kernel32.dll")]
        private static extern uint GetFileType(IntPtr handle);
        [DllImport("kernel32.dll")]
        private static extern bool SetHandleInformation(IntPtr handle, uint mask, uint flags);

        internal static bool PreparePipes(IntPtr input, IntPtr output)
        {
            const uint pipe = 3, inherit = 1;
            // Neither the map preview nor the guest launcher should inherit
            // the master's request handles, even when started via PowerShell.
            return input != output && GetFileType(input) == pipe && GetFileType(output) == pipe &&
                   SetHandleInformation(input, inherit, 0) && SetHandleInformation(output, inherit, 0);
        }

        internal static bool PreparePipes() { return PreparePipes(GetStdHandle(-10), GetStdHandle(-11)); }

        internal static Settings Parse(string[] args)
        {
            if (args.Length != 3) return null;
            string address;
            if (args[0] == "--api" && args[2] == "--local-play") address = args[1];
            else if (args[0] == "--local-play" && args[1] == "--api") address = args[2];
            else return null;
            Uri api;
            if (!Uri.TryCreate(address, UriKind.Absolute, out api) || api.Port < 1 ||
                address != "http://127.0.0.1:" + api.Port.ToString(CultureInfo.InvariantCulture) + "/")
                return null;
            return Settings.Parse(new[] { "--api", address });
        }

        internal static PlayReply Request(Stream input, Stream output)
        {
            output.WriteByte(0x50);
            output.Flush();
            // Do not await EOF. The same pipes serve later play requests.
            var reply = new byte[2];
            if (input.Read(reply, 0, reply.Length) != 1 || reply[0] > (byte)PlayReply.Guest)
                throw new InvalidDataException("Invalid local game response");
            return (PlayReply)reply[0];
        }

        internal static PlayReply Request()
        {
            if (!PreparePipes()) throw new IOException("Missing local game pipes");
            using (var input = Console.OpenStandardInput())
            using (var output = Console.OpenStandardOutput())
                return Request(input, output);
        }
    }

    internal static class Program
    {
        [STAThread]
        private static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            const string checkBox = "--check-stock-box=";
            if (args.Length == 1 && args[0].StartsWith(checkBox, StringComparison.Ordinal))
                return OriginalShop.RunBoxCheck(args[0].Substring(checkBox.Length));
            if (args.Length == 1 && (args[0] == "--check-shop-cancel" || args[0] == "--check-shop-test-order"))
                return OriginalShop.Run(true, false, args[0] == "--check-shop-cancel"
                    ? OriginalShop.Test.CancelPurchase : OriginalShop.Test.Purchase);
            if (args.Length == 1 && args[0] == "--check-shop-test-deagle")
                return OriginalShop.Run(true, false, OriginalShop.Test.PurchaseDeagle);
            if (args.Length == 1 && args[0] == "--check-stock-equip-deagle")
                return OriginalShop.Run(true, true, OriginalShop.Test.EquipDeagle);
            if (args.Length == 1 && args[0] == "--check-stock-equip-usp")
                return OriginalShop.Run(true, true, OriginalShop.Test.EquipUsp);
            if (args.Length == 1 && args[0] == "--check-stock-missing-deagle")
                return OriginalShop.Run(true, true, OriginalShop.Test.MissingDeagle);
            if (args.Length == 1 && args[0] == "--check-stock-expire-deagle")
                return OriginalShop.Run(true, true, OriginalShop.Test.ExpireDeagle);
            if (args.Length == 1 && args[0] == "--check-stock-expire-usp")
                return OriginalShop.Run(true, true, OriginalShop.Test.ExpireUsp);
            if (args.Length == 1 && (args[0] == "--shop" || args[0] == "--stock" ||
                                     args[0] == "--check-shop" || args[0] == "--check-stock"))
                return OriginalShop.Run(args[0].StartsWith("--check-", StringComparison.Ordinal),
                                        args[0].EndsWith("-stock", StringComparison.Ordinal));
            if (args.Contains("--original-lobby") || args.Contains("--check-original-lobby"))
                return args.Length == 1 ? OriginalLobby.Run(args[0] == "--check-original-lobby") : 2;
            if (args.Contains("--solo-lobby") || args.Contains("--check-solo-lobby"))
                return args.Length == 1 ? OriginalLobby.Run(args[0] == "--check-solo-lobby", true) : 2;
            if (args.Contains("--room-return") || args.Contains("--check-room-first") || args.Contains("--check-room-start") ||
                args.Contains("--check-room-close") || args.Contains("--check-room-shop") || args.Contains("--check-room-stock"))
            {
                if (args.Length != 1) return 2;
                return OriginalLobby.ReturnToRoom(args[0] == "--room-return" ? RoomReturn.Manual :
                    args[0] == "--check-room-first" ? RoomReturn.CheckFirst :
                    args[0] == "--check-room-shop" ? RoomReturn.CheckShop :
                    args[0] == "--check-room-stock" ? RoomReturn.CheckStock :
                    args[0] == "--check-room-start" ? RoomReturn.CheckStart : RoomReturn.CheckClose);
            }
            ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;
            bool check = args.Contains("--check-window");
            bool localPlay = args.Contains("--local-play");
            try
            {
                var settings = localPlay ? LocalPlay.Parse(args) :
                    Settings.Parse(args.Where(arg => arg != "--check-window").ToArray());
                if (localPlay && (settings == null || !LocalPlay.PreparePipes())) return 2;
                if (check && settings.Api.Host != "127.0.0.1") return 2;
                using (var master = new Master(settings.Api))
                using (var form = new Launcher(settings, master, Skin.DisplayScale(), localPlay))
                {
                    if (check)
                    {
                        if (form.Handle == IntPtr.Zero || form.Visible) return 3;
                        var status = master.Status().GetAwaiter().GetResult();
                        if (!status.Online) return 4;
                        form.ShowState(status);
                        using (var preview = new Bitmap(form.Width, form.Height))
                            form.DrawToBitmap(preview, form.ClientRectangle);
                        return 0;
                    }
                    Application.Run(form);
                }
                return 0;
            }
            catch (ArgumentException error)
            {
                if (!check && !localPlay) MessageBox.Show(error.Message, "启动器设置", MessageBoxButtons.OK, MessageBoxIcon.Warning);
                return 2;
            }
        }
    }

    internal sealed class Launcher : Skin
    {
        internal const int GameStatusWidth = 196;
        private readonly Master master;
        private readonly Settings settings;
        private readonly ClientFiles files;
        private readonly Bitmap art;
        private readonly Timer poll = new Timer { Interval = 12000 };
        private readonly MetalButton play;
        private readonly bool localPlay;
        private Availability state;
        private bool checking, playing;

        internal Launcher(Settings config, Master service, float zoom, bool local = false) : base(zoom, 780, 660)
        {
            localPlay = local;
            settings = config;
            master = service;
            files = new ClientFiles(settings, ClientFiles.DefaultRoot);
            Text = "反恐精英 Online · 2012 怀旧版";
            art = LoadReferenceArt();
            play = AddButton("开始游戏", Finish.Copper, 0, Rect(509,78,154,28), 16, Play);
            AddButton("账号注册", Finish.Tab, 1, Rect(9,157,110,33), 15, OpenRegistration);
            var exit = AddButton("结束", Finish.Graphite, 2, Rect(675,78,93,28), 16, delegate { Close(); });
            AddButton("×", Finish.Close, 3, Rect(756,3,20,20), 12, delegate { Close(); });
            CancelButton = exit;
            poll.Tick += async delegate { await RefreshState(); };
        }

        private static Bitmap LoadReferenceArt()
        {
            string path = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "..", "..", "assets", "launcher-reference.jpg");
            try
            {
                using (var source = File.OpenRead(path))
                using (var image = Image.FromStream(source, false, true))
                    return image.Width >= 1024 && image.Height >= 866 ? new Bitmap(image) : null;
            }
            catch (IOException) { return null; }
            catch (UnauthorizedAccessException) { return null; }
            catch (ArgumentException) { return null; }
            catch (ExternalException) { return null; }
        }

        internal void ShowState(Availability value)
        {
            state = value;
            Invalidate(Rect(120,156,650,35));
        }

        protected override async void OnShown(EventArgs e)
        {
            base.OnShown(e);
            poll.Start();
            await RefreshState();
        }

        private async Task RefreshState()
        {
            if (checking || !play.Enabled) return;
            checking = true;
            try
            {
                var result = await master.Status();
                if (!IsDisposed && play.Enabled) ShowState(result);
            }
            finally { checking = false; }
        }

        private async void OpenRegistration(object sender, EventArgs e)
        {
            if (localPlay && !play.Enabled) return;
            using (var dialog = new RegistrationWindow(master, settings.Api, Zoom))
                dialog.ShowDialog(this);
            if (!IsDisposed) await RefreshState();
        }

        private void Notify(string message)
        {
            MessageBox.Show(this, message, "开始游戏", MessageBoxButtons.OK, MessageBoxIcon.Information);
        }

        internal static string NotReady(Availability value, string issue)
        {
            if (!value.Online) return "连接不到主控服务。请先启动本机服务，再重试。";
            if (issue != null) return issue;
            if (!value.Game && value.LobbyOnline) return
                "自研大厅正在监听 127.0.0.1:" + value.LobbyPort + "。\r\n" +
                "2012 原版的登录和对局尚未接通。\r\n\r\n" +
                (value.Registration ? "可以注册本机账号。" : "本机账号注册暂不可用。");
            if (!value.Game && value.Registration) return
                "本机大厅尚未就绪，暂时无法登录或对局。\r\n可以注册本机账号。";
            if (!value.Game) return "账号注册和游戏登录均不可用。";
            return "2012 原版客户端联调尚未就绪。";
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            // The parent keeps the local service alive while this form runs.
            if (playing && e.CloseReason == CloseReason.UserClosing) e.Cancel = true;
            base.OnFormClosing(e);
        }

        private async Task<PlayReply> RequestLocalGame()
        {
            playing = true;
            Hide();
            try
            {
                return await Task.Run(() => LocalPlay.Request());
            }
            catch (IOException) { return PlayReply.Failed; }
            catch (InvalidDataException) { return PlayReply.Failed; }
            finally
            {
                playing = false;
                if (!IsDisposed && !Disposing)
                {
                    Show();
                    Activate();
                }
            }
        }

        private async void Play(object sender, EventArgs e)
        {
            if (!play.Enabled) return;
            play.Enabled = false;
            play.Text = "正在检查…";
            try
            {
                var latest = await master.Status();
                string issue = await Task.Run(() => files.Check());
                if (IsDisposed) return;
                ShowState(latest);
                if (issue != null || !latest.Online || !latest.LobbyOnline || latest.Game)
                {
                    Notify(NotReady(latest, issue));
                    return;
                }
                if (localPlay)
                {
                    play.Text = "游戏进行中";
                    var reply = await RequestLocalGame();
                    if (IsDisposed || reply == PlayReply.Done) return;
                    if (reply != PlayReply.Guest)
                    {
                        Notify(reply == PlayReply.UnsupportedLoadout
                            ? "本机对局暂不支持当前配装。"
                            : "本机游戏未能正常运行，请重试。");
                        return;
                    }
                }
                const string instructions =
                    "你将以临时访客身份进入 2012 原版大厅，无需登录。\r\n\r\n" +
                    "请在 35 秒内依次双击“怀旧服”、“自由频道 2”和“巨树”，\r\n" +
                    "然后单击“准备完毕”。你将接任房主，看到原版房间。\r\n\r\n" +
                    "房间默认有 9 名 BOT。可单击聊天框，输入 /bot 4 并回车来改人数。\r\n" +
                    "可设 1 至 11 名，/bot 0 关闭 BOT。单人开局至少需要 1 名 BOT。\r\n" +
                    "请在 35 秒内单击“开始游戏”进图，或按 Esc 离房。\r\n\r\n" +
                    "本局共 13 回合，每回合 2 分钟，不发奖励。使用原包 Witch 和红色 USP\r\n" +
                    "外观，按普通僵尸和 USP 规则对战。按 Esc 释放鼠标，再按一次退出。\r\n" +
                    "整局结束或中途退出后都可回房再开。";
                if (MessageBox.Show(this, instructions, "开始本机对局", MessageBoxButtons.OKCancel,
                                    MessageBoxIcon.Information) != DialogResult.OK) return;
                play.Text = "游戏进行中";
                int code = await Task.Run(() => OriginalLobby.Open(false, LauncherEntry.SoloLobby));
                if (code != 0 && !IsDisposed)
                    Notify("大厅操作超时或本机对局中断。请重新点击“开始游戏”重试。");
            }
            catch (System.ComponentModel.Win32Exception) { if (!IsDisposed) Notify("无法打开原版大厅。"); }
            catch (InvalidOperationException) { if (!IsDisposed) Notify("无法检查客户端，请稍后重试。"); }
            finally
            {
                if (!IsDisposed)
                {
                    play.Text = "开始游戏";
                    play.Enabled = true;
                }
            }
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            var g = e.Graphics;
            g.InterpolationMode = InterpolationMode.HighQualityBicubic;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            Gradient(g, Rect(0,0,780,156), Color.FromArgb(52,53,55), Color.FromArgb(16,17,20));
            if (art != null)
            {
                g.DrawImage(art, Rect(0,0,430,156), 0,0,564,204,GraphicsUnit.Pixel);
                var fade = Rect(338,0,93,156);
                using (var alpha = new LinearGradientBrush(fade, Color.FromArgb(0,24,25,28), Color.FromArgb(24,25,28), 0f))
                {
                    alpha.WrapMode = WrapMode.TileFlipX;
                    g.FillRectangle(alpha, fade);
                }
                using (var fill = new LinearGradientBrush(Rect(430,0,180,156), Color.FromArgb(24,25,28), Color.FromArgb(0,24,25,28), 0f))
                {
                    fill.WrapMode = WrapMode.TileFlipX;
                    g.FillRectangle(fill, Rect(430,0,179,156));
                }
            }
            else
                Caption(g,"反恐精英 Online",24,true,Rect(22,30,440,42),Color.Gainsboro);
            Caption(g,"2012",28,true,Rect(510,26,84,40),Color.FromArgb(225,226,226));
            g.DrawLine(Pens.DimGray,Px(596),Px(37),Px(596),Px(58));
            Caption(g,"怀 旧 版",16,true,Rect(612,32,144,31),Color.FromArgb(224,193,144));

            // The blank notice, illustration and news areas follow the source layout.
            g.FillRectangle(Brushes.Black,Rect(0,156,780,504));
            if (art != null)
                g.DrawImage(art, Rect(0,191,780,469), 0,251,1024,615,GraphicsUnit.Pixel);
            else
                Gradient(g, Rect(0,191,780,469), Color.FromArgb(41,40,38), BackColor);
            g.FillRectangle(Brushes.Black,Rect(19,427,246,215));
            DrawEmptyPanel(g,Rect(20,428,244,214),Color.FromArgb(17,17,18),Color.FromArgb(47,47,48));
            g.FillRectangle(Brushes.Gainsboro,Rect(275,427,487,215));
            DrawEmptyPanel(g,Rect(275,428,486,214),Color.FromArgb(237,237,237),Color.FromArgb(201,201,201));

            Gradient(g, Rect(8,156,764,17), Color.FromArgb(68,68,69), Color.FromArgb(37,37,38));
            Gradient(g, Rect(8,173,764,18), Color.FromArgb(22,22,23), Color.FromArgb(13,13,14));
            g.DrawLine(Pens.Gray,Px(8),Px(156),Px(771),Px(156));
            g.DrawLine(Pens.DimGray,Px(8),Px(190),Px(771),Px(190));
            string registration = state == null ? "正在连接主控…" :
                !state.Online ? "主控未连接" : state.Registration ? "注册服务可用" : "注册服务未就绪";
            Color led = state == null ? Color.Gray : !state.Online ? Color.FromArgb(250,123,97) :
                state.Registration ? Color.FromArgb(144,209,106) : Color.FromArgb(235,185,91);
            using (var ink = new SolidBrush(led)) g.FillEllipse(ink, Rect(409,170,7,7));
            Caption(g, registration, 12, false, Rect(424,157,121,33),Color.Gainsboro);
            g.DrawLine(Pens.DimGray, Px(550), Px(166), Px(550), Px(181));
            string game = state == null || !state.Online ? "游戏状态未知" :
                localPlay && state.LobbyOnline && !state.Game ? "本机游戏登录可用" :
                state.Game ? "原版待接入" : state.GameStatus ?? "游戏连接尚未就绪";
            Caption(g, game, 12, false, Rect(568,157,GameStatusWidth,33),Color.Gainsboro);
        }
        private void DrawEmptyPanel(Graphics g, Rectangle box, Color color, Color border)
        {
            using (var path = Round(box.X,box.Y,box.Width-1,box.Height-1,Px(5)))
            using (var fill = new SolidBrush(color))
            using (var edge = new Pen(border, Px(2)))
            {
                g.FillPath(fill,path);
                g.DrawPath(edge,path);
            }
        }
        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                poll.Dispose();
                if (art != null) art.Dispose();
            }
            base.Dispose(disposing);
        }
    }
}
