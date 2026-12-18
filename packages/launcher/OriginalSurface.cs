using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace Reunion
{
    // The caller owns the validated frame stream and the input transport.
    // All calls on this control run on the WinForms UI thread.
    internal sealed class OriginalSurface : Control
    {
        internal const int FrameWidth = 1024, FrameHeight = 768;
        internal const int FrameBytes = FrameWidth * FrameHeight * 4;
        private readonly int ownerThread = System.Threading.Thread.CurrentThread.ManagedThreadId;
        private readonly Timer single = new Timer();
        private Bitmap frame;
        private Point? pending;
        private Point downAt;
        private int pressed;

        // Coordinates are in the 2012 VGUI surface. True means one complete
        // double click, including the first press and release.
        internal event Action<int, int, bool> NativeClick;

        internal OriginalSurface()
        {
            SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint |
                     ControlStyles.OptimizedDoubleBuffer | ControlStyles.Opaque |
                     ControlStyles.ResizeRedraw | ControlStyles.StandardClick |
                     ControlStyles.StandardDoubleClick, true);
            TabStop = false;
            BackColor = Color.Black;
            Dock = DockStyle.Fill;
            single.Tick += delegate { FlushSingle(); };
        }

        private void CheckOwner()
        {
            if (IsDisposed || Disposing) throw new ObjectDisposedException("OriginalSurface");
            if (System.Threading.Thread.CurrentThread.ManagedThreadId != ownerThread)
                throw new InvalidOperationException("Present frames on the UI thread.");
        }

        // Copies a complete top-down frame before returning. The producer may
        // then reuse its buffer. RGB has already been blended by the host.
        internal void Present(byte[] bgra, bool newPage = false)
        {
            CheckOwner();
            if (bgra == null) throw new ArgumentNullException("bgra");
            if (bgra.Length != FrameBytes) throw new ArgumentException("Invalid GameUI frame length.", "bgra");
            if (newPage) CancelInput();
            if (frame == null) frame = new Bitmap(FrameWidth, FrameHeight, PixelFormat.Format32bppRgb);
            var area = new Rectangle(0, 0, FrameWidth, FrameHeight);
            var bits = frame.LockBits(area, ImageLockMode.WriteOnly, frame.PixelFormat);
            try
            {
                const int rowBytes = FrameWidth * 4;
                if (bits.Stride == rowBytes) Marshal.Copy(bgra, 0, bits.Scan0, FrameBytes);
                else for (int y = 0; y < FrameHeight; y++)
                    Marshal.Copy(bgra, y * rowBytes, IntPtr.Add(bits.Scan0, y * bits.Stride), rowBytes);
            }
            finally { frame.UnlockBits(bits); }
            Invalidate();
        }

        internal void ClearFrame()
        {
            CheckOwner();
            CancelInput();
            if (frame != null) frame.Dispose();
            frame = null;
            Invalidate();
        }

        internal Rectangle Viewport
        {
            get
            {
                Size size = ClientSize;
                int unit = Math.Min(size.Width / 4, size.Height / 3);
                int w = unit * 4, h = unit * 3;
                return new Rectangle((size.Width - w) / 2, (size.Height - h) / 2, w, h);
            }
        }

        internal bool TryMap(Point client, out Point native)
        {
            native = Point.Empty;
            Rectangle box = Viewport;
            if (frame == null || !box.Contains(client)) return false;
            // Map pixel centres using the very same rectangle used by GDI+.
            native = new Point(
                (int)((2L * (client.X - box.X) + 1) * FrameWidth / (2L * box.Width)),
                (int)((2L * (client.Y - box.Y) + 1) * FrameHeight / (2L * box.Height)));
            return true;
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.Clear(Color.Black);
            Rectangle box = Viewport;
            if (frame == null || box.Width == 0) return;
            g.CompositingMode = CompositingMode.SourceCopy;
            if (box.Width == FrameWidth)
            {
                g.DrawImageUnscaled(frame, box.Location);
                return;
            }
            g.PixelOffsetMode = PixelOffsetMode.Half;
            g.InterpolationMode = box.Width % FrameWidth == 0
                ? InterpolationMode.NearestNeighbor : InterpolationMode.HighQualityBilinear;
            using (var edges = new ImageAttributes())
            {
                edges.SetWrapMode(WrapMode.TileFlipXY);
                g.DrawImage(frame, box, 0, 0, FrameWidth, FrameHeight, GraphicsUnit.Pixel, edges);
            }
        }

        private void CancelInput()
        {
            single.Stop();
            pressed = 0;
            pending = null;
        }

        private void Dispatch(Point p, bool twice)
        {
            var callback = NativeClick;
            if (Enabled && frame != null && callback != null) callback(p.X, p.Y, twice);
        }

        private void FlushSingle()
        {
            single.Stop();
            Point? first = pending;
            pending = null;
            if (first.HasValue) Dispatch(first.Value, false);
        }

        protected override void OnMouseDown(MouseEventArgs e)
        {
            base.OnMouseDown(e);
            if (e.Button != MouseButtons.Left || !Enabled) return;
            Point pos;
            if (!TryMap(e.Location, out pos)) return;
            if (e.Clicks == 2)
            {
                // The host replays a full double click, so the first press
                // must not also have been sent as an independent action.
                if (!pending.HasValue) return;
                single.Stop();
                pressed = 2;
            }
            else
            {
                if (pending.HasValue) FlushSingle();
                if (Enabled && frame != null) pressed = 1;
            }
            downAt = e.Location;
        }

        protected override void OnMouseUp(MouseEventArgs e)
        {
            base.OnMouseUp(e);
            if (e.Button != MouseButtons.Left || pressed == 0) return;
            bool twice = pressed == 2;
            pressed = 0;
            Point pos;
            var drag = SystemInformation.DragSize;
            if (!Enabled || !TryMap(e.Location, out pos) ||
                Math.Abs(e.X - downAt.X) > drag.Width / 2 || Math.Abs(e.Y - downAt.Y) > drag.Height / 2)
            {
                CancelInput();
                return;
            }
            if (twice)
            {
                pending = null;
                Dispatch(pos, true);
            }
            else
            {
                pending = pos;
                single.Interval = SystemInformation.DoubleClickTime;
                single.Start();
            }
        }

        protected override void OnMouseCaptureChanged(EventArgs e)
        {
            if (!Capture && pressed != 0) CancelInput();
            base.OnMouseCaptureChanged(e);
        }

        protected override void OnSizeChanged(EventArgs e)
        {
            CancelInput();
            base.OnSizeChanged(e);
        }

        protected override void OnEnabledChanged(EventArgs e)
        {
            if (!Enabled) CancelInput();
            base.OnEnabledChanged(e);
        }

        protected override void OnVisibleChanged(EventArgs e)
        {
            if (!Visible) CancelInput();
            base.OnVisibleChanged(e);
        }

        protected override void OnHandleDestroyed(EventArgs e)
        {
            CancelInput();
            base.OnHandleDestroyed(e);
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                CancelInput();
                NativeClick = null;
                if (frame != null) frame.Dispose();
                frame = null;
                single.Dispose();
            }
            base.Dispose(disposing);
        }

        // Deliver test messages exclusively to this control, without moving
        // the desktop cursor or sending input to any other window.
        internal void CheckPress(Point client, bool second)
        {
            var point = new IntPtr((client.Y << 16) | client.X);
            var down = Message.Create(Handle, second ? 0x203 : 0x201, new IntPtr(1), point);
            var up = Message.Create(Handle, 0x202, IntPtr.Zero, point);
            WndProc(ref down);
            WndProc(ref up);
        }

#if ORIGINAL_SURFACE_TEST
        // Standalone, hidden test. Compile this file only with the symbol
        // above. A saved, validated 1024x768 menu capture is the sole input.
        private static void Require(bool ok, string name)
        {
            if (!ok) throw new InvalidOperationException(name);
        }

        private static byte[] Pixels(Bitmap image)
        {
            var result = new byte[FrameBytes];
            var bits = image.LockBits(new Rectangle(0, 0, FrameWidth, FrameHeight),
                ImageLockMode.ReadOnly, PixelFormat.Format32bppRgb);
            try
            {
                for (int y = 0; y < FrameHeight; ++y)
                    Marshal.Copy(IntPtr.Add(bits.Scan0, y * bits.Stride), result, y * FrameWidth * 4, FrameWidth * 4);
            }
            finally { image.UnlockBits(bits); }
            return result;
        }

        [STAThread]
        private static int Main(string[] args)
        {
            try { return CheckDisplay(args); }
            catch (Exception error)
            {
                Console.Error.WriteLine(error.GetType().Name + " " + error.Message);
                return 1;
            }
        }

        private static int CheckDisplay(string[] args)
        {
            using (var image = new Bitmap(args[0]))
            using (var parent = new Form { TopLevel = false, AutoScaleMode = AutoScaleMode.None })
            using (var view = new OriginalSurface())
            {
                Require(image.Size == new Size(FrameWidth, FrameHeight), "Capture dimensions");
                var source = Pixels(image);
                var input = (byte[])source.Clone();
                for (int i = 3; i < input.Length; i += 4) input[i] = 0;
                Point mapped;
                parent.Controls.Add(view);
                Require(parent.Handle != IntPtr.Zero && view.Handle != IntPtr.Zero && !parent.Visible, "Hidden parent");
                parent.ClientSize = image.Size;
                Require(!view.TryMap(Point.Empty, out mapped), "Empty frame received input");
                view.Present(input);
                Array.Clear(input, 0, input.Length);
                foreach (int n in new[] { 0, FrameBytes - 1, FrameBytes + 1 })
                {
                    bool refused = false;
                    try { view.Present(new byte[n]); } catch (ArgumentException) { refused = true; }
                    Require(refused, "Invalid frame accepted");
                }
                using (var render = new Bitmap(FrameWidth, FrameHeight, PixelFormat.Format32bppRgb))
                {
                    // DrawToBitmap's intermediate DC drops RGB(13,11,12).
                    // Render directly so even that colour is compared.
                    using (var g = Graphics.FromImage(render))
                    using (var paint = new PaintEventArgs(g, view.ClientRectangle))
                        view.OnPaint(paint);
                    var result = Pixels(render);
                    for (int i = 0; i < source.Length; ++i)
                        if (i % 4 != 3) Require(source[i] == result[i], "RGB mismatch");
                }
                foreach (Size size in new[] { new Size(960, 640), image.Size, new Size(1280, 960),
                                             new Size(1536, 1152), new Size(820, 901) })
                {
                    parent.ClientSize = size;
                    var box = view.Viewport;
                    Require(view.ClientSize == size && 3 * box.Width == 4 * box.Height &&
                            view.ClientRectangle.Contains(box), "Aspect ratio");
                    Require(view.TryMap(new Point(box.X + box.Width / 2, box.Y + box.Height / 2), out mapped)
                        && mapped == new Point(512, 384), "Pixel centre");
                    Require(!view.TryMap(new Point(box.Left - 1, box.Top), out mapped) &&
                            !view.TryMap(new Point(box.Right, box.Bottom - 1), out mapped) &&
                            !view.TryMap(new Point(box.Left, box.Top - 1), out mapped) &&
                            !view.TryMap(new Point(box.Right - 1, box.Bottom), out mapped), "Bar accepted input");
                    using (var target = new Bitmap(size.Width, size.Height))
                    {
                        view.DrawToBitmap(target, view.ClientRectangle);
                        if (box.Location != Point.Empty)
                            Require(target.GetPixel(0, 0).ToArgb() == Color.Black.ToArgb(), "Bar colour");
                        bool lit = false;
                        for (int x = box.Left; x < box.Right; x += 8)
                            for (int y = box.Top; y < box.Bottom; y += 8)
                                if (target.GetPixel(x,y).GetBrightness() > 0.5f) lit = true;
                        Require(lit, "Blank scaled surface");
                    }
                }
                parent.ClientSize = new Size(1100, 768);
                int singles = 0, doubles = 0;
                view.NativeClick += delegate(int x, int y, bool twice) {
                    Require(x == 512 && y == 384, "Native coordinates");
                    if (twice) doubles++; else singles++;
                };
                // Route messages exclusively through this hidden control.
                Action<int> click = count => view.CheckPress(new Point(550, 384), count == 2);
                click(1); click(2); view.FlushSingle();
                Require(doubles == 1 && singles == 0, "Double click sent an extra action");
                click(1); view.Present(source, true); click(2); view.FlushSingle();
                click(1); view.Enabled = false; view.Enabled = true; view.FlushSingle();
                view.OnMouseDown(new MouseEventArgs(MouseButtons.Left, 1, 340, 384, 0));
                view.OnMouseUp(new MouseEventArgs(MouseButtons.Left, 1, 550, 384, 0));
                view.FlushSingle();
                Require(singles == 0 && doubles == 1, "Stale event or drag");
                click(1); view.Present(source);
                var elapsed = System.Diagnostics.Stopwatch.StartNew();
                while (singles == 0 && elapsed.ElapsedMilliseconds < SystemInformation.DoubleClickTime + 500)
                {
                    Application.DoEvents();
                    System.Threading.Thread.Sleep(5);
                }
                Require(singles == 1, "Single click");
                click(1); view.ClearFrame(); view.FlushSingle();
                Require(!view.TryMap(Point.Empty, out mapped) && singles == 1, "Clear");
            }
            Console.WriteLine("OriginalSurface passed. RGB, 5 viewports, bounds, frame ownership and click routing.");
            return 0;
        }
#endif
    }
}
