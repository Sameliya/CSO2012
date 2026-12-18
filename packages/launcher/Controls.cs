using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Windows.Forms;

namespace Reunion
{
    internal enum Finish { Copper, Graphite, Tab, Close }

    internal sealed class MetalButton : Button
    {
        private readonly Finish style;
        private bool hover, down;

        internal MetalButton(string text, Finish finish, int index)
        {
            Text = text;
            style = finish;
            TabIndex = index;
            TabStop = finish != Finish.Close;
            Cursor = Cursors.Hand;
            FlatStyle = FlatStyle.Flat;
            FlatAppearance.BorderSize = 0;
            UseVisualStyleBackColor = false;
            // Tab controls share a double-buffered strip. Paint every pixel
            // to avoid stale button text with a translated parent DC.
            BackColor = finish == Finish.Tab ? Color.FromArgb(28,28,30) : Color.Transparent;
            DoubleBuffered = true;
            AccessibleName = finish == Finish.Close ? "关闭" : text;
        }

        protected override void OnTextChanged(EventArgs e)
        {
            base.OnTextChanged(e);
            AccessibleName = style == Finish.Close ? "关闭" : Text;
            Invalidate();
        }

        protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); hover = true; Invalidate(); }
        protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); hover = down = false; Invalidate(); }
        protected override void OnMouseDown(MouseEventArgs e) { base.OnMouseDown(e); down = true; Invalidate(); }
        protected override void OnMouseUp(MouseEventArgs e) { down = false; Invalidate(); base.OnMouseUp(e); }
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            var box = ClientRectangle;
            if (style == Finish.Close)
            {
                if (hover) g.Clear(Color.FromArgb(152, 62, 37));
                g.SmoothingMode = SmoothingMode.AntiAlias;
                using (var pen = new Pen(Color.Gainsboro, Math.Max(1.5f, Width / 12f)))
                {
                    int a = Width / 4, b = Width - a - 1;
                    g.DrawLine(pen, a, a, b, b);
                    g.DrawLine(pen, a, b, b, a);
                }
                return;
            }
            if (style == Finish.Tab)
            {
                using (var fill = new LinearGradientBrush(box, Color.FromArgb(65,65,66), Color.FromArgb(13,13,14), 90f))
                {
                    fill.InterpolationColors = new ColorBlend {
                        Colors = new[] { Color.FromArgb(65,65,66), Color.FromArgb(37,37,38),
                                         Color.FromArgb(22,22,23), Color.FromArgb(13,13,14) },
                        Positions = new[] { 0f,0.47f,0.5f,1f } };
                    g.FillRectangle(fill,box);
                }
                if (hover) using (var shade = new SolidBrush(Color.FromArgb(34, 255, 198, 94))) g.FillRectangle(shade, box);
                g.DrawLine(Pens.Black, Width-2, 4, Width-2, Height-5);
                g.DrawLine(Pens.DimGray, Width-1, 4, Width-1, Height-5);
            }
            else
            {
                bool copper = style == Finish.Copper;
                Color[] colors = copper
                    ? new[] { Color.FromArgb(194,132,101), Color.FromArgb(109,52,34), Color.FromArgb(72,27,14), Color.FromArgb(37,11,5) }
                    : new[] { Color.FromArgb(111,113,116), Color.FromArgb(51,52,55), Color.FromArgb(31,32,34), Color.FromArgb(11,11,12) };
                if (down) Array.Reverse(colors);
                g.SmoothingMode = SmoothingMode.AntiAlias;
                using (var path = Skin.Round(0, 0, Width-1, Height-1, Math.Max(3, Height/6)))
                using (var brush = new LinearGradientBrush(box, colors[0], colors[3], 90f))
                using (var line = new Pen(hover ? Color.Bisque : Color.FromArgb(164,155,146)))
                {
                    brush.InterpolationColors = new ColorBlend { Colors = colors, Positions = new[] {0f,0.47f,0.52f,1f} };
                    g.FillPath(brush, path);
                    if (hover) using (var light = new SolidBrush(Color.FromArgb(34,255,203,150))) g.FillPath(light, path);
                    g.DrawPath(line, path);
                }
            }
            if (down) box.Offset(1, 1);
            Color ink = !Enabled ? Color.Silver : style == Finish.Tab ? Color.FromArgb(255,221,142) : Color.WhiteSmoke;
            var flags = TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine;
            var shadow = box;
            shadow.Offset(0, 1);
            TextRenderer.DrawText(g, Text, Font, shadow, Color.Black, flags);
            TextRenderer.DrawText(g, Text, Font, box, ink, flags);
            if (Focused && ShowFocusCues)
                ControlPaint.DrawFocusRectangle(g, Rectangle.Inflate(ClientRectangle, -4, -4), Color.White, Color.Black);
        }
    }

    internal abstract class Skin : Form
    {
        protected readonly float Zoom;
        private Point? drag;
        protected Skin(float zoom, int width, int height)
        {
            Zoom = zoom;
            AutoScaleMode = AutoScaleMode.None;
            FormBorderStyle = FormBorderStyle.None;
            StartPosition = FormStartPosition.CenterScreen;
            DoubleBuffered = true;
            BackColor = Color.FromArgb(19,20,22);
            ClientSize = new Size(Px(width), Px(height));
        }
        internal static float DisplayScale()
        {
            var screen = Screen.FromPoint(Cursor.Position).WorkingArea;
            using (var graphics = Graphics.FromHwnd(IntPtr.Zero))
                return Math.Min(graphics.DpiX / 96f, Math.Min((screen.Width - 8) / 780f, (screen.Height - 8) / 660f));
        }
        protected int Px(int size) { return (int)Math.Round(size * Zoom); }
        protected Rectangle Rect(int x, int y, int w, int h) { return Rectangle.FromLTRB(Px(x), Px(y), Px(x + w), Px(y + h)); }
        protected Font Face(int size, bool bold)
        {
            return new Font("Microsoft YaHei UI", size * Zoom, bold ? FontStyle.Bold : FontStyle.Regular, GraphicsUnit.Pixel);
        }
        internal static GraphicsPath Round(int x, int y, int w, int h, int radius)
        {
            var path = new GraphicsPath();
            int d = 2 * radius;
            path.AddArc(x,y,d,d,180,90);
            path.AddArc(x+w-d,y,d,d,270,90);
            path.AddArc(x+w-d,y+h-d,d,d,0,90);
            path.AddArc(x,y+h-d,d,d,90,90);
            path.CloseFigure();
            return path;
        }
        protected void Gradient(Graphics g, Rectangle bounds, Color from, Color to)
        {
            using (var brush = new LinearGradientBrush(bounds, from, to, 90f)) g.FillRectangle(brush, bounds);
        }
        protected void Caption(Graphics g, string title, int size, bool bold, Rectangle box, Color ink)
        {
            using (var font = Face(size, bold))
                TextRenderer.DrawText(g, title, font, box, ink,
                    TextFormatFlags.VerticalCenter | TextFormatFlags.Left | TextFormatFlags.NoPadding |
                    TextFormatFlags.EndEllipsis | TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix);
        }
        protected MetalButton AddButton(string text, Finish style, int tab, Rectangle box, int size, EventHandler action)
        {
            var button = new MetalButton(text, style, tab) { Bounds = box, Font = Face(size, true) };
            button.Click += action;
            Controls.Add(button);
            return button;
        }
        protected override void OnMouseDown(MouseEventArgs e)
        {
            if (e.Button == MouseButtons.Left && e.Y <= Px(155))
            {
                drag = e.Location;
                Capture = true;
            }
            base.OnMouseDown(e);
        }
        protected override void OnMouseMove(MouseEventArgs e)
        {
            if (drag.HasValue && Capture) Location = Cursor.Position - new Size(drag.Value);
            base.OnMouseMove(e);
        }
        protected override void OnMouseUp(MouseEventArgs e) { drag = null; Capture = false; base.OnMouseUp(e); }
    }
}
