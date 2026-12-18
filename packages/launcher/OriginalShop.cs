using System;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Runtime.ExceptionServices;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Reunion
{
    // The GameUI surface owns all shop controls and purchase confirmations.
    // The viewer sends only gestures in the original 1024 x 768 coordinates.
    internal sealed class OriginalShop : Form
    {
        internal enum Test { Close, CancelPurchase, Purchase, PurchaseDeagle, CancelBox, OpenBox, EquipDeagle, EquipUsp, MissingDeagle, ExpireDeagle, ExpireUsp }
        private const int Lifetime = 35000, MaxFrames = 25;
        private readonly OriginalSurface surface = new OriginalSurface { Enabled = false };
        private readonly Stream input, output;
        private readonly bool hidden, hosted;
        private Test test;
        private Point[] boxClicks;
        private readonly byte page;
        private readonly string title;
        private readonly Timer timeout = new Timer { Interval = Lifetime };
        private readonly Stopwatch elapsed = new Stopwatch();
        private bool closing, closeSent, finished, timedOut;
        private TaskCompletionSource<byte[]> hostedGesture;
        private Func<Task<byte[]>, byte[]> waitForGesture;
        private Action<int, int, Bitmap> capture;
        private bool insufficientPurchase;
        private int frames, result = 1;
        private bool CheckingEquipment { get { return IsEquipmentTest(test); } }

        private static bool IsEquipmentTest(Test value)
        {
            return value == Test.EquipDeagle || value == Test.EquipUsp || value == Test.MissingDeagle ||
                   value == Test.ExpireDeagle || value == Test.ExpireUsp;
        }

        private OriginalShop(bool check, bool inventory, Stream source, Stream destination, bool connected = false)
        {
            hidden = check;
            hosted = connected;
            input = source;
            output = destination;
            page = inventory ? (byte)14 : (byte)13;
            title = inventory ? "2012 原版仓库" : "2012 原版商店";
            Text = title + " · 正在载入…";
            AutoScaleMode = AutoScaleMode.None;
            StartPosition = FormStartPosition.CenterScreen;
            BackColor = Color.Black;
            TopLevel = !hidden;
            ClientSize = new Size(OriginalSurface.FrameWidth, OriginalSurface.FrameHeight);
            if (!hidden)
            {
                var area = Screen.PrimaryScreen.WorkingArea;
                int unit = Math.Min((area.Width - Width + ClientSize.Width) / 4,
                                    (area.Height - Height + ClientSize.Height) / 3);
                if (unit > 0 && unit < 256) ClientSize = new Size(unit * 4, unit * 3);
            }
            Controls.Add(surface);
            surface.NativeClick += Respond;
            timeout.Tick += delegate {
                timedOut = true;
                timeout.Stop();
                RequestClose();
                if (!hosted) Finish(1);
            };
        }

        internal static bool RunHosted(IWin32Window owner, bool inventory, Test? check,
            Action<Func<byte[], byte[], byte[]>> exchange, Func<Task<byte[]>, byte[]> wait,
            Action<int, int, Bitmap> capture)
        {
            bool hidden = check.HasValue;
            using (var form = new OriginalShop(hidden, inventory, null, null, true))
            {
                form.test = check ?? Test.Close;
                form.waitForGesture = wait;
                form.capture = hidden ? capture : null;
                if (form.Handle == IntPtr.Zero || form.surface.Handle == IntPtr.Zero) throw new InvalidDataException();
                Exception failure = null;
                form.BeginInvoke(new Action(async delegate {
                    form.elapsed.Start();
                    form.timeout.Start();
                    try { await Task.Run(() => exchange(form.HostedFrame)); }
                    catch (Exception error) { failure = error; }
                    finally { form.Finish(failure == null ? 0 : 1); }
                }));
                if (hidden) Application.Run();
                else form.ShowDialog(owner);
                if (failure != null) ExceptionDispatchInfo.Capture(failure).Throw();
                return form.timedOut;
            }
        }

        private byte[] HostedFrame(byte[] header, byte[] pixels)
        {
            var gesture = new TaskCompletionSource<byte[]>();
            Invoke((Action)delegate {
                hostedGesture = gesture;
                try { PresentFrame(header, pixels); }
                catch (Exception error) { gesture.TrySetException(error); }
            });
            return waitForGesture(gesture.Task);
        }

        internal static int Run(bool hidden, bool inventory, Test test = Test.Close)
        {
            return Run(hidden, inventory, test, null);
        }

        internal static int RunBoxCheck(string input)
        {
            var fields = input.Split(',');
            bool cancel = fields[0] == "cancel-box";
            if ((!cancel && fields[0] != "test-box") || fields.Length != (cancel ? 5 : 9)) return 2;
            var clicks = new Point[cancel ? 2 : 4];
            for (int i = 0; i < clicks.Length; ++i)
                if (!ParsePoint(fields, 1 + 2 * i, out clicks[i])) return 2;
            return Run(true, true, cancel ? Test.CancelBox : Test.OpenBox, clicks);
        }

        private static bool ParsePoint(string[] fields, int index, out Point point)
        {
            point = Point.Empty;
            int x, y;
            if (!int.TryParse(fields[index], NumberStyles.None, CultureInfo.InvariantCulture, out x) ||
                !int.TryParse(fields[index + 1], NumberStyles.None, CultureInfo.InvariantCulture, out y) ||
                x >= OriginalSurface.FrameWidth || y >= OriginalSurface.FrameHeight) return false;
            point = new Point(x, y);
            return true;
        }

        private static int Run(bool hidden, bool inventory, Test test, Point[] clicks)
        {
            bool box = test == Test.CancelBox || test == Test.OpenBox;
            if (test != Test.Close && (!hidden || (box || IsEquipmentTest(test)) != inventory)) return 2;
            using (var source = Console.OpenStandardInput())
            using (var destination = Console.OpenStandardOutput())
            using (var form = new OriginalShop(hidden, inventory, source, destination))
            {
                if (form.Handle == IntPtr.Zero || form.surface.Handle == IntPtr.Zero) return 2;
                form.test = test;
                form.boxClicks = clicks;
                form.BeginInvoke(new Action(form.Receive));
                if (hidden) Application.Run();
                else Application.Run(form);
                return form.result;
            }
        }

        private void ReadExact(byte[] data, int offset)
        {
            while (offset < data.Length)
            {
                int count = input.Read(data, offset, data.Length - offset);
                if (count == 0) throw new EndOfStreamException();
                offset += count;
            }
        }

        private string Caption(int state, int coins)
        {
            string hint;
            switch (state)
            {
                case 0: hint = page == 14 ? "单击分类、物品或装备按钮" : "单击或双击选择商品"; break;
                case 1: hint = "请核对商品、价格和期限"; break;
                case 2: hint = "请在原版窗口确认或取消购买"; break;
                case 3: hint = "查看购买结果，单击确定"; break;
                case 4: hint = "请在原版窗口确认或取消开箱"; break;
                case 5: hint = "查看原版开箱结果，单击确定"; break;
                default: throw new InvalidDataException();
            }
            return title + (hosted ? " · 金币 " : " · 本机金币 ") + coins + " · " + hint + " · Esc 关闭 · 35 秒";
        }

        private async void Receive()
        {
            var header = new byte[CheckingEquipment ? 12 : 6];
            var pixels = new byte[OriginalSurface.FrameBytes];
            elapsed.Start();
            timeout.Start();
            try
            {
                while (!finished)
                {
                    // Keep listening for EOF while the user considers an action.
                    int next = await Task.Run(() => input.ReadByte());
                    if (finished || IsDisposed || Disposing) return;
                    if (next == -1)
                    {
                        Finish(frames > 0 ? 0 : 1);
                        return;
                    }
                    if (next != page || closeSent || surface.Enabled || frames == MaxFrames) throw new InvalidDataException();
                    header[0] = (byte)next;
                    await Task.Run(() => ReadExact(header, 1));
                    if (finished || IsDisposed || Disposing) return;
                    await Task.Run(() => ReadExact(pixels, 0));
                    if (finished || IsDisposed || Disposing) return;
                    PresentFrame(header, pixels);
                }
            }
            catch (IOException) { Finish(1); }
            catch (InvalidDataException) { Finish(1); }
        }

        private void PresentFrame(byte[] header, byte[] pixels)
        {
            if (header.Length != (CheckingEquipment ? 12 : 6) || header[0] != page ||
                closeSent || surface.Enabled || ++frames > MaxFrames) throw new InvalidDataException();
            int coins = BitConverter.ToInt32(header, 2);
            int state = header[1];
            bool validState = page == 13 ? state <= 3 : state == 0 || state == 4 || state == 5;
            if (coins < 0 || !validState) throw new InvalidDataException();
            Text = Caption(state, coins);
            surface.Present(pixels, true);
            surface.Enabled = true;
            if (closing || (hosted && frames == MaxFrames) || elapsed.ElapsedMilliseconds >= Lifetime) RequestClose();
            else if (hidden)
            {
                if (Visible || surface.ClientSize != new Size(OriginalSurface.FrameWidth, OriginalSurface.FrameHeight) ||
                    Text != Caption(state, coins)) throw new InvalidDataException();
                using (var bitmap = new Bitmap(surface.Width, surface.Height))
                {
                    surface.DrawToBitmap(bitmap, surface.ClientRectangle);
                    if (capture != null) capture(frames, state, bitmap);
                }
                CheckFrame(state, header, pixels);
            }
            else surface.Refresh();
        }

        private void CheckClick(int x, int y)
        {
            if (hosted) surface.CheckPress(new Point(x, y), false);
            else Respond(x, y, false);
        }

        // Hidden checks replay the measured controls through the same gesture pipe.
        private void CheckFrame(int state, byte[] header, byte[] pixels)
        {
            switch (test)
            {
                case Test.Close:
                    RequestClose();
                    break;
                case Test.CancelPurchase:
                case Test.Purchase:
                    if (frames == 1 && state == 0) CheckClick(hosted ? 952 : 715, 370);
                    else if (frames == 2 && state == 1) CheckClick(627, 531);
                    else if (frames == 3 && state == 2) CheckClick(test == Test.CancelPurchase ? 735 : 635, 466);
                    else if (frames == 4 && (test == Test.CancelPurchase ? state <= 1 : state == 3)) RequestClose();
                    else throw new InvalidDataException();
                    break;
                case Test.PurchaseDeagle:
                    if (hosted && frames == 1) insufficientPurchase = BitConverter.ToInt32(header, 2) < 50;
                    if (insufficientPurchase) CheckInsufficientFunds(state, pixels);
                    else if (frames == 1 && state == 0) surface.CheckPress(new Point(952, 370), false);
                    else if (frames == 2 && state == 1) surface.CheckPress(new Point(627, 531), false);
                    else if (frames == 3 && state == 2) surface.CheckPress(new Point(635, 466), false);
                    else if (frames == 4 && state == 3)
                    {
                        if (hosted) CheckClick(515, 415);
                        else RequestClose();
                    }
                    else if (hosted && frames == 5 && state <= 1) RequestClose();
                    else throw new InvalidDataException();
                    break;
                case Test.CancelBox:
                case Test.OpenBox:
                    int[] expected = test == Test.CancelBox ? new[] { 0, 4, 0 } : new[] { 0, 4, 5, 4, 0 };
                    if (frames > expected.Length || state != expected[frames - 1]) throw new InvalidDataException();
                    if (frames == expected.Length) RequestClose();
                    else
                    {
                        Point point = hosted ? HostedBoxClick(frames, test) : boxClicks[frames - 1];
                        CheckClick(point.X, point.Y);
                    }
                    break;
                case Test.EquipDeagle:
                case Test.EquipUsp:
                case Test.MissingDeagle:
                case Test.ExpireDeagle:
                case Test.ExpireUsp:
                    CheckEquipmentFrame(state, header);
                    break;
                default:
                    throw new InvalidDataException();
            }
        }

        private void CheckInsufficientFunds(int state, byte[] pixels)
        {
            if (frames == 1 && state == 0) { CheckClick(952, 370); return; }
            // The original dialog's gray top edge covers this strip of the
            // dark, animated details until its OK button is pressed.
            const int start = (331 * OriginalSurface.FrameWidth + 451) * 4;
            int gray = 0;
            for (int at = start + 2; at < start + 400; at += 4)
                if (pixels[at] >= 45 && pixels[at] <= 72) ++gray;
            bool dialog = gray >= 90;
            if (frames == 2 && state == 1 && !dialog) CheckClick(627, 531);
            else if (frames == 3 && state == 1 && dialog) CheckClick(514, 408);
            else if (frames == 4 && state == 1 && !dialog) RequestClose();
            else throw new InvalidDataException("原版金币不足弹窗未按预期显示或关闭。");
        }

        private static Point HostedBoxClick(int frame, Test mode)
        {
            if (frame == 1) return new Point(957, 752);
            if (frame == 2 && mode == Test.OpenBox) return new Point(505, 560);
            if (frame == 3) return new Point(737, 516);
            return new Point(773, 603);
        }

        private void CheckEquipmentFrame(int state, byte[] header)
        {
            byte target = header[6], active = header[11];
            var point = new Point(BitConverter.ToUInt16(header, 7), BitConverter.ToUInt16(header, 9));
            if (state != 0 || (active != 4 && active != 6) ||
                (target == 0 ? !point.IsEmpty : (target != 4 && target != 6) || target == active ||
                    !surface.ClientRectangle.Contains(point))) throw new InvalidDataException();
            if (test == Test.MissingDeagle)
            {
                if (frames != 1 || target != 0 || active != 6) throw new InvalidDataException();
                RequestClose();
                return;
            }
            if (test == Test.ExpireDeagle || test == Test.ExpireUsp)
            {
                int expiryTarget = test == Test.ExpireDeagle ? 4 : 6;
                if (frames == 1 && target == expiryTarget) surface.CheckPress(point, false);
                else if (frames == 2 && target == 0 && active == 6) RequestClose();
                else throw new InvalidDataException();
                return;
            }
            int wanted = test == Test.EquipDeagle ? 4 : 6;
            if (frames == 1 && target == wanted) surface.CheckPress(point, false);
            else if (frames == 2 && active == wanted && target == (wanted == 4 ? 6 : 4)) RequestClose();
            else throw new InvalidDataException();
        }

        private void Respond(int x, int y, bool twice)
        {
            if (closing || finished || !surface.Enabled) return;
            if (elapsed.ElapsedMilliseconds >= Lifetime) { RequestClose(); return; }
            if (x < 0 || x >= OriginalSurface.FrameWidth || y < 0 || y >= OriginalSurface.FrameHeight)
            {
                if (hosted) hostedGesture.TrySetException(new InvalidDataException());
                else Finish(1);
                return;
            }
            Send((byte)(twice ? 1 : 0), x, y);
        }

        private void Send(byte action, int x, int y)
        {
            surface.Enabled = false;
            var reply = new byte[] { page, action, (byte)x, (byte)(x >> 8), (byte)y, (byte)(y >> 8) };
            if (hosted)
            {
                hostedGesture.TrySetResult(reply);
                return;
            }
            try
            {
                output.Write(reply, 0, reply.Length);
                output.Flush();
            }
            catch (IOException) { Finish(1); }
        }

        private void RequestClose()
        {
            if (finished || closeSent) return;
            closing = true;
            // A click awaiting a redraw already consumed its frame's reply.
            if (!surface.Enabled) return;
            closeSent = true;
            Send(2, 0, 0);
        }

        protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
        {
            if (keyData != Keys.Escape) return base.ProcessCmdKey(ref msg, keyData);
            RequestClose();
            return true;
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            if (!finished && e.CloseReason == CloseReason.UserClosing)
            {
                e.Cancel = true;
                if (!closing)
                {
                    closing = true;
                    BeginInvoke(new Action(RequestClose));
                }
            }
            base.OnFormClosing(e);
        }

        private void Finish(int code)
        {
            if (finished) return;
            finished = true;
            timeout.Stop();
            result = code;
            if (hidden) Application.ExitThread();
            else Close();
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing) timeout.Dispose();
            base.Dispose(disposing);
        }
    }
}
