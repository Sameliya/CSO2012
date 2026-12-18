using System;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Text;

namespace Reunion.Battle
{
    internal static class OriginalLogin
    {
        private static readonly string[] Markers = {
            "Sandbox: AppContainer, zero capabilities, read-only Bin, x86",
            "GameUI: activated state=1 visible=1",
            "GameUI: login frame=0 visible=0", "GameUI: login frame=1 visible=0",
            "GameUI: login frame=2 visible=0", "GameUI: login frame=3 visible=1",
            "GameUI: original LoginPopup centered, both fields empty, labels verified",
            "GameUI: native base panel initialized and released", "Host: clean exit",
            "Sandbox: exit=0x00000000, timeout=no"
        };
        private static readonly string[] Names = {
            "ID", "Password", "LoginBtn", "CloseBtn", "JoinBtn", "IDPWSearchBtn", "CheckBtn"
        };
        private static readonly Rectangle[] Layout = {
            new Rectangle(450, 340, 211, 23), new Rectangle(450, 370, 211, 23),
            new Rectangle(447, 431, 108, 32), new Rectangle(558, 431, 108, 32),
            new Rectangle(450, 403, 100, 23), new Rectangle(561, 403, 100, 23),
            new Rectangle(561, 314, 100, 19)
        };

        private static void Require(bool value)
        {
            if (!value) throw new InvalidDataException("原版登录窗口未能完成绘制，请检查玩家包和原包。");
        }

        private static void ReadPixels(StreamReader source, BinaryWriter frame)
        {
            const int rowBytes = OriginalSurface.FrameWidth * 4;
            int marker = 0, row = 0, panels = 0, count = 0;
            for (string line; (line = source.ReadLine()) != null; )
            {
                Require(++count <= 4096 && line.Length <= 6000 && marker < Markers.Length);
                int index = Array.IndexOf(Markers, line);
                if (index >= 0)
                {
                    Require(index == marker++);
                    continue;
                }
                if (line.StartsWith("Menu row ", StringComparison.Ordinal))
                {
                    string prefix = "Menu row " + row.ToString(CultureInfo.InvariantCulture) + " ";
                    Require(row < OriginalSurface.FrameHeight && line.Length == prefix.Length + 5464 &&
                            line.StartsWith(prefix, StringComparison.Ordinal));
                    string encoded = line.Substring(prefix.Length);
                    byte[] pixels;
                    try { pixels = Convert.FromBase64String(encoded); }
                    catch (FormatException) { throw new InvalidDataException("原版登录画面数据有误。"); }
                    Require(pixels.Length == rowBytes && Convert.ToBase64String(pixels) == encoded);
                    frame.Write(pixels);
                    row++;
                    continue;
                }
                for (int i = 0; i < Names.Length; i++)
                {
                    if (!line.StartsWith("UI panel depth=1 name=" + Names[i] + " ", StringComparison.Ordinal)) continue;
                    Rectangle b = Layout[i];
                    string details = String.Format(CultureInfo.InvariantCulture,
                        " size={0}x{1} abs={2},{3} clip={2},{3},{4},{5} visible=1 ancestors=1 popup=0 ",
                        b.Width, b.Height, b.X, b.Y, b.Right, b.Bottom);
                    Require((panels & (1 << i)) == 0 && line.IndexOf(details, StringComparison.Ordinal) >= 0);
                    panels |= 1 << i;
                    break;
                }
                Require(!line.StartsWith("Host error:", StringComparison.Ordinal) &&
                        !line.StartsWith("UI: unsupported", StringComparison.Ordinal) &&
                        !line.StartsWith("UI: unexpected", StringComparison.Ordinal) &&
                        !line.StartsWith("Room row ", StringComparison.Ordinal) &&
                        !line.StartsWith("Channel row ", StringComparison.Ordinal) &&
                        !line.StartsWith("Member row ", StringComparison.Ordinal));
            }
            Require(marker == Markers.Length && panels == (1 << Names.Length) - 1 && row == OriginalSurface.FrameHeight);
        }

        // No credentials exist when the zero-capability supervisor paints this frame.
        internal static Stream Render(ProcessStartInfo start)
        {
            var frame = new MemoryStream(8 + Layout.Length * 8 + OriginalSurface.FrameBytes);
            try
            {
                using (var child = Process.Start(start))
                using (var writer = new BinaryWriter(frame, Encoding.ASCII, true))
                {
                    var errors = child.StandardError.ReadToEndAsync();
                    child.StandardInput.Close();
                    writer.Write(Encoding.ASCII.GetBytes("LOCAL12\0"));
                    foreach (Rectangle b in Layout)
                    {
                        writer.Write((ushort)b.X);
                        writer.Write((ushort)b.Y);
                        writer.Write((ushort)b.Width);
                        writer.Write((ushort)b.Height);
                    }
                    try { ReadPixels(child.StandardOutput, writer); }
                    finally
                    {
                        // Let the supervisor finish and remove its read grant on parse failure, too.
                        while (child.StandardOutput.ReadLine() != null) { }
                        child.WaitForExit();
                    }
                    Require(child.ExitCode == 0 && errors.GetAwaiter().GetResult().Length == 0);
                }
                frame.Position = 0;
                return frame;
            }
            catch
            {
                frame.Dispose();
                throw;
            }
        }
    }
}
