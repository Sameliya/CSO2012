using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Reunion.Battle
{
    internal sealed class BattlePreparation
    {
        internal const string Ended = "本场准备已超时或房间已关闭，未进入对局。请让房主重新开房。";
        internal const string Cancelled = "已退出本场准备，未进入对局。如需再加入，请让房主重新开房。";
        private const string BadReply = "准备阶段返回了无效的响应。请核对服务器与加入器版本。";
        private readonly BattleLink link;
        private readonly CancellationToken cancel;
        private readonly string root, supervisor;
        private readonly OriginalFiles.Paths paths;
        private ushort sequence;

        internal int Seat { get { return link.Seat; } }

        internal BattlePreparation(BattleLink link, CancellationToken cancel, string root, string supervisor, OriginalFiles.Paths paths)
        {
            this.link = link;
            this.cancel = cancel;
            this.root = root;
            this.supervisor = supervisor;
            this.paths = paths;
        }

        // Only the current preparation worker has the connection. Each request
        // consumes a fresh number, including an interrupted purchase or draw.
        internal byte[] Exchange(byte operation, uint x = 0, uint y = 0)
        {
            cancel.ThrowIfCancellationRequested();
            if (sequence >= 128) throw new IOException("本场准备操作已达上限，未进入对局。请让房主重新开房。");
            ++sequence;
            byte[] packet = { 0x43, operation, (byte)sequence, (byte)(sequence >> 8), 0, 0, 0, 0, 0, 0, 0, 0 };
            Buffer.BlockCopy(BitConverter.GetBytes(x), 0, packet, 4, 4);
            Buffer.BlockCopy(BitConverter.GetBytes(y), 0, packet, 8, 4);
            byte[] response;
            try
            {
                link.Send(packet);
                response = link.Read(12000, cancel);
            }
            catch (IOException)
            {
                cancel.ThrowIfCancellationRequested();
                if (operation >= 16)
                    throw new IOException("商店或仓库交易未收到确认。请用新邀请重登核对余额和库存。");
                throw new IOException(Ended);
            }
            if (response.Length <= 4 || response[0] != packet[0] || response[1] != packet[1] ||
                response[2] != packet[2] || response[3] != packet[3]) throw new InvalidDataException(BadReply);
            var payload = new byte[response.Length - 4];
            Buffer.BlockCopy(response, 4, payload, 0, payload.Length);
            return payload;
        }

        private long[] Profile(byte operation)
        {
            return BattleAccount.ParseBalances(Exchange(operation), Seat, "P1", 4);
        }

        internal string Ready() { return BattleAccount.DisplayBalance(Profile(1)); }

        internal T WaitForChoice<T>(Task<T> choice)
        {
            try
            {
                while (!choice.Wait(250, cancel))
                    if (!link.PreparationOpen()) throw new IOException(Ended);
            }
            catch (AggregateException) { return choice.GetAwaiter().GetResult(); }
            cancel.ThrowIfCancellationRequested();
            return choice.GetAwaiter().GetResult();
        }

        private long[] OpenPage(IWin32Window owner, bool inventory, byte script, OriginalShop.Test? check,
            Action<int, int, Bitmap> capture, Action<string> checkLog, out bool timedOut)
        {
            byte page = inventory ? (byte)14 : (byte)13;
            var commerce = new OriginalCommerce(this, page, script);
            long[] balance = null;
            bool viewerTimedOut = OriginalShop.RunHosted(owner, inventory, check, render => {
                commerce.Run(SeatProcess.StartInfo(supervisor, root, inventory ? "game-stock" : "game-shop"), render);
                if (commerce.Opened) balance = Profile(15);
            }, WaitForChoice, capture);
            timedOut = viewerTimedOut || commerce.TimedOut;
            if (checkLog != null)
            {
                OriginalCommerce.Require(!timedOut && balance != null);
                commerce.VerifyCheck(checkLog);
            }
            return balance;
        }

        internal string View(IWin32Window owner, bool inventory, out bool timedOut)
        {
            long[] balances = OpenPage(owner, inventory, 0, null, null, null, out timedOut);
            return balances == null ? null : BattleAccount.DisplayBalance(balances);
        }

        internal bool RunCheck(byte[] actions, Action<string> log)
        {
            string evidence = null;
            for (int index = 0; index < actions.Length; ++index)
            {
                byte action = actions[index];
                if (action == 7)
                {
                    log("Store cancelled: seat=" + Seat);
                    return false;
                }
                if (evidence == null)
                {
                    string directory = paths.DirectoryPath(Path.Combine(paths.HostDirectory, "store-evidence"), true);
                    evidence = paths.DirectoryPath(Path.Combine(directory, Guid.NewGuid().ToString("N")), true);
                }
                string batch = String.Format(CultureInfo.InvariantCulture, "seat{0}-step{1}-op{2}", Seat, index + 1, action);
                Action<int, int, Bitmap> capture = (frame, state, bitmap) => {
                    string name = String.Format(CultureInfo.InvariantCulture, "{0}-frame{1}-state{2}.png", batch, frame, state);
                    using (var output = new FileStream(Path.Combine(evidence, name), FileMode.CreateNew, FileAccess.Write, FileShare.None))
                        bitmap.Save(output, ImageFormat.Png);
                };
                bool timedOut;
                long[] balance = OpenPage(null, action != 1 && action != 2, action, TestFor(action), capture, log, out timedOut);
                log(String.Format(CultureInfo.InvariantCulture, "Store action: seat={0} op={1} coins={2} xp={3} boxes={4} chips={5}",
                    Seat, action, balance[0], balance[1], balance[2], balance[3]));
            }
            return true;
        }

        private static OriginalShop.Test TestFor(byte action)
        {
            switch (action)
            {
                case 1: return OriginalShop.Test.CancelPurchase;
                case 2: return OriginalShop.Test.PurchaseDeagle;
                case 3: return OriginalShop.Test.EquipDeagle;
                case 4: return OriginalShop.Test.EquipUsp;
                case 5: return OriginalShop.Test.CancelBox;
                case 6: return OriginalShop.Test.OpenBox;
                case 8: return OriginalShop.Test.Close;
                default: throw new InvalidDataException("便携账号预检输入有误。");
            }
        }
    }
}
