using System;
using System.Drawing;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Reunion
{
    // OriginalSurface owns the GameUI image. The two account edits and the
    // service strip stay in the launcher process where the credentials are entered.
    internal sealed class GameSignIn : Form
    {
        private const string Scope = "本机怀旧服  ·  仅使用本启动器新注册的账号，禁止输入官方账号或密码";
        private const string Help = "登录后进入巨树房间。35 秒内点“开始游戏”，可在聊天框输入 /bot 4 改人数。";
        private const string BattleScope = "仅使用这台朋友服的专用账号 · 请勿输入官方账号或其他服务的密码";
        private const string BattleHelp = "登录后等待另一名玩家登录。新玩家可点击游戏内的注册按钮。";
        private readonly OriginalSurface surface = new OriginalSurface();
        private readonly Rectangle[] boxes = new Rectangle[7];
        private readonly TextBox account, secret;
        private readonly Label hint;
        private readonly Button sideAction;
        private readonly Stream input, output;
        private readonly string mode;
        private readonly Func<byte[], int> exchange;
        private readonly Action interrupt;
        private bool waiting, finished, registering;
        private int result = 1, attempts;
        private bool Battle { get { return exchange != null; } }
        internal bool Accepted { get; private set; }
        internal Exception Failure { get; private set; }

        [DllImport("kernel32.dll")] private static extern IntPtr GetStdHandle(int handle);
        [DllImport("kernel32.dll")] private static extern int GetFileType(IntPtr handle);
        [STAThread]
        private static int Main(string[] args)
        {
            if (args.Length != 1 || Array.IndexOf(new[] { "--local", "--check-login", "--check-taken",
                "--check-guest", "--check-cancel" }, args[0]) < 0 ||
                GetFileType(GetStdHandle(-10)) != 3 || GetFileType(GetStdHandle(-11)) != 3) return 2;
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.SetUnhandledExceptionMode(UnhandledExceptionMode.ThrowException);
            try
            {
                using (var source = Console.OpenStandardInput())
                using (var destination = Console.OpenStandardOutput())
                using (var window = new GameSignIn(source, destination, args[0]))
                {
                    if (args[0] == "--local") Application.Run(window);
                    else
                    {
                        if (window.Handle == IntPtr.Zero || window.Visible) return 2;
                        window.BeginInvoke(new Action(window.Check));
                        Application.Run();
                    }
                    return window.result;
                }
            }
            catch (Exception) { return 1; } // Do not log form or transport data.
        }

        private byte[] Read(int count)
        {
            var bytes = new byte[count];
            for (int used = 0; used < count; )
            {
                int n = input.Read(bytes, used, count - used);
                if (n <= 0) throw new EndOfStreamException();
                used += n;
            }
            return bytes;
        }

        internal GameSignIn(Stream frame, Func<byte[], int> authenticate, Action abort, bool hidden)
            : this(frame, null, hidden ? "--check-battle" : "--battle", authenticate, abort) { }

        private GameSignIn(Stream source, Stream destination, string runMode,
                           Func<byte[], int> authenticate = null, Action abort = null)
        {
            input = source;
            output = destination;
            mode = runMode;
            exchange = authenticate;
            interrupt = abort;
            if (Encoding.ASCII.GetString(Read(8)) != "LOCAL12\0") throw new InvalidDataException();
            for (int i = 0; i < boxes.Length; i++)
            {
                byte[] region = Read(8);
                boxes[i] = new Rectangle(BitConverter.ToUInt16(region, 0), BitConverter.ToUInt16(region, 2),
                    BitConverter.ToUInt16(region, 4), BitConverter.ToUInt16(region, 6));
                if (boxes[i].Width < 30 || boxes[i].Height < 12 ||
                    !new Rectangle(322, 282, 379, 203).Contains(boxes[i])) throw new InvalidDataException();
                for (int j = 0; j < i; j++) if (boxes[i].IntersectsWith(boxes[j])) throw new InvalidDataException();
            }
            TopLevel = mode == "--local" || mode == "--battle";
            Text = Battle ? "2012 · 朋友服游戏登录" : "2012 本机怀旧服 · 游戏登录 · 仅限本机账号";
            StartPosition = FormStartPosition.CenterScreen;
            AutoScaleMode = AutoScaleMode.None;
            Font = new Font("Microsoft YaHei UI", 13, GraphicsUnit.Pixel);
            BackColor = Color.FromArgb(21, 24, 27);
            ForeColor = Color.White;
            MinimumSize = new Size(690, 610);
            KeyPreview = true;
            var area = Screen.PrimaryScreen.WorkingArea;
            int units = Math.Max(160, Math.Min(256, Math.Min((area.Width-24)/4, (area.Height-104)/3)));
            ClientSize = new Size(4 * units, 3 * units + 62);
            var strip = new Panel { Dock = DockStyle.Top, Height = 62, Padding = new Padding(14, 4, 14, 4) };
            var scope = new Label { Text = Battle ? BattleScope : Scope, Dock = DockStyle.Top, Height = 27, ForeColor = Color.Wheat,
                TextAlign = ContentAlignment.MiddleLeft };
            hint = new Label { Text = Battle ? BattleHelp : Help, Dock = DockStyle.Fill, TextAlign = ContentAlignment.MiddleLeft,
                               ForeColor = Color.Gainsboro };
            sideAction = new Button { Text = Battle ? "创建账号" : "临时访客", Dock = DockStyle.Right, Width = 102,
                TabIndex = 2, FlatStyle = FlatStyle.Flat, UseVisualStyleBackColor = false, Visible = !Battle };
            sideAction.FlatAppearance.BorderColor = Color.FromArgb(97, 107, 118);
            sideAction.Click += async delegate {
                if (Battle) { if (registering) await Submit(2); }
                else Finish(2);
            };
            strip.Controls.Add(hint);
            strip.Controls.Add(scope);
            strip.Controls.Add(sideAction);
            surface.TabIndex = 0;
            strip.TabIndex = 1;
            Controls.Add(surface);
            Controls.Add(strip);
            surface.Present(Read(OriginalSurface.FrameBytes), true);
            account = Field(Battle ? "朋友服专用账号" : "本机账号", false);
            secret = Field(Battle ? "朋友服专用密码" : "本机密码", true);
            surface.Resize += delegate { PositionFields(); };
            surface.NativeClick += delegate(int x, int y, bool twice) {
                if (!twice) ActivateAt(new Point(x,y));
            };
            PositionFields();
            Shown += delegate { PositionFields(); account.Focus(); };
        }

        private TextBox Field(string label, bool mask)
        {
            var box = new TextBox { Name = label, AccessibleName = label, TabIndex = mask ? 1 : 0,
                BackColor = Color.FromArgb(236,236,236), ForeColor = Color.Black, BorderStyle = BorderStyle.None,
                UseSystemPasswordChar = mask, MaxLength = mask ? 64 : 32, ImeMode = ImeMode.Disable,
                AllowDrop = false, AutoCompleteMode = AutoCompleteMode.None, AutoCompleteSource = AutoCompleteSource.None };
            surface.Controls.Add(box);
            return box;
        }

        private void PositionFields()
        {
            Rectangle v = surface.Viewport;
            if (v.Width < 1) return;
            for (int i = 0; i < 2; i++)
            {
                TextBox field = i == 0 ? account : secret;
                Rectangle b = boxes[i];
                int h = field.PreferredHeight;
                field.SetBounds(v.X + b.Left * v.Width / 1024 + 4,
                    v.Y + (b.Top * 2 + b.Height) * v.Height / 1536 - h/2,
                    Math.Max(20, b.Width * v.Width / 1024 - 9), h);
            }
        }

        private async void ActivateAt(Point p)
        {
            if (waiting || finished) return;
            if (boxes[0].Contains(p)) account.Focus();
            else if (boxes[1].Contains(p)) secret.Focus();
            else if (boxes[2].Contains(p))
            {
                if (registering) SetRegistration(false, BattleHelp);
                else await Submit();
            }
            else if (boxes[3].Contains(p) || new Rectangle(667,291,21,22).Contains(p)) Finish(0);
            else if (boxes[4].Contains(p))
            {
                if (Battle) SetRegistration(true, "输入专用账号和密码，再点“创建账号”。点游戏内的登录按钮可返回。");
                else hint.Text = "请先返回启动器，单击“账号注册”创建本机账号。";
            }
            else if (boxes[5].Contains(p)) hint.Text = Battle ? "请向这台朋友服的房主咨询密码问题。" :
                "本机服未提供密码找回。请勿输入官方账号或密码。";
            else if (boxes[6].Contains(p)) hint.Text = Battle ? "加入器不保存密码。" : "本机服不保存登录信息。";
        }

        private void SetRegistration(bool value, string message)
        {
            if (registering != value) ClearSecret();
            registering = value;
            sideAction.Visible = value;
            hint.Text = message;
            account.Focus();
        }

        private void ClearSecret()
        {
            secret.Clear();
            secret.ClearUndo();
        }

        protected override bool ProcessCmdKey(ref Message msg, Keys key)
        {
            if (key == Keys.Escape) { Finish(0); return true; }
            if (key == Keys.Enter && !sideAction.Focused)
            {
                if (account.Focused && secret.TextLength == 0) secret.Focus();
                else if (registering) sideAction.Focus();
                else ActivateAt(boxes[2].Location);
                return true;
            }
            return base.ProcessCmdKey(ref msg, key);
        }

        private void Send(byte[] frame)
        {
            try { output.Write(frame, 0, frame.Length); output.Flush(); }
            finally { Array.Clear(frame, 0, frame.Length); }
        }

        private async Task<int> Submit(byte action = 1)
        {
            if (waiting || finished) return -1;
            if (!Regex.IsMatch(account.Text, @"\A[A-Za-z0-9_]{4,16}\z"))
            {
                hint.Text = Battle ? "专用账号为 4 至 16 位英文字母、数字或下划线。" :
                    "本机账号为 4 至 16 位字母、数字或下划线。";
                account.Focus();
                return -1;
            }
            if (!Regex.IsMatch(secret.Text, @"\A[!-~]{8,32}\z"))
            {
                hint.Text = Battle ? "专用密码为 8 至 32 位可见英文字符，不含空格。" :
                    "本机密码为 8 至 32 位可见英文字符，不含空格。";
                secret.Focus();
                return -1;
            }
            waiting = true;
            sideAction.Enabled = account.Enabled = secret.Enabled = false;
            hint.Text = Battle ? (action == 2 ? "正在注册朋友服专用账号…" : "正在登录朋友服…") : "正在验证本机账号…";
            var packet = new byte[51];
            packet[0] = action;
            packet[1] = (byte)account.TextLength;
            packet[2] = (byte)secret.TextLength;
            Encoding.ASCII.GetBytes(account.Text,0,packet[1],packet,3);
            Encoding.ASCII.GetBytes(secret.Text,0,packet[2],packet,19);
            ClearSecret();
            int status;
            if (Battle)
            {
                try
                {
                    status = await Task.Run(delegate {
                        try { return exchange(packet); }
                        finally { Array.Clear(packet, 0, packet.Length); }
                    });
                }
                catch (Exception error)
                {
                    if (!finished) { Failure = error; waiting = false; Finish(0); }
                    return -2;
                }
                if (finished) return -2;
            }
            else
            {
                Send(packet);
                status = await Task.Run(() => input.ReadByte());
                if (status < 0 || status > 4) throw new InvalidDataException();
            }
            waiting = false;
            if (status == 0 && action == 1) { Finish(1); return 0; }
            if (status == 0)
            {
                sideAction.Enabled = account.Enabled = secret.Enabled = true;
                SetRegistration(false, "注册成功。请输入刚设置的密码，然后登录。");
                secret.Focus();
                return 0;
            }
            hint.Text = StatusMessage(action, status);
            sideAction.Enabled = !Battle;
            if (++attempts < 12)
            {
                sideAction.Enabled = account.Enabled = secret.Enabled = true;
                if (action == 2 && status == 1) account.Focus();
                else secret.Focus();
            }
            else hint.Text = "本次登录尝试已达上限。请关闭窗口后稍候再试。";
            return status;
        }

        private string StatusMessage(byte action, int status)
        {
            if (!Battle)
                return status == 1 ? "本机账号或密码有误，请重新输入。" :
                    status == 2 ? "这个角色已经在线，请先退出原来的对局。" :
                    status == 3 ? "登录过于频繁，稍后再试。" : "本机账号服务不可用，请返回启动器。";
            switch (status)
            {
                case 1: return action == 2 ? "这个专用账号已注册，请换一个账号或返回登录。" : "账号或密码有误，请重新输入。";
                case 2: return "这个角色已经在线，请在其他窗口退出后重试。";
                case 3: return "请求过于频繁，请稍后再试。";
                case 5: return "双人模式只支持初始装备，请切回默认配装后重试。";
                default: return "账号服务暂不可用，请稍后再试。";
            }
        }

        private void Finish(byte action)
        {
            if (finished || (waiting && !Battle)) return;
            Complete(action);
            if (TopLevel) Close();
            else Application.ExitThread();
        }

        private void Complete(byte action)
        {
            finished = true;
            ClearSecret();
            account.Clear();
            if (Battle)
            {
                Accepted = action == 1;
                if (waiting) interrupt();
            }
            else if (action != 1)
            {
                var packet = new byte[51];
                packet[0] = action;
                Send(packet);
            }
            result = 0;
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            if (!finished)
            {
                if (waiting && !Battle) { e.Cancel = true; return; }
                Complete(0);
            }
            base.OnFormClosing(e);
        }

        private void VerifyFields()
        {
            PositionFields();
            if (!secret.UseSystemPasswordChar || secret.Bounds.IntersectsWith(account.Bounds) ||
                !surface.ClientRectangle.Contains(secret.Bounds) || !surface.ClientRectangle.Contains(account.Bounds))
                throw new InvalidDataException();
        }

        internal void RunAccountCheck(byte[][] steps)
        {
            if (mode != "--check-battle" || Handle == IntPtr.Zero || Visible) throw new InvalidDataException();
            BeginInvoke(new Action(async delegate {
                try
                {
                    VerifyFields();
                    foreach (byte[] step in steps)
                    {
                        byte action = step[1];
                        if (action == 0) { Finish(0); return; }
                        SetRegistration(action == 2, BattleHelp);
                        account.Text = Encoding.ASCII.GetString(step, 4, step[2]);
                        if (await Submit(action) != -1) throw new InvalidDataException();
                        secret.Text = Encoding.ASCII.GetString(step, 20, step[3]);
                        int expected = step[0];
                        Array.Clear(step, 0, step.Length);
                        if (await Submit(action) != expected || secret.TextLength != 0) throw new InvalidDataException();
                    }
                    if (!finished) throw new InvalidDataException();
                }
                catch (Exception)
                {
                    if (Failure == null) Failure = new InvalidDataException("便携账号输入预检未通过。");
                    Finish(0);
                }
            }));
            Application.Run();
        }

        private async void Check()
        {
            VerifyFields();
            if (mode == "--check-cancel" || mode == "--check-guest")
            {
                Finish(mode == "--check-guest" ? (byte)2 : (byte)0);
                return;
            }
            var test = Read(51);
            try
            {
                account.Text = Encoding.ASCII.GetString(test,3,test[1]).ToUpperInvariant();
                if (!Regex.IsMatch(account.Text, @"\AGAME_[0-9A-F]{8}\z")) throw new InvalidDataException();
                if (await Submit() != -1) throw new InvalidDataException();
                secret.Text = new string('!', 16);
                if (await Submit() != 1 || secret.TextLength != 0 || !account.Enabled) throw new InvalidDataException();
                secret.Text = Encoding.ASCII.GetString(test,19,test[2]);
                int status = await Submit();
                if (mode == "--check-taken")
                {
                    if (status != 2 || secret.TextLength != 0) throw new InvalidDataException();
                    Finish(0);
                }
                else if (status != 0) throw new InvalidDataException();
            }
            finally { Array.Clear(test,0,test.Length); }
        }
    }
}
