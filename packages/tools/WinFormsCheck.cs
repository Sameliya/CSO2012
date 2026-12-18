using System;
using System.Drawing;
using System.Windows.Forms;

internal static class WinFormsCheck
{
    [STAThread]
    private static int Main()
    {
        Application.EnableVisualStyles();
        using (var form = new Form())
        {
            var size = new Size(780, 660);
            form.FormBorderStyle = FormBorderStyle.None;
            form.StartPosition = FormStartPosition.Manual;
            form.ClientSize = size;
            if (form.Handle == IntPtr.Zero || form.ClientSize != size || form.Visible) return 1;
            Console.WriteLine("WinForms: hidden 780 x 660 client area created");
        }
        return 0;
    }
}
