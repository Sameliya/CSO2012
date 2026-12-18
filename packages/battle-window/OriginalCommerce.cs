using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Text.RegularExpressions;

namespace Reunion.Battle
{
    internal sealed class CommerceSnapshot
    {
        // Offsets include the two-byte envelope consumed by CommerceFlow.
        private const int Progress = 3, Loadout = Progress + 28, Offers = Loadout + 31;
        private const int Defaults = Offers + 143, Bag = Defaults + 108, BagRows = Bag + 3;
        internal readonly byte[] Packet;
        internal readonly int Code, Coins, Boxes, Chips, Group, Secondary;
        internal readonly uint Owner, Decoder;

        internal CommerceSnapshot(byte[] packet, byte operation, uint owner)
        {
            OriginalCommerce.Require(packet.Length >= BagRows && packet.Length <= 2050 &&
                BitConverter.ToUInt16(packet, 0) == packet.Length - 2);
            Packet = packet;
            Code = packet[2];
            Owner = BitConverter.ToUInt32(packet, Progress + 1);
            Coins = BitConverter.ToInt32(packet, Progress + 18);
            Boxes = BitConverter.ToUInt16(packet, Progress + 26);
            Group = packet[Loadout + 4];
            int rowsEnd = BagRows + 21 * BitConverter.ToUInt16(packet, Bag + 1);
            OriginalCommerce.Require((operation == 16 ? Code >= 1 && Code <= 5 : operation == 17 ? Code == 6 || Code == 7 :
                operation == 18 ? Code == 8 || Code == 9 : Code == 0) && Owner > 0 && Owner <= Int32.MaxValue &&
                (owner == 0 || Owner == owner) && Coins >= 0 && Group <= 2 && rowsEnd <= packet.Length &&
                packet[Progress] == 0x9d && BitConverter.ToUInt16(packet, Loadout) == 0x024d &&
                BitConverter.ToUInt16(packet, Offers) == 0x0048 && packet[Offers + 2] == 5 &&
                packet[Defaults] == 0x98 && packet[Bag] == 0x9a);
            Secondary = BitConverter.ToUInt16(packet, Loadout + 9 + 8 * Group);
            for (int row = BagRows; row < rowsEnd; row += 21)
            {
                if (BitConverter.ToUInt16(packet, row + 3) != 165) continue;
                OriginalCommerce.Require(Decoder == 0);
                Decoder = BitConverter.ToUInt16(packet, row);
                Chips = BitConverter.ToUInt16(packet, row + 5);
                OriginalCommerce.Require(Decoder >= 0x4000 && Decoder <= 0x7fff && Chips > 0 &&
                    packet[row + 2] == 1 && packet[row + 7] == 0 && BitConverter.ToUInt32(packet, row + 13) == 0);
            }
        }

        internal bool HasOffer(uint item, uint offer)
        {
            if (offer < 100000) return false;
            for (int at = Offers + 3; at < Defaults; at += 28)
                if (BitConverter.ToUInt32(Packet, at) == item && BitConverter.ToUInt32(Packet, at + 6) == offer) return true;
            return false;
        }

        internal bool DeagleExpired()
        {
            int end = BagRows + 21 * BitConverter.ToUInt16(Packet, Bag + 1);
            for (int row = BagRows; row < end; row += 21)
            {
                if (BitConverter.ToUInt16(Packet, row + 3) != 4) continue;
                uint expiry = BitConverter.ToUInt32(Packet, row + 13);
                return expiry != 0 && expiry <= DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            }
            return false;
        }
    }

    // The supervisor validates each private gesture and the original callbacks.
    // This peer also binds those callbacks to the current page and TLS snapshot.
    internal sealed class OriginalCommerce
    {
        private static readonly string[] Start = {
            "Sandbox: AppContainer, zero capabilities, read-only Bin, x86",
            "GameUI: activated state=1 visible=1", "Commerce: profile"
        };
        private static readonly string[] End = {
            "Commerce: closed", "GameUI: native base panel initialized and released",
            "Host: clean exit", "Sandbox: exit=0x00000000, timeout=no"
        };
        private static readonly Regex EquipmentPaint = new Regex(
            @"\AGameUI: stock equip group=([0-2]) slot=1 before=([46]) target=([46]) after=([46]) code=([89])\z",
            RegexOptions.CultureInvariant);
        private const int MaxFrames = 25;
        private readonly byte page, script;
        private readonly BattlePreparation peer;
        private readonly List<int> states = new List<int>();
        private readonly byte[] pixels = new byte[OriginalSurface.FrameBytes];
        private CommerceSnapshot snapshot, beforeEquip;
        private int targetItem, requestedEquip, lastState, paintCode, receiptState = -1;
        private Rectangle targetBounds, clickedEquip;
        private byte[] lastGesture;
        private int rows, step, buys, draws, equips, initialCoins;
        private bool closing;
        internal bool TimedOut { get; private set; }
        internal bool Opened { get { return snapshot != null; } }

        internal OriginalCommerce(BattlePreparation peer, byte page, byte script)
        {
            this.peer = peer;
            this.page = page;
            this.script = script;
        }

        internal static void Require(bool valid)
        {
            if (!valid) throw new InvalidDataException("原版商店或仓库数据异常。请用新邀请重登核对余额和库存。");
        }

        private static uint Number(string text)
        {
            uint value;
            Require(UInt32.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out value) &&
                text == value.ToString(CultureInfo.InvariantCulture));
            return value;
        }

        private static void Write(Stream pipe, byte[] frame)
        {
            try
            {
                pipe.Write(frame, 0, frame.Length);
                pipe.Flush();
            }
            catch (IOException) { throw new EndOfStreamException(); }
        }

        private bool Clicked(Rectangle bounds)
        {
            return lastGesture != null && lastGesture[1] == 0 &&
                bounds.Contains(BitConverter.ToUInt16(lastGesture, 2), BitConverter.ToUInt16(lastGesture, 4));
        }

        private void Row(string line)
        {
            const int rowBytes = OriginalSurface.FrameWidth * 4;
            string prefix = "Menu row " + rows.ToString(CultureInfo.InvariantCulture) + " ";
            Require(step == Start.Length && !closing && beforeEquip == null && rows < OriginalSurface.FrameHeight &&
                line.Length == prefix.Length + 5464 && line.StartsWith(prefix, StringComparison.Ordinal));
            string encoded = line.Substring(prefix.Length);
            byte[] row;
            try { row = Convert.FromBase64String(encoded); }
            catch (FormatException) { Require(false); throw; }
            Require(row.Length == rowBytes && Convert.ToBase64String(row) == encoded);
            Buffer.BlockCopy(row, 0, pixels, rows++ * rowBytes, rowBytes);
        }

        private void EquipTarget(string line)
        {
            string[] fields = line.Substring("Commerce: equip-target ".Length).Split(' ');
            Require(page == 14 && step == Start.Length && !closing && targetItem == 0 &&
                rows == OriginalSurface.FrameHeight && fields.Length == 5);
            uint item = Number(fields[0]), left = Number(fields[1]), top = Number(fields[2]),
                right = Number(fields[3]), bottom = Number(fields[4]);
            Require((item == 4 || item == 6) && item != snapshot.Secondary && left >= 508 && right <= 994 &&
                top >= 109 && bottom <= 666 && right > left && bottom > top && right - left <= 59 && bottom - top <= 23);
            targetItem = (int)item;
            targetBounds = Rectangle.FromLTRB((int)left, (int)top, (int)right, (int)bottom);
        }

        private void Page(string line, Stream pipe, Func<byte[], byte[], byte[]> render)
        {
            string prefix = "Commerce: page=" + page + " state=";
            Require(step == Start.Length && !closing && beforeEquip == null && rows == OriginalSurface.FrameHeight &&
                line.Length == prefix.Length + 1 && line.StartsWith(prefix, StringComparison.Ordinal) && states.Count < MaxFrames);
            int state = line[prefix.Length] - '0';
            Require(states.Count != 0 || state == 0);
            if (page == 13)
            {
                Require(state >= 0 && state <= 3 && (state == 3) == (receiptState == 3) &&
                    (state != 2 || lastState == 2 || lastState == 1 && Clicked(new Rectangle(578, 515, 98, 32))));
            }
            else
            {
                Require((state == 0 || state == 4 || state == 5) && (targetItem == 0 || state == 0) &&
                    (receiptState != 5 || state == 5) && (state != 5 || receiptState == 5 || lastState == 5) &&
                    (state != 4 || lastState == 4 || lastState == 5 || Clicked(new Rectangle(895, 737, 124, 30))));
            }
            receiptState = -1;
            var header = new byte[script == 3 || script == 4 ? 12 : 6];
            header[0] = page;
            header[1] = (byte)state;
            Buffer.BlockCopy(BitConverter.GetBytes(snapshot.Coins), 0, header, 2, 4);
            if (header.Length == 12)
            {
                header[6] = (byte)targetItem;
                if (targetItem != 0)
                {
                    Buffer.BlockCopy(BitConverter.GetBytes((ushort)(targetBounds.Left + targetBounds.Width / 2)), 0, header, 7, 2);
                    Buffer.BlockCopy(BitConverter.GetBytes((ushort)(targetBounds.Top + targetBounds.Height / 2)), 0, header, 9, 2);
                }
                header[11] = (byte)snapshot.Secondary;
            }
            states.Add(state);
            rows = 0;
            byte[] gesture = render(header, pixels);
            Require(gesture.Length == 6 && gesture[0] == page && gesture[1] <= 2 &&
                (gesture[1] == 2 ? BitConverter.ToUInt32(gesture, 2) == 0 :
                    BitConverter.ToUInt16(gesture, 2) < OriginalSurface.FrameWidth &&
                    BitConverter.ToUInt16(gesture, 4) < OriginalSurface.FrameHeight) &&
                (states.Count < MaxFrames || gesture[1] == 2));
            closing = gesture[1] == 2;
            lastState = state;
            lastGesture = gesture;
            requestedEquip = targetItem;
            clickedEquip = targetBounds;
            targetItem = 0;
            targetBounds = Rectangle.Empty;
            Write(pipe, new byte[] { 6, 0, page, gesture[1], gesture[2], gesture[3], gesture[4], gesture[5] });
        }

        private void Purchase(string line, Stream pipe)
        {
            string[] words = line.Substring("Commerce: buy ".Length).Split(' ');
            Require(page == 13 && lastState == 2 && words.Length == 2 &&
                Clicked(new Rectangle(586, 451, 98, 32)) && (script == 0 || script == 2 && buys == 0));
            uint item = Number(words[0]), offer = Number(words[1]);
            Require(snapshot.HasOffer(item, offer) && (script != 2 || item == 4));
            int coins = snapshot.Coins;
            Update(16, item, offer);
            if (script == 2)
                Require(coins >= 50 ? snapshot.Code == 1 && snapshot.Coins == coins - 50 : snapshot.Code == 2 && snapshot.Coins == coins);
            ++buys;
            receiptState = 3;
            Write(pipe, snapshot.Packet);
        }

        private void Draw(string line, Stream pipe)
        {
            uint slot = Number(line.Substring("Commerce: draw ".Length));
            Require(page == 14 && lastState == 4 && Clicked(new Rectangle(405, 500, 201, 121)) &&
                snapshot.Boxes > 0 && snapshot.Chips > 0 && snapshot.Decoder == slot &&
                (script == 0 || script == 6 && draws == 0));
            int boxes = snapshot.Boxes, chips = snapshot.Chips;
            Update(17, slot);
            if (script == 6) Require(snapshot.Code == 6 && snapshot.Boxes == boxes - 1 && snapshot.Chips == chips - 1);
            ++draws;
            receiptState = 5;
            Write(pipe, snapshot.Packet);
        }

        private void Equip(string line, Stream pipe)
        {
            uint item = Number(line.Substring("Commerce: equip ".Length));
            Require(page == 14 && lastState == 0 && (item == 4 || item == 6) && item == requestedEquip && Clicked(clickedEquip) &&
                (script == 0 || equips == 0 && (script == 3 && item == 4 || script == 4 && item == 6)));
            beforeEquip = snapshot;
            Update(18, item);
            if (script != 0) Require(snapshot.Code == 8 && snapshot.Secondary == item);
            ++equips;
            Write(pipe, snapshot.Packet);
        }

        private void VerifyEquipPaint(string line)
        {
            Match match = EquipmentPaint.Match(line);
            Require(beforeEquip != null && match.Success && !closing && rows == 0 && step == Start.Length);
            int after = match.Groups[4].Value[0] - '0';
            Require(match.Groups[1].Value[0] - '0' == snapshot.Group && match.Groups[2].Value[0] - '0' == beforeEquip.Secondary &&
                match.Groups[3].Value[0] - '0' == requestedEquip && match.Groups[5].Value[0] - '0' == snapshot.Code &&
                (after == snapshot.Secondary || script == 0 && after == 6 && snapshot.Secondary == 4 && snapshot.DeagleExpired()));
            beforeEquip = null;
        }

        private void Update(byte operation, uint x = 0, uint y = 0)
        {
            snapshot = new CommerceSnapshot(peer.Exchange(operation, x, y), operation, snapshot == null ? 0 : snapshot.Owner);
            paintCode = snapshot.Code;
            lastGesture = null;
        }

        private void Drive(Process child, Func<byte[], byte[], byte[]> render)
        {
            StreamReader output = child.StandardOutput;
            Stream pipe = child.StandardInput.BaseStream;
            int length = 0;
            for (string line; (line = output.ReadLine()) != null; )
            {
                length += line.Length + 1;
                Require(line.Length <= 8192 && length <= 108 * 1024 * 1024 && step < Start.Length + End.Length);
                int start = Array.IndexOf(Start, line), end = Array.IndexOf(End, line);
                if (start >= 0)
                {
                    Require(step++ == start);
                    if (step == Start.Length)
                    {
                        Update(page);
                        initialCoins = snapshot.Coins;
                        Write(pipe, snapshot.Packet);
                    }
                }
                else if (end >= 0)
                {
                    Require(closing && rows == 0 && targetItem == 0 && beforeEquip == null && step++ == Start.Length + end);
                    if (end == 0) child.StandardInput.Close();
                }
                else if (line.StartsWith("Menu row ", StringComparison.Ordinal)) Row(line);
                else if (line.StartsWith("Commerce: equip-target ", StringComparison.Ordinal)) EquipTarget(line);
                else if (line.StartsWith("Commerce: page=", StringComparison.Ordinal)) Page(line, pipe, render);
                else if (line.StartsWith("GameUI: stock equip ", StringComparison.Ordinal)) VerifyEquipPaint(line);
                else if (line.StartsWith("Commerce: ", StringComparison.Ordinal))
                {
                    Require(!closing && rows == 0 && targetItem == 0 && beforeEquip == null && step == Start.Length && snapshot != null);
                    if (line.StartsWith("Commerce: buy ", StringComparison.Ordinal)) Purchase(line, pipe);
                    else if (line.StartsWith("Commerce: draw ", StringComparison.Ordinal)) Draw(line, pipe);
                    else if (line.StartsWith("Commerce: equip ", StringComparison.Ordinal)) Equip(line, pipe);
                    else Require(false);
                }
                else Require(!line.StartsWith("Sandbox:", StringComparison.Ordinal) && !line.StartsWith("Host error", StringComparison.Ordinal) &&
                    !line.StartsWith("UI: unsupported", StringComparison.Ordinal) && !line.StartsWith("UI: unexpected", StringComparison.Ordinal) &&
                    !line.StartsWith("Room row ", StringComparison.Ordinal) && !line.StartsWith("Channel row ", StringComparison.Ordinal) &&
                    !line.StartsWith("Member row ", StringComparison.Ordinal));
            }
            if (step != Start.Length + End.Length) throw new EndOfStreamException();
        }

        internal void Run(ProcessStartInfo startInfo, Func<byte[], byte[], byte[]> render)
        {
            using (var child = Process.Start(startInfo))
            {
                var errors = child.StandardError.ReadToEndAsync();
                bool incomplete = false;
                try { Drive(child, render); }
                catch (EndOfStreamException) { incomplete = true; }
                finally
                {
                    try { child.StandardInput.Close(); } catch (IOException) { }
                    char[] remaining = new char[8192];
                    while (child.StandardOutput.Read(remaining, 0, remaining.Length) != 0) { }
                    // Supervisor exit releases the AppContainer profile and runtime read grant.
                    child.WaitForExit();
                }
                TimedOut = incomplete && script == 0 && child.ExitCode == 124;
                Require(TimedOut || !incomplete && child.ExitCode == 0 && errors.GetAwaiter().GetResult().Length == 0);
            }
        }

        internal void VerifyCheck(Action<string> log)
        {
            Require(buys == (script == 2 && initialCoins >= 50 ? 1 : 0) && draws == (script == 6 ? 1 : 0) &&
                equips == (script == 3 || script == 4 ? 1 : 0));
            log(String.Format(CultureInfo.InvariantCulture,
                "Store native: seat={0} op={1} states={2} buys={3} draws={4} equips={5} code={6}",
                peer.Seat, script, String.Join(",", states), buys, draws, equips, paintCode));
        }
    }
}
