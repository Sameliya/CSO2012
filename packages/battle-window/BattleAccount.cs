using System;
using System.Globalization;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

namespace Reunion.Battle
{
    internal static class BattleAccount
    {
        private const string BadFrame = "账号房间返回了无效的响应。请核对加入器和房间版本。";

        internal static int Authenticate(BattleLink link, byte[] packet, CancellationToken cancel, bool preparation)
        {
            cancel.ThrowIfCancellationRequested();
            byte action = packet[0];
            byte wireAction = preparation && action == 1 ? (byte)3 : action;
            byte[] reply;
            try
            {
                packet[0] = wireAction;
                link.Send(packet);
                reply = link.Read(12000, cancel);
            }
            catch (IOException)
            {
                cancel.ThrowIfCancellationRequested();
                if (wireAction == 3) throw new IOException(PreparationVersion);
                throw;
            }
            finally { packet[0] = action; }
            if (reply.Length != 2 || reply[0] != wireAction || reply[1] > (action == 1 ? 5 : 4) ||
                (action == 2 && reply[1] == 2)) throw new InvalidDataException(wireAction == 3 ? PreparationVersion : BadFrame);
            return reply[1];
        }

        private const string PreparationVersion = "账号房未确认准备阶段。请确认房间仍然开启，并使用相互匹配的服务器和加入器版本。";

        private static long[] Balances(BattleLink link, string type, int count, int timeout, CancellationToken cancel)
        {
            return ParseBalances(link.Read(timeout, cancel), link.Seat, type, count);
        }

        internal static long[] ParseBalances(byte[] frame, int seat, string type, int count)
        {
            if (frame.Length > 12 + count * 20) throw new IOException(BadFrame);
            string[] fields = Encoding.ASCII.GetString(frame).Split('/');
            if (fields.Length != count + 2 || fields[0] != "CSO2012-" + type ||
                fields[1] != seat.ToString(CultureInfo.InvariantCulture))
                throw new IOException(BadFrame);
            var result = new long[count];
            for (int i = 0; i < result.Length; i++)
            {
                string field = fields[i + 2];
                if (!Int64.TryParse(field, NumberStyles.None, CultureInfo.InvariantCulture, out result[i]) ||
                    result[i] < 0 || result[i].ToString(CultureInfo.InvariantCulture) != field)
                    throw new IOException(BadFrame);
            }
            return result;
        }

        internal static string DisplayBalance(long[] values, int offset = 0)
        {
            return String.Format(CultureInfo.InvariantCulture,
                "余额 {0} 金币 · {1} 经验\n持有 {2} 个密码箱 · {3} 个破译芯片",
                values[offset], values[offset + 1], values[offset + 2], values[offset + 3]);
        }

        internal static string ReadProfile(BattleLink link, CancellationToken cancel, Action<string> checkLog)
        {
            long[] total = Balances(link, "P1", 4, 12000, cancel);
            if (checkLog != null) checkLog(String.Format(CultureInfo.InvariantCulture,
                "Account profile: seat={0} coins={1} xp={2} boxes={3} chips={4}",
                link.Seat, total[0], total[1], total[2], total[3]));
            return DisplayBalance(total, 0);
        }

        internal static string ReadReceipt(BattleLink link, Action<string> showBalance, Action<string> checkLog)
        {
            long[] values;
            try
            {
                values = Balances(link, "R1", 6, 30000, CancellationToken.None);
                if (values[0] > values[2] || values[1] > values[3]) throw new IOException(BadFrame);
            }
            catch (IOException)
            {
                if (checkLog != null) checkLog("Account receipt unavailable.");
                return "未收到本场奖励确认。可用新邀请重登核对余额。";
            }
            if (checkLog != null) checkLog(String.Format(CultureInfo.InvariantCulture,
                "Account receipt: seat={0} earnedCoins={1} earnedXP={2} coins={3} xp={4} boxes={5} chips={6}",
                link.Seat, values[0], values[1], values[2], values[3], values[4], values[5]));
            showBalance(DisplayBalance(values, 2));
            return values[0] == 0 && values[1] == 0 ? "本场没有账号奖励。" :
                String.Format(CultureInfo.InvariantCulture, "本场已到账 {0} 金币、{1} 经验。", values[0], values[1]);
        }

        private static InvalidDataException FixtureError()
        {
            return new InvalidDataException("便携账号预检输入有误。");
        }

        // Only checked after a loopback account invitation has been validated.
        // Format: step count, followed by fixed [expected reply, 51-byte input] entries.
        internal static byte[][] ReadCheckSteps(Stream input, bool requireEnd = true)
        {
            int count = input.ReadByte();
            if (count < 1 || count > 8) throw FixtureError();
            var steps = new byte[count][];
            try
            {
                for (int i = 0; i < count; i++)
                {
                    byte[] step = steps[i] = new byte[52];
                    for (int read = 0; read < step.Length;)
                    {
                        int n = input.Read(step, read, step.Length - read);
                        if (n <= 0) throw FixtureError();
                        read += n;
                    }
                    int status = step[0], action = step[1], name = step[2], password = step[3];
                    if ((action == 0 || action == 1 && status == 0) != (i == count - 1) ||
                        action > 2 || status > (action == 1 ? 5 : 4) || (action == 2 && status == 2))
                        throw FixtureError();
                    if (action == 0)
                    {
                        for (int j = 0; j < step.Length; j++) if (step[j] != 0) throw FixtureError();
                        continue;
                    }
                    if (name != 13 || password < 8 || password > 32 ||
                        !Regex.IsMatch(Encoding.ASCII.GetString(step, 4, name), @"\Agame_[a-f0-9]{8}\z",
                                       RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)) throw FixtureError();
                    for (int j = 4 + name; j < 20; j++) if (step[j] != 0) throw FixtureError();
                    for (int j = 20; j < 20 + password; j++) if (step[j] < 33 || step[j] > 126) throw FixtureError();
                    for (int j = 20 + password; j < step.Length; j++) if (step[j] != 0) throw FixtureError();
                }
                if (requireEnd && input.ReadByte() != -1) throw FixtureError();
                return steps;
            }
            catch
            {
                ClearCheckSteps(steps);
                throw;
            }
        }

        internal static byte[] ReadStoreActions(Stream input)
        {
            int count = input.ReadByte();
            if (count < 0 || count > 6) throw FixtureError();
            var actions = new byte[count];
            for (int i = 0; i < count; ++i)
            {
                int action = input.ReadByte();
                if (action < 1 || action > 8 || (action == 7 && i != count - 1)) throw FixtureError();
                actions[i] = (byte)action;
            }
            if (input.ReadByte() != -1) throw FixtureError();
            return actions;
        }

        internal static void ClearCheckSteps(byte[][] steps)
        {
            if (steps != null)
                foreach (byte[] step in steps)
                    if (step != null) Array.Clear(step, 0, step.Length);
        }
    }
}
