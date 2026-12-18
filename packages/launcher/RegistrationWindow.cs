using System;
using System.Drawing;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Reunion
{
    internal sealed class RegistrationWindow : Skin
    {
        private readonly Master master;
        private readonly Uri api;
        private readonly TextBox username, password, repeat;
        private readonly MetalButton submit, cancel;
        internal string Feedback { get; private set; }
        internal Registration? Result { get; private set; }

        internal RegistrationWindow(Master service, Uri address, float zoom) : base(zoom, 416, 368)
        {
            master = service;
            api = address;
            Text = "账号注册";
            StartPosition = FormStartPosition.CenterParent;
            ShowInTaskbar = false;
            username = Field("账号", 0, 88, false);
            password = Field("密码", 1, 151, true);
            repeat = Field("确认密码", 2, 214, true);
            submit = AddButton("注册账号", Finish.Copper, 3, Rect(112,307,155,34),15, async delegate { await Submit(); });
            cancel = AddButton("取消", Finish.Graphite, 4, Rect(277,307,108,34),15, delegate { Close(); });
            AddButton("×", Finish.Close, 5, Rect(383,12,21,21),12,delegate { Close(); });
            AcceptButton = submit;
            CancelButton = cancel;
            ActiveControl = username;
        }

        private TextBox Field(string name, int tab, int y, bool hidden)
        {
            var input = new TextBox {
                Name = name, AccessibleName = name, TabIndex = tab, BorderStyle = BorderStyle.None,
                BackColor = Color.WhiteSmoke, ForeColor = Color.FromArgb(30,30,31),
                Font = Face(15,false), Bounds = Rect(123,y+4,252,24),
                MaxLength = hidden ? 64 : 32, UseSystemPasswordChar = hidden, ImeMode = ImeMode.Disable
            };
            input.Enter += delegate { Invalidate(); };
            input.Leave += delegate { Invalidate(); };
            Controls.Add(input);
            return input;
        }

        private void InputCaption(Graphics g, TextBox box, int y)
        {
            Caption(g,box.Name,14,true,Rect(28,y,82,30),Color.WhiteSmoke);
            g.FillRectangle(box.Focused ? Brushes.Peru : Brushes.DimGray,Rect(111,y-1,275,32));
            g.FillRectangle(Brushes.WhiteSmoke,Rect(112,y,273,30));
        }

        private void Explain(string text, TextBox field)
        {
            Feedback = text;
            if (field != null) { field.Focus(); field.SelectAll(); }
            Invalidate();
        }
        internal async Task Submit()
        {
            if (Result == Registration.Success) { DialogResult = DialogResult.OK; return; }
            if (!submit.Enabled) return;
            Result = null;
            if (!Master.ValidUsername(username.Text)) { Explain("请检查账号的长度和字符。", username); return; }
            if (!Master.ValidPassword(password.Text)) { Explain("请检查密码的长度和字符。", password); return; }
            if (repeat.Text != password.Text) { Explain("两次输入的密码不一致。", repeat); return; }

            Feedback = null;
            submit.Enabled = username.Enabled = password.Enabled = repeat.Enabled = false;
            submit.Text = "提交中…";
            Invalidate();
            var result = await master.Register(username.Text, password.Text);
            if (IsDisposed) return;
            submit.Enabled = true;
            Result = result;
            if (result == Registration.Success)
            {
                password.Clear();
                repeat.Clear();
                cancel.Visible = false;
                submit.Bounds = Rect(230,307,155,34);
                CancelButton = submit;
                submit.Text = "完成";
                submit.Focus();
                Explain("注册成功，请记住账号和密码。", null);
                return;
            }
            username.Enabled = password.Enabled = repeat.Enabled = true;
            submit.Text = "注册账号";
            switch (result)
            {
                case Registration.Duplicate: Explain("账号已存在，请换一个。", username); break;
                case Registration.Invalid: Explain("账号或密码格式有误，请检查。", username); break;
                case Registration.Busy: Explain("注册过于频繁，请稍后重试。", null); break;
                case Registration.Unavailable: Explain("注册服务暂不可用，请稍后重试。", null); break;
                case Registration.Offline: Explain("主控未响应，请检查服务后重试。", null); break;
                default: Explain("服务响应异常，暂时无法确认注册结果。", null); break;
            }
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            var g = e.Graphics;
            Gradient(g, ClientRectangle, Color.FromArgb(54,55,58), Color.FromArgb(25,25,27));
            Gradient(g, Rect(1,1,414,44),Color.FromArgb(83,84,86),Color.FromArgb(26,26,28));
            g.DrawRectangle(Pens.Gray,0,0,ClientSize.Width-1, ClientSize.Height-1);
            Caption(g,"账号注册",17,true,Rect(22,0,250,44), Color.FromArgb(255,221,142));
            Caption(g,"注册服务    " + api.Authority,12,false,Rect(28,45,352,36),Color.Silver);
            InputCaption(g,username,88);
            Caption(g,"4–16 位英文字母、数字或下划线",12,false,Rect(112,119,270,26),Color.LightGray);
            InputCaption(g,password,151);
            Caption(g,"8–32 位英文、数字或符号，不含空格",12,false,Rect(112,182,270,26),Color.LightGray);
            InputCaption(g,repeat,214);
            Caption(g,Feedback ?? "请使用专用密码，避免与其他平台共用。",13,false,Rect(28,252,366,40),
                Feedback == null ? Color.LightGray : Result == Registration.Success ? Color.LightGreen : Color.LightSalmon);
        }
    }
}
