using System;
using System.IO;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Reunion.Battle
{
    internal sealed class JoinWindow : Skin
    {
        private enum Stage { Idle, Preparing, Connecting, Commerce, Waiting, Playing }
        private enum Choice { Shop, Stock, Ready }
        private static readonly string Root = AppDomain.CurrentDomain.BaseDirectory;
        private static readonly Encoding Utf8 = new UTF8Encoding(false, true);
        private readonly TextBox invite;
        private readonly Label feedback, accountDetails;
        private readonly MetalButton browse, start, shop, stock, ready, leave;
        private readonly ToolTip detail = new ToolTip();
        private Stage stage;
        private CancellationTokenSource operation;
        private TaskCompletionSource<Choice> preparationChoice;
        private bool installed;
        private bool InPreparation { get { return stage == Stage.Commerce || stage == Stage.Waiting; } }

        [DllImport("kernel32.dll")] private static extern IntPtr GetStdHandle(int handle);
        [DllImport("kernel32.dll")] private static extern int GetFileType(IntPtr handle);

        [STAThread]
        private static int Main(string[] args)
        {
            if (args.Length > 0)
            {
                if (args.Length != 1 || GetFileType(GetStdHandle(-10)) != 3) return 2;
                var command = args[0];
                if (command == "--account-check" || command == "--account-both" || command == "--account-probe")
                    return GetFileType(GetStdHandle(-11)) == 3 ? CheckAccount(command.Substring(10), false) : 2;
                if (command == "--store-check" || command == "--store-both" || command == "--store-probe")
                    return GetFileType(GetStdHandle(-11)) == 3 ? CheckAccount(command.Substring(8), true) : 2;
                if (command != "--prepare" && command != "--check" && command != "--both" && command != "--probe")
                    return 2;
                using (var input = new StreamReader(Console.OpenStandardInput(), Utf8))
                using (var output = new StreamWriter(Console.OpenStandardOutput(), Utf8) { AutoFlush = true })
                using (var errors = new StreamWriter(Console.OpenStandardError(), Utf8) { AutoFlush = true })
                {
                    try
                    {
                        string line = input.ReadLine();
                        if (command == "--prepare")
                        {
                            OriginalFiles.Prepare(Root, line);
                            output.WriteLine("原版文件校验通过。");
                            return 0;
                        }
                        string invitation = line == null ? null : line.Trim();
                        if (BattleLink.ValidateInvitation(invitation, true))
                            throw new InvalidDataException("账号房间需要选择对应的便携预检模式。");
                        SeatProcess.Run(Root, invitation, command.Substring(2), output.WriteLine,
                                        CancellationToken.None, delegate { }, output.WriteLine);
                        return 0;
                    }
                    catch (Exception error) { errors.WriteLine(ErrorMessage(error)); return 1; }
                }
            }
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            using (var form = new JoinWindow()) Application.Run(form);
            return 0;
        }

        private static string ReadAccountInvitation(Stream input)
        {
            var header = new byte[101];
            try
            {
                for (int at = 0; at < header.Length;)
                {
                    int read = input.Read(header, at, header.Length - at);
                    if (read <= 0) throw new InvalidDataException("账号预检缺少完整邀请。");
                    at += read;
                }
                if (header[100] != '\n') throw new InvalidDataException("账号预检缺少完整邀请。");
                return Encoding.ASCII.GetString(header, 0, 100);
            }
            finally { Array.Clear(header, 0, header.Length); }
        }

        private static bool ShowSignIn(JoinWindow owner, Stream frame, Func<byte[], int> exchange, Action abort,
                                       byte[][] steps = null)
        {
            using (var login = new GameSignIn(frame, exchange, abort, steps != null))
            {
                if (steps == null) login.ShowDialog(owner);
                else login.RunAccountCheck(steps);
                if (login.Failure != null) throw login.Failure;
                return login.Accepted;
            }
        }

        private static int CheckAccount(string mode, bool store)
        {
            using (var input = Console.OpenStandardInput())
            using (var output = new StreamWriter(Console.OpenStandardOutput(), Utf8) { AutoFlush = true })
            using (var errors = new StreamWriter(Console.OpenStandardError(), Utf8) { AutoFlush = true })
            {
                try
                {
                    string invitation = ReadAccountInvitation(input);
                    if (!BattleLink.ValidateInvitation(invitation, true))
                        throw new InvalidDataException("账号预检仅接受本机账号房间。");
                    Application.EnableVisualStyles();
                    Application.SetCompatibleTextRenderingDefault(false);
                    Application.SetUnhandledExceptionMode(UnhandledExceptionMode.ThrowException);
                    byte[] actions = null;
                    Func<BattlePreparation, bool> prepare = null;
                    if (store) prepare = preparation => preparation.RunCheck(actions, output.WriteLine);
                    SeatProcess.Run(Root, invitation, mode, output.WriteLine, CancellationToken.None, delegate { },
                        output.WriteLine, (frame, exchange, abort) =>
                        {
                            byte[][] steps = BattleAccount.ReadCheckSteps(input, !store);
                            try
                            {
                                if (store) actions = BattleAccount.ReadStoreActions(input);
                                return ShowSignIn(null, frame, exchange, abort, steps);
                            }
                            finally { BattleAccount.ClearCheckSteps(steps); }
                        }, delegate { }, prepare);
                    return 0;
                }
                catch (Exception error) { errors.WriteLine(ErrorMessage(error)); return 1; }
            }
        }

        private JoinWindow() : base(Math.Max(.85f, DisplayScale()), 536, 340)
        {
            Text = "2012 · 加入对局";
            ForeColor = Color.White;
            ShowIcon = false;
            var close = AddButton("关闭", Finish.Close, 4, Rect(490, 12, 32, 30), 13, delegate { Close(); });
            CancelButton = close;
            browse = AddButton("选择原包", Finish.Graphite, 2, Rect(378, 87, 126, 33), 14, Browse);
            invite = new TextBox {
                Bounds = Rect(43, 176, 448, 26), BorderStyle = BorderStyle.None,
                Font = Face(16, false), BackColor = Color.FromArgb(9,10,11),
                ForeColor = Color.WhiteSmoke, UseSystemPasswordChar = true, MaxLength = 110,
                TabIndex = 0, AccessibleName = "本场邀请"
            };
            Controls.Add(invite);
            start = AddButton("加入对局", Finish.Copper, 1, Rect(352, 263, 152, 49), 19, Start);
            AcceptButton = start;
            feedback = new Label {
                Bounds = Rect(32, 251, 304, 72), ForeColor = Color.FromArgb(208,209,210),
                Font = Face(13, false), TextAlign = ContentAlignment.MiddleLeft, AutoEllipsis = true,
                AccessibleName = "连接状态"
            };
            Controls.Add(feedback);
            accountDetails = new Label {
                Bounds = Rect(32, 334, 472, 65), ForeColor = Color.FromArgb(235,220,192),
                Font = Face(13, false), TextAlign = ContentAlignment.TopLeft,
                AccessibleName = "账号余额和持有物", Visible = false
            };
            Controls.Add(accountDetails);
            shop = AddButton("商店", Finish.Graphite, 5, Rect(32, 263, 101, 41), 15,
                delegate { SelectPreparation(Choice.Shop); });
            stock = AddButton("我的信息", Finish.Graphite, 6, Rect(143, 263, 112, 41), 15,
                delegate { SelectPreparation(Choice.Stock); });
            ready = AddButton("准备", Finish.Copper, 7, Rect(265, 263, 105, 41), 15,
                delegate { SelectPreparation(Choice.Ready); });
            leave = AddButton("退出本场", Finish.Graphite, 8, Rect(380, 263, 124, 41), 15,
                delegate { CancelOperation(); });
            UpdateControls();
            Shown += async delegate {
                if (Directory.Exists(Path.Combine(Root, @".local\host\runtime")))
                    await Prepare(null);
                else
                {
                    Status("首次使用请先选择你本机的 cso2012.zip。");
                    browse.Focus();
                }
            };
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            var g = e.Graphics;
            Gradient(g, Rect(0, 0, 536, 63), Color.FromArgb(61,63,66), Color.FromArgb(26,27,30));
            g.DrawRectangle(Pens.DimGray, 0, 0, Width - 1, Height - 1);
            using (var line = new Pen(Color.FromArgb(177,108,77), Px(2)))
                g.DrawLine(line, 1, Px(63), Width - 2, Px(63));
            Caption(g, "2012   /   生命之树", 22, true, Rect(31, 0, 260, 63), Color.WhiteSmoke);
            Caption(g, "生化模式  ·  13 回合", 14, false, Rect(288, 3, 189, 60), Color.Silver);
            Caption(g, installed ? "2012 国服原包已通过校验" : "准备 2012 国服原包", 16, true,
                Rect(32, 84, 330, 38), Color.FromArgb(235,220,192));
            Caption(g, "本场邀请", 14, false, Rect(32, 130, 315, 28), Color.Gainsboro);
            using (var fill = new SolidBrush(invite.BackColor)) g.FillRectangle(fill, Rect(32, 165, 472, 42));
            g.DrawRectangle(Pens.DimGray, Rect(32, 165, 472, 42));
            Caption(g, "请粘贴房主发来的一次性邀请。账号房使用朋友服专用账号。", 13, false,
                Rect(32, 213, 472, 23), Color.Silver);
            g.DrawLine(Pens.Black, Px(32), Px(243), Px(504), Px(243));
            if (accountDetails.Visible)
                g.DrawLine(Pens.Black, Px(32), Px(InPreparation ? 373 : 325), Px(504), Px(InPreparation ? 373 : 325));
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            base.OnFormClosing(e);
            if (operation == null || e.CloseReason != CloseReason.UserClosing) return;
            e.Cancel = true;
            if (stage == Stage.Playing)
                Status("请在游戏窗口离场，或等服务器完成本场结算。");
            else if (!operation.IsCancellationRequested)
                Status(InPreparation ? "请先点“退出本场”。" : stage == Stage.Preparing ? "请先点“取消准备”。" : "请先点“取消连接”。");
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing) detail.Dispose();
            base.Dispose(disposing);
        }

        private void UpdateControls()
        {
            bool idle = stage == Stage.Idle;
            invite.Enabled = browse.Enabled = idle;
            start.Text = stage == Stage.Preparing ? "取消准备" : stage == Stage.Connecting ? "取消连接" :
                         stage == Stage.Playing ? "对局进行中" : "加入对局";
            start.Visible = !InPreparation;
            start.Enabled = idle ? installed : !InPreparation && stage != Stage.Playing && !operation.IsCancellationRequested;
            shop.Visible = stock.Visible = ready.Visible = leave.Visible = InPreparation;
            shop.Enabled = stock.Enabled = ready.Enabled = stage == Stage.Commerce && preparationChoice != null;
            leave.Enabled = InPreparation && !operation.IsCancellationRequested;
            AcceptButton = idle ? start : null;
            UpdateLayout();
        }

        private void UpdateLayout()
        {
            feedback.Bounds = InPreparation ? Rect(32, 312, 472, 53) : Rect(32, 251, 304, 72);
            accountDetails.Bounds = Rect(32, InPreparation ? 382 : 334, 472, 65);
            ClientSize = new Size(Px(536), Px(InPreparation ? 458 : accountDetails.Text.Length > 0 ? 414 : 340));
            Invalidate();
        }

        private void Status(string message)
        {
            feedback.Text = message;
            detail.SetToolTip(feedback, message);
        }

        private void ShowBalance(string message)
        {
            accountDetails.Text = message;
            accountDetails.Visible = !String.IsNullOrEmpty(message);
            detail.SetToolTip(accountDetails, message);
            UpdateLayout();
        }

        private static string ErrorMessage(Exception error)
        {
            if (error is InvalidDataException || error is IOException) return error.Message;
            if (error is UnauthorizedAccessException) return "没有访问权限，请使用可写的本机安装目录。";
            if (error is DecoderFallbackException) return "无法读取文本，请使用 UTF-8。";
            if (error is ArgumentException || error is NotSupportedException) return "无法读取所选文件，请检查路径和原包格式。";
            return "操作失败，请检查加入器和房间状态。";
        }

        private CancellationToken Begin(Stage next)
        {
            operation = new CancellationTokenSource();
            stage = next;
            ActiveControl = null;
            UpdateControls();
            return operation.Token;
        }

        private void End()
        {
            operation.Dispose();
            operation = null;
            preparationChoice = null;
            stage = Stage.Idle;
            UpdateControls();
        }

        private void CancelOperation()
        {
            if (operation == null || operation.IsCancellationRequested) return;
            operation.Cancel();
            UpdateControls();
            Status("正在取消…");
        }

        private void SelectPreparation(Choice choice)
        {
            if (stage != Stage.Commerce || preparationChoice == null || operation.IsCancellationRequested) return;
            var pending = preparationChoice;
            preparationChoice = null;
            if (choice == Choice.Ready)
            {
                stage = Stage.Waiting;
                Status("正在向房间确认准备…");
            }
            else Status("正在打开原版" + (choice == Choice.Stock ? "仓库…" : "商店…"));
            UpdateControls();
            pending.SetResult(choice);
        }

        private bool RunPreparation(BattlePreparation preparation, CancellationToken cancel)
        {
            string message = "账号已登录。可以查看商店或仓库，完成后点击“准备”。";
            for (;;)
            {
                cancel.ThrowIfCancellationRequested();
                var choiceTask = (Task<Choice>)Invoke((Func<Task<Choice>>)delegate {
                    stage = Stage.Commerce;
                    preparationChoice = new TaskCompletionSource<Choice>();
                    Status(message);
                    UpdateControls();
                    return preparationChoice.Task;
                });
                Choice choice = preparation.WaitForChoice(choiceTask);
                if (choice == Choice.Ready) return true;
                Invoke((Action)delegate {
                    bool timedOut;
                    string balance = preparation.View(this, choice == Choice.Stock, out timedOut);
                    if (balance != null) ShowBalance(balance);
                    message = timedOut ? "原版页面已到时限，已返回本场准备。" : "已返回本场准备。";
                });
            }
        }

        private async Task Prepare(string file)
        {
            bool previouslyInstalled = installed;
            installed = false;
            CancellationToken cancel = Begin(Stage.Preparing);
            Status(file == null ? "正在检查原版文件…" : "正在校验并准备原版文件。首次准备需要约 2 GB 可用空间…");
            try
            {
                await Task.Run(delegate { OriginalFiles.Prepare(Root, file, cancel); });
                installed = true;
                Status("原版文件已就绪，可以粘贴邀请。");
            }
            catch (OperationCanceledException)
            {
                installed = previouslyInstalled;
                Status("已取消准备。需要时可再次选择原包。");
            }
            catch (Exception error) { Status(ErrorMessage(error)); }
            finally { End(); }
            if (installed) invite.Focus();
        }

        private async void Browse(object sender, EventArgs args)
        {
            using (var dialog = new OpenFileDialog { Filter = "2012 原包|*.zip", Title = "选择 cso2012.zip" })
                if (stage == Stage.Idle && dialog.ShowDialog(this) == DialogResult.OK) await Prepare(dialog.FileName);
        }

        private async void Start(object sender, EventArgs args)
        {
            if (stage == Stage.Preparing || stage == Stage.Connecting)
            {
                CancelOperation();
                return;
            }
            if (stage != Stage.Idle || !installed) return;
            var invitation = invite.Text.Trim();
            try { BattleLink.ValidateInvitation(invitation); }
            catch (IOException error)
            {
                Status(error.Message);
                invite.SelectAll();
                invite.Focus();
                return;
            }
            invite.Clear();
            ShowBalance("");
            CancellationToken cancel = Begin(Stage.Connecting);
            Status("正在校验原版文件并连接房间…");
            try
            {
                string result = await Task.Run(delegate
                {
                    return SeatProcess.Run(Root, invitation, "network",
                        message => Invoke((Action)delegate { if (!cancel.IsCancellationRequested) Status(message); }),
                        cancel, () => Invoke((Action)delegate
                        {
                            if (cancel.IsCancellationRequested) return;
                            stage = Stage.Playing;
                            UpdateControls();
                        }), null, (frame, exchange, abort) =>
                            (bool)Invoke((Func<bool>)delegate { return ShowSignIn(this, frame, exchange, abort); }),
                        message => Invoke((Action)delegate { if (!cancel.IsCancellationRequested) ShowBalance(message); }),
                        preparation => RunPreparation(preparation, cancel));
                });
                Status(result);
            }
            catch (OperationCanceledException)
            {
                Status(InPreparation ? BattlePreparation.Cancelled : "已取消连接。如已使用邀请，请让房主重新开房。");
            }
            catch (Exception error) { Status(ErrorMessage(error)); }
            finally { End(); }
        }
    }
}
