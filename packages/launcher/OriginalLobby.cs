using System;
using System.Collections.Generic;
using System.Drawing;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Reunion
{
    internal enum LauncherEntry { Lobby, SoloLobby, View }
    internal enum RoomReturn { None, Manual, CheckFirst, CheckStart, CheckClose, CheckShop, CheckStock }

    // A registered owner may receive one numeric snapshot before page 4.
    // Guest sessions start directly with the page number, as before.
    internal sealed class RoomBalance
    {
        private bool first = true;
        internal string Caption { get; private set; }

        internal int ReadPage(Stream input)
        {
            int page = input.ReadByte();
            bool initial = first;
            first = false;
            if (page != 0x54) return page;
            if (!initial) throw new InvalidDataException();
            using (var data = new BinaryReader(input, System.Text.Encoding.UTF8, true))
            {
                // Signed reads reject each unsigned field's high bit.
                int id = data.ReadInt32(), coins = data.ReadInt32();
                long xp = data.ReadInt64();
                int boxes = data.ReadInt32(), chips = data.ReadInt32();
                int status = data.ReadByte(), humans = data.ReadByte(), zombies = data.ReadByte();
                if (data.ReadByte() != 0 || id <= 0 || coins < 0 || xp < 0 || boxes < 0 || chips < 0 ||
                    status > 2 || humans + zombies != (status == 2 ? 13 : 0) || data.ReadByte() != 4)
                    throw new InvalidDataException();
                string last = status == 2 ? " · 上局奖励到账 人类" + humans + " 僵尸" + zombies :
                              status == 1 ? " · 上局提前退出" : "";
                Caption = string.Format(CultureInfo.InvariantCulture,
                    "角色{0} 金币{1} 经验{2} 箱{3} 芯片{4}", id, coins, xp, boxes, chips) + last;
                return 4;
            }
        }
    }

    // GameUI keeps at most seven characters ("/bot 11"). Never submit a
    // valid prefix of longer input, including keys typed during a redraw.
    internal sealed class RoomChatKeys
    {
        private readonly Queue<byte> keys = new Queue<byte>();
        private int sent;
        private bool queuedEnter;
        internal bool Blocked { get; private set; }
        internal int Count { get { return keys.Count; } }

        internal void Clear(bool editing)
        {
            if (editing && sent > 0 && keys.Count > 0) Blocked = true;
            keys.Clear();
            queuedEnter = false;
            if (!editing) { sent = 0; Blocked = false; }
        }

        internal void Enqueue(byte key)
        {
            // A pending correction starts with Backspace. Keep any valid
            // follow-up keys in order even if the next frame is still due.
            if (queuedEnter || (Blocked && keys.Count == 0 && key != 8)) return;
            if (key == 0 || keys.Count == 16)
            {
                Clear(true);
                Blocked = true;
                return;
            }
            keys.Enqueue(key);
            queuedEnter = key == 13;
        }

        internal byte Dequeue()
        {
            byte key = keys.Dequeue();
            if (key == 8)
            {
                sent = Math.Max(0, sent - 1);
                Blocked = false;
            }
            else if (key != 13)
            {
                if (sent == 7)
                {
                    Clear(true);
                    Blocked = true;
                    return 0;
                }
                ++sent;
            }
            return key;
        }
    }

    // One complete frame per step. Only the title belongs to the viewer.
    internal sealed class OriginalLobby : Form
    {
        private const string Title = "2012 原版大厅 · 35 秒限时测试 · ";
        private const string RoomPrefix = "2012 原版房间 · ";
        private readonly RoomBalance balance = new RoomBalance();
        private string RoomTitle
        {
            get { return RoomPrefix + (balance.Caption == null ? "本页 35 秒 · " : balance.Caption + " · 35 秒 · "); }
        }
        private string RoomHint
        {
            get { return balance.Caption == null
                ? " · 单击聊天框输入 /bot 1~11，/bot 0 关闭 · 单击“开始游戏”进图 · Esc 离房"
                : " · 商店 · 我的信息 · 开始游戏 · Esc 离房 · 聊天 /bot 0~11"; }
        }
        private static readonly string[] Hints = {
            "正在接收服务器目录…", "双击“怀旧服”", "双击“自由频道 2”",
            "双击“巨树”", "单击“准备完毕”", "单击取消准备", "已取消准备，测试结束。可关闭窗口"
        };
        private readonly OriginalSurface surface = new OriginalSurface { Enabled = false };
        private readonly Stream input, output;
        private readonly bool check, solo;
        private readonly RoomReturn room;
        private readonly Stopwatch roomTime = new Stopwatch();
        private enum RoomAction { None, Click, FocusChat, Key, Submit, Leave, Shop, Stock }
        private RoomAction roomAction;
        private readonly RoomChatKeys roomKeys = new RoomChatKeys();
        private bool editing, awaitingClick, leaveRequested, ending;
        private int roomFrames, bots, checkedCommands;
        private byte LastPage { get { return (byte)(solo ? 5 : 6); } }
        private int page, retries, result = 1;

        private OriginalLobby(bool hidden, bool soloLobby, RoomReturn roomMode, Stream source, Stream destination)
        {
            check = hidden;
            solo = soloLobby;
            room = roomMode;
            input = source;
            output = destination;
            Text = room == RoomReturn.None ? Title + Hints[0] : RoomTitle + "正在进入房间…";
            AutoScaleMode = AutoScaleMode.None;
            StartPosition = FormStartPosition.CenterScreen;
            BackColor = Color.Black;
            TopLevel = !check;
            ClientSize = new Size(OriginalSurface.FrameWidth, OriginalSurface.FrameHeight);
            if (!check)
            {
                var area = Screen.PrimaryScreen.WorkingArea;
                int unit = Math.Min((area.Width - Width + ClientSize.Width) / 4,
                                    (area.Height - Height + ClientSize.Height) / 3);
                if (unit > 0 && unit < 256) ClientSize = new Size(unit * 4, unit * 3);
            }
            Controls.Add(surface);
            if (room == RoomReturn.None) surface.NativeClick += Respond;
            else
            {
                surface.MouseDown += RoomMouseDown;
                surface.NativeClick += RespondInRoom;
            }
        }

        internal static ProcessStartInfo StartInfo(bool hiddenCheck, LauncherEntry entry = LauncherEntry.Lobby)
        {
            string option;
            switch (entry)
            {
                case LauncherEntry.Lobby: option = "-OriginalLobby"; break;
                case LauncherEntry.SoloLobby: option = "-SoloLobby"; break;
                case LauncherEntry.View: option = "-OriginalView"; break;
                default: throw new ArgumentOutOfRangeException("entry");
            }
            var root = Path.GetFullPath(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "..", ".."));
            var windows = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
            var system = !Environment.Is64BitProcess && Environment.Is64BitOperatingSystem ? "Sysnative" : "System32";
            var info = new ProcessStartInfo {
                FileName = Path.Combine(windows, system, "WindowsPowerShell", "v1.0", "powershell.exe"),
                WorkingDirectory = root,
                Arguments = "-NoProfile -File \"scripts\\open-reunion.ps1\" " + option + (hiddenCheck ? " -Check" : ""),
                UseShellExecute = false, CreateNoWindow = true, WindowStyle = ProcessWindowStyle.Hidden
            };
            // The master starts the launcher with a minimal environment.
            // Windows PowerShell uses PATHEXT even for an explicit .exe.
            info.EnvironmentVariables["PATHEXT"] = ".COM;.EXE;.BAT;.CMD";
            info.EnvironmentVariables["PSModulePath"] =
                Path.Combine(windows, "System32", "WindowsPowerShell", "v1.0", "Modules");
            foreach (var name in new [] {"CSO_PG_PORT","CSO_PG_OWNER","CSO_PG_PASSWORD","CSO_CHECK_PASSWORD",
                                         "CSO_CHECK_PORT","CSO_CHECK_NATIVE","PGPASSWORD","DATABASE_URL"})
                info.EnvironmentVariables.Remove(name);
            return info;
        }

        internal static int Open(bool hiddenCheck, LauncherEntry entry = LauncherEntry.Lobby)
        {
            using (var process = Process.Start(StartInfo(hiddenCheck, entry)))
            {
                if (process == null) throw new InvalidOperationException();
                process.WaitForExit();
                return process.ExitCode;
            }
        }

        internal static int Run(bool check, bool solo = false)
        {
            return RunWindow(check, solo, RoomReturn.None);
        }

        internal static int ReturnToRoom(RoomReturn mode)
        {
            if (mode != RoomReturn.Manual && mode != RoomReturn.CheckFirst && mode != RoomReturn.CheckStart &&
                mode != RoomReturn.CheckClose && mode != RoomReturn.CheckShop && mode != RoomReturn.CheckStock)
                return 2;
            return RunWindow(mode != RoomReturn.Manual, false, mode);
        }

        private static int RunWindow(bool check, bool solo, RoomReturn mode)
        {
            using (var source = Console.OpenStandardInput())
            using (var destination = Console.OpenStandardOutput())
            using (var form = new OriginalLobby(check, solo, mode, source, destination))
            {
                if (form.Handle == IntPtr.Zero || form.surface.Handle == IntPtr.Zero) return 2;
                if (mode == RoomReturn.None) form.BeginInvoke(new Action(form.Receive));
                else form.BeginInvoke(new Action(form.ReceiveRoom));
                if (check) Application.Run();
                else Application.Run(form);
                return form.result;
            }
        }

        private int ReadFrame(int previous, byte[] frame)
        {
            int next = input.ReadByte();
            if (next < 1 || next < previous || next > previous + 1 || next > LastPage)
                throw new InvalidDataException();
            ReadPixels(frame);
            return next;
        }

        private void ReadPixels(byte[] frame)
        {
            for (int offset = 0; offset < frame.Length; )
            {
                int n = input.Read(frame, offset, frame.Length - offset);
                if (n == 0) throw new EndOfStreamException();
                offset += n;
            }
        }

        private async void Receive()
        {
            var frame = new byte[OriginalSurface.FrameBytes];
            try
            {
                while (page < LastPage)
                {
                    // Keep reading while awaiting a gesture so a closed pipe
                    // also ends an idle window. Present copies the entire frame.
                    int previous = page;
                    int next = await Task.Run(() => ReadFrame(previous, frame));
                    if (IsDisposed || Disposing) return;
                    bool retry = next == previous;
                    if (surface.Enabled || (retry && ++retries > 8)) throw new InvalidDataException();
                    page = next;
                    string hint = solo && page == LastPage ? "已准备完毕，正在接任房主…" : Hints[page];
                    Text = Title + (retry ? "请重试，" : "") + hint;
                    surface.Present(frame, true);
                    surface.Enabled = page < LastPage;
                    if (check) CheckFrame();
                    else surface.Refresh();
                }
                // The last frame is an acknowledgement only. Flush it before
                // closing the solo window so the parent can proceed to the map.
                output.WriteByte(LastPage);
                output.Flush();
                result = 0;
                if (check) Application.ExitThread();
                else if (solo)
                {
                    // Leave the confirmed ready marker visible for a moment.
                    await Task.Delay(500);
                    if (!IsDisposed && !Disposing) Close();
                }
            }
            catch (IOException) { Abort(); }
            catch (InvalidDataException) { Abort(); }
        }

        private void Respond(int x, int y, bool twice)
        {
            if (!surface.Enabled || page < 1 || page >= LastPage) return;
            if (twice != (page < 4))
            {
                Text = Title + "请" + Hints[page];
                return;
            }
            surface.Enabled = false;
            SendGesture((byte)(twice ? 1 : 0), x, y);
        }

        private void SendGesture(byte action, int x, int y)
        {
            var reply = new byte[] { (byte)page, action,
                (byte)x, (byte)(x >> 8), (byte)y, (byte)(y >> 8) };
            try
            {
                output.Write(reply, 0, reply.Length);
                output.Flush();
            }
            catch (IOException) { Abort(); }
        }

        // The owner sees only page 4. Every frame carries the host's actual
        // bot count, native chat focus and a flag for a missed click.
        private async void ReceiveRoom()
        {
            var frame = new byte[OriginalSurface.FrameBytes];
            roomTime.Start();
            try
            {
                while (!ending)
                {
                    int next = await Task.Run(() => balance.ReadPage(input));
                    if (ending || IsDisposed || Disposing) return;
                    if (surface.Enabled) throw new InvalidDataException();
                    if (next == -1)
                    {
                        bool tab = balance.Caption != null && (roomAction == RoomAction.Shop || roomAction == RoomAction.Stock);
                        if (!tab && roomAction != RoomAction.Leave && (roomAction != RoomAction.Click || bots == 0 ||
                            (room == RoomReturn.CheckStart && checkedCommands != 2))) throw new InvalidDataException();
                        if ((room == RoomReturn.CheckShop && roomAction != RoomAction.Shop) ||
                            (room == RoomReturn.CheckStock && roomAction != RoomAction.Stock)) throw new InvalidDataException();
                        result = 0;
                        Finish();
                        return;
                    }
                    if (next != 4 || roomAction == RoomAction.Leave || ++roomFrames > 49)
                        throw new InvalidDataException();
                    var header = await Task.Run(() => new[] { input.ReadByte(), input.ReadByte(), input.ReadByte() });
                    if (header[0] < 0 || header[0] > 11 || header[1] < 0 || header[1] > 1 ||
                        header[2] < 0 || header[2] > 1) throw new InvalidDataException();
                    bool retry = header[2] == 1;
                    if (retry && (check || roomAction == RoomAction.None || ++retries > 8))
                        throw new InvalidDataException();
                    if (header[1] == 1 && !editing && roomAction != RoomAction.FocusChat)
                        throw new InvalidDataException();
                    if (roomAction != RoomAction.None && roomAction != RoomAction.Submit && bots != header[0])
                        throw new InvalidDataException();
                    bots = header[0];
                    editing = header[1] == 1;
                    if (!editing || roomAction == RoomAction.Submit) ClearRoomKeys();
                    await Task.Run(() => ReadPixels(frame));
                    if (ending || IsDisposed || Disposing) return;
                    page = 4;
                    bool guest = balance.Caption == null;
                    string editHint = retry || roomKeys.Blocked
                        ? (guest ? " · 请用退格键修改，输入 /bot 0 至 /bot 11" : " · 退格修改")
                        : (guest ? " · 正在输入，回车确认" : " · 回车确认");
                    Text = RoomTitle + (retry ? "请重试 · " : "") +
                           (guest ? "当前 " + bots + " 名 BOT" : bots + " BOT") +
                           (editing ? editHint : bots == 0 ? " · 请先添加 BOT" : "") + RoomHint;
                    surface.Present(frame, true);
                    surface.Enabled = true;
                    if (leaveRequested) LeaveRoom();
                    else if (check) CheckFrame();
                    else
                    {
                        surface.Refresh();
                        SendRoomKey();
                    }
                }
            }
            catch (IOException) { Abort(); }
            catch (InvalidDataException) { Abort(); }
        }

        private static bool InChat(int x, int y)
        {
            return x >= 416 && x <= 725 && y >= 707 && y <= 729;
        }

        private void ClearRoomKeys()
        {
            roomKeys.Clear(editing);
            awaitingClick = false;
        }

        private void RoomMouseDown(object sender, MouseEventArgs args)
        {
            if (args.Button != MouseButtons.Left) return;
            // OriginalSurface waits for the double-click interval. Buffer
            // fast typing, but send nothing until GameUI confirms focus.
            ClearRoomKeys();
            Point pos;
            awaitingClick = args.Clicks == 1 && surface.TryMap(args.Location, out pos) && InChat(pos.X, pos.Y);
        }

        private void RespondInRoom(int x, int y, bool twice)
        {
            if (twice || !surface.Enabled || page != 4 || leaveRequested || ending) return;
            if (roomTime.ElapsedMilliseconds >= 35000)
            {
                Text = RoomTitle + "本页已超时，按 Esc 离房";
                return;
            }
            awaitingClick = false;
            bool chat = InChat(x, y);
            bool tab = balance.Caption != null && y >= 0 && y < 64 && x >= 528 && x < 652;
            if (!chat)
            {
                ClearRoomKeys();
                if (bots == 0 && !tab)
                {
                    Text = RoomTitle + "当前 0 名 BOT，请先添加 BOT" + RoomHint;
                    return;
                }
            }
            roomAction = chat ? RoomAction.FocusChat : tab ? (x < 590 ? RoomAction.Shop : RoomAction.Stock) : RoomAction.Click;
            surface.Enabled = false;
            SendGesture(0, x, y);
        }

        private static byte RoomKey(Keys key)
        {
            if (key >= Keys.D0 && key <= Keys.D9) return (byte)key;
            if (key >= Keys.NumPad0 && key <= Keys.NumPad9) return (byte)('0' + (int)key - (int)Keys.NumPad0);
            switch (key)
            {
                case Keys.OemQuestion: case Keys.Divide: return (byte)'/';
                case Keys.B: return (byte)'b';
                case Keys.O: return (byte)'o';
                case Keys.T: return (byte)'t';
                case Keys.Space: return 32;
                case Keys.Enter: return 13;
                case Keys.Back: return 8;
                default: return 0;
            }
        }

        // Do not silently discard an unsupported printable suffix either.
        // Its value never goes to GameUI or the input queue.
        private static bool RoomTextKey(Keys key)
        {
            if ((key & (Keys.Control | Keys.Alt)) != 0) return false;
            key &= Keys.KeyCode;
            return (key >= Keys.A && key <= Keys.Z) || (key >= Keys.D0 && key <= Keys.D9) ||
                   (key >= Keys.Multiply && key <= Keys.Divide) || (key >= Keys.Oem1 && key <= Keys.Oem3) ||
                   (key >= Keys.Oem4 && key <= Keys.Oem8) || key == Keys.Oem102 || key == Keys.Space;
        }

        private void SendRoomKey()
        {
            if (!surface.Enabled || !editing || awaitingClick || leaveRequested || ending ||
                roomTime.ElapsedMilliseconds >= 35000) return;
            int key = roomKeys.Count == 0 ? 0 : roomKeys.Dequeue();
            if (key == 0)
            {
                if (roomKeys.Blocked) Text = RoomTitle + "输入过长，未发送。请按退格键修改" + RoomHint;
                return;
            }
            roomAction = key == 13 ? RoomAction.Submit : RoomAction.Key;
            if (key == 13) ClearRoomKeys();
            surface.Enabled = false;
            SendGesture(3, key, 0);
        }

        private void LeaveRoom()
        {
            // A close during a pending click can only be sent if GameUI
            // requests another gesture. Never send two replies to one frame.
            leaveRequested = true;
            ClearRoomKeys();
            Text = RoomTitle + "正在离开房间…";
            if (!surface.Enabled || page != 4 || roomAction == RoomAction.Leave) return;
            surface.Enabled = false;
            roomAction = RoomAction.Leave;
            SendGesture(2, 0, 0);
        }

        protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
        {
            if (room != RoomReturn.None && !ending)
            {
                if (keyData == Keys.Escape)
                {
                    LeaveRoom();
                    return true;
                }
                byte key = RoomKey(keyData);
                if (key != 0 || RoomTextKey(keyData))
                {
                    bool waiting = awaitingClick || (!surface.Enabled && roomAction == RoomAction.FocusChat);
                    if (!leaveRequested && (editing || waiting) &&
                        (surface.Enabled || roomAction != RoomAction.Submit) &&
                        roomTime.ElapsedMilliseconds < 35000)
                    {
                        roomKeys.Enqueue(key);
                        SendRoomKey();
                    }
                    return true;
                }
            }
            return base.ProcessCmdKey(ref msg, keyData);
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            if (room != RoomReturn.None && !ending && e.CloseReason == CloseReason.UserClosing)
            {
                e.Cancel = true;
                // Do not re-enter Close from a failed pipe write inside this event.
                if (!leaveRequested)
                {
                    leaveRequested = true;
                    BeginInvoke(new Action(LeaveRoom));
                }
            }
            base.OnFormClosing(e);
        }

        private void Abort()
        {
            result = 1;
            Finish();
        }

        private void Finish()
        {
            ending = true;
            if (check) Application.ExitThread();
            else Close();
        }

        private void CheckFrame()
        {
            if (Visible || surface.ClientSize != new Size(OriginalSurface.FrameWidth, OriginalSurface.FrameHeight))
                throw new InvalidDataException();
            if (room != RoomReturn.None)
            {
                string actual = Text;
                if (!actual.StartsWith(RoomPrefix + balance.Caption, StringComparison.Ordinal) ||
                    !actual.Contains("35 秒") || !actual.Contains(balance.Caption == null ? bots + " 名 BOT" : bots + " BOT") ||
                    !actual.Contains("开始游戏") || !actual.Contains("Esc") || !actual.Contains("/bot"))
                    throw new InvalidDataException();
            }
            using (var bitmap = new Bitmap(surface.Width, surface.Height))
                surface.DrawToBitmap(bitmap, surface.ClientRectangle);
            if (room == RoomReturn.CheckFirst)
            {
                if (bots != 9 || editing) throw new InvalidDataException();
                surface.CheckPress(new Point(930, 535), false);
                return;
            }
            if (room == RoomReturn.CheckClose)
            {
                LeaveRoom();
                return;
            }
            if (room == RoomReturn.CheckShop || room == RoomReturn.CheckStock)
            {
                if (balance.Caption == null || editing || roomFrames != 1) throw new InvalidDataException();
                surface.CheckPress(new Point(room == RoomReturn.CheckShop ? 559 : 621, 32), false);
                return;
            }
            if (room == RoomReturn.CheckStart)
            {
                CheckRoomStart();
                return;
            }
            if (page == LastPage) return;
            // Centres of labels in the original 1024 x 768 test captures.
            Point target = page == 1 ? new Point(440, 147) : page == 2 ? new Point(506, 163) :
                           page == 3 ? new Point(466, 147) : new Point(930, 535);
            surface.CheckPress(target, false);
            if (page < 4) surface.CheckPress(target, true);
        }

        private void CheckRoomStart()
        {
            if (roomAction == RoomAction.Submit)
            {
                if (editing || bots != (checkedCommands == 0 ? 0 : 4)) throw new InvalidDataException();
                ++checkedCommands;
            }
            else if (roomAction == RoomAction.FocusChat || roomAction == RoomAction.Key)
            {
                if (!editing || roomKeys.Count == 0) throw new InvalidDataException();
                SendRoomKey();
                return;
            }
            else if (roomAction != RoomAction.None || editing) throw new InvalidDataException();
            if (checkedCommands == 2)
            {
                surface.CheckPress(new Point(930, 535), false);
                return;
            }
            surface.CheckPress(new Point(550, 718), false);
            // Use the same key path as the visible form, including input
            // during the original control's single-click timer.
            Message msg = new Message();
            foreach (var key in new[] { Keys.OemQuestion, Keys.B, Keys.O, Keys.T, Keys.Space,
                                       checkedCommands == 0 ? Keys.D0 : Keys.D4, Keys.Enter })
                if (!ProcessCmdKey(ref msg, key)) throw new InvalidDataException();
        }
    }
}
