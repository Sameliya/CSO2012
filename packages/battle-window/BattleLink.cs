using System;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Threading;

namespace Reunion.Battle
{
    // Schannel does all TLS operations. Manual validation avoids Windows
    // building a trust chain (including AIA/CRL downloads) for a private pin.
    internal sealed class BattleLink : IDisposable
    {
        const int MaxFrame = 49152;
        const string BadInvite = "邀请无效，请完整复制房主发给你的本场邀请。";
        const string Refused = "无法加入房间，请检查连接。邀请可能已过期或已被使用。";
        internal const string Lost = "与对局服务器的连接已断开。";
        internal const string TimedOut = "对局连接超时，请检查网络和房间状态。";
        const string TlsFailed = "无法建立 TLS 1.2 加密连接，请检查房间和系统设置。";
        const string BadPin = "服务器证书与邀请不符，已停止连接。请向房主核对本场邀请。";
        const int Incomplete = unchecked((int)0x80090318), Continue = 0x90312;
        const int Data = 1, Token = 2, Extra = 5, Trailer = 6, Header = 7;

        [StructLayout(LayoutKind.Sequential)]
        struct Handle { public IntPtr Low, High; }
        [StructLayout(LayoutKind.Sequential)]
        struct Credentials
        {
            public int Version, Count;
            public IntPtr Certificates, Roots;
            public int MapperCount;
            public IntPtr Mappers;
            public int AlgorithmCount;
            public IntPtr Algorithms;
            public int Protocols, Minimum, Maximum, Lifetime, Flags, Format;
        }
        [StructLayout(LayoutKind.Sequential)]
        struct Sizes { public int Head, Tail, Message, Count, Block; }
        [StructLayout(LayoutKind.Sequential)]
        struct Part { public int Size, Type; public IntPtr Address; }
        [StructLayout(LayoutKind.Sequential)]
        struct Descriptor { public int Version, Count; public IntPtr Parts; }

        [DllImport("secur32.dll", CharSet = CharSet.Unicode)]
        static extern int AcquireCredentialsHandle(string principal, string package, int use, IntPtr logon,
            ref Credentials settings, IntPtr key, IntPtr state, out Handle handle, out long expiry);
        [DllImport("secur32.dll", EntryPoint = "InitializeSecurityContextW", CharSet = CharSet.Unicode)]
        static extern int Start(ref Handle credential, IntPtr previous, string target, int flags, int reserved,
            int format, IntPtr input, int reserved2, out Handle context, ref Descriptor output, out int attributes, out long expiry);
        [DllImport("secur32.dll", EntryPoint = "InitializeSecurityContextW", CharSet = CharSet.Unicode)]
        static extern int Next(ref Handle credential, ref Handle previous, string target, int flags, int reserved,
            int format, ref Descriptor input, int reserved2, ref Handle context, ref Descriptor output, out int attributes, out long expiry);
        [DllImport("secur32.dll", EntryPoint = "QueryContextAttributesW")]
        static extern int Certificate(ref Handle context, int type, out IntPtr certificate);
        [DllImport("secur32.dll", EntryPoint = "QueryContextAttributesW")]
        static extern int StreamSizes(ref Handle context, int type, out Sizes sizes);
        [DllImport("secur32.dll")]
        static extern int EncryptMessage(ref Handle context, int quality, ref Descriptor data, int sequence);
        [DllImport("secur32.dll")]
        static extern int DecryptMessage(ref Handle context, ref Descriptor data, int sequence, out int quality);
        [DllImport("secur32.dll")] static extern int DeleteSecurityContext(ref Handle context);
        [DllImport("secur32.dll")] static extern int FreeCredentialsHandle(ref Handle credential);
        [DllImport("crypt32.dll")] static extern bool CertFreeCertificateContext(IntPtr certificate);

        // Pin only during a synchronous SSPI call. No unsafe compiler option.
        sealed class Buffers : IDisposable
        {
            readonly GCHandle bytes, entries;
            public readonly Part[] Parts;
            public Descriptor Info;
            public Buffers(byte[] storage, int count, int type, int size)
            {
                Parts = new Part[count];
                bytes = GCHandle.Alloc(storage, GCHandleType.Pinned);
                entries = GCHandle.Alloc(Parts, GCHandleType.Pinned);
                Info = new Descriptor { Count = count, Parts = entries.AddrOfPinnedObject() };
                Set(0, type, 0, size);
            }
            public void Set(int index, int type, int offset, int size)
            {
                Parts[index] = new Part { Type = type, Size = size, Address = IntPtr.Add(bytes.AddrOfPinnedObject(), offset) };
            }
            public void Dispose() { entries.Free(); bytes.Free(); }
        }

        readonly Socket socket = new Socket(AddressFamily.InterNetwork, SocketType.Stream, ProtocolType.Tcp);
        readonly object tls = new object(), input = new object(), output = new object();
        readonly byte[] wire = new byte[65536], plain = new byte[65536];
        int buffered, cursor, available, disposed;
        Handle credential, context;
        bool acquired, established;
        Sizes sizes;
        internal int Seat { get; private set; }
        internal bool IsAccount { get; private set; }
        private BattleLink() { socket.NoDelay = true; }

        static long Deadline(int ms) { return Stopwatch.GetTimestamp() + (long)ms * Stopwatch.Frequency / 1000; }
        static int Left(long until)
        {
            long ticks = until - Stopwatch.GetTimestamp();
            if (ticks <= 0) throw new IOException(TimedOut);
            return (int)Math.Max(1, ticks * 1000 / Stopwatch.Frequency);
        }

        private static byte[] Decode(string invitation, bool loopbackOnly, out bool account)
        {
            account = invitation != null && invitation.StartsWith("CSA1-", StringComparison.Ordinal);
            string prefix = account ? "CSA1-" : "CSO1-";
            if (invitation == null || invitation.Length != 100 || !invitation.StartsWith(prefix, StringComparison.Ordinal))
                throw new IOException(BadInvite);
            byte[] raw;
            try { raw = Convert.FromBase64String(invitation.Substring(5).Replace('-', '+').Replace('_', '/') + "="); }
            catch (FormatException) { throw new IOException(BadInvite); }
            try
            {
                if (raw.Length != 71 || prefix + Convert.ToBase64String(raw).TrimEnd('=').Replace('+', '-').Replace('/', '_') != invitation)
                    throw new IOException(BadInvite);
                int port = raw[4] * 256 + raw[5], a = raw[0], b = raw[1];
                if (port == 0 || raw[3] == 0 || raw[3] == 255 || (raw[6] != 1 && raw[6] != 2) ||
                    !(a == 127 || a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168)))
                    throw new IOException(BadInvite);
                if (loopbackOnly && (a != 127 || b != 0 || raw[2] != 0 || raw[3] != 1))
                    throw new IOException(BadInvite);
                return raw;
            }
            catch
            {
                Array.Clear(raw, 0, raw.Length);
                throw;
            }
        }

        internal static bool ValidateInvitation(string invitation, bool loopbackOnly = false)
        {
            bool account;
            byte[] raw = Decode(invitation, loopbackOnly, out account);
            Array.Clear(raw, 0, raw.Length);
            return account;
        }

        internal static BattleLink Join(string invitation, CancellationToken cancel, bool loopbackOnly)
        {
            bool account;
            byte[] raw = Decode(invitation, loopbackOnly, out account);
            BattleLink link = null;
            try
            {
                cancel.ThrowIfCancellationRequested();
                int port = raw[4] * 256 + raw[5];
                var address = new IPAddress(new byte[] { raw[0], raw[1], raw[2], raw[3] });
                long until = Deadline(12000);
                link = new BattleLink { Seat = raw[6], IsAccount = account };
                using (cancel.Register(link.InterruptSocket))
                {
                    IAsyncResult connecting = link.socket.BeginConnect(address, port, null, null);
                    using (WaitHandle wait = connecting.AsyncWaitHandle)
                    {
                        if (!wait.WaitOne(Left(until))) throw new IOException(TimedOut);
                        link.socket.EndConnect(connecting);
                    }
                    link.Handshake(address.ToString(), raw, until);
                    byte[] proof = new byte[33];
                    proof[0] = (byte)(raw[6] | (account ? 0x80 : 0));
                    byte marker = proof[0];
                    Buffer.BlockCopy(raw, 39, proof, 1, 32);
                    try { link.WriteFrame(proof, until); }
                    finally { Array.Clear(proof, 0, proof.Length); }
                    byte[] ack = link.ReadFrame(until);
                    if (ack.Length != 1 || ack[0] != marker) throw new IOException(Refused);
                }
                cancel.ThrowIfCancellationRequested();
                return link;
            }
            catch (Exception e)
            {
                if (link != null) link.Dispose();
                cancel.ThrowIfCancellationRequested();
                if (e is IOException && e.Message != Lost) throw;
                var socketError = e as SocketException;
                throw new IOException(socketError != null && socketError.SocketErrorCode == SocketError.TimedOut ? TimedOut : Refused);
            }
            finally { Array.Clear(raw, 0, raw.Length); }
        }

        // Cancellation can interrupt a socket call while Schannel is in use.
        // Its handles are released by the operation that owns the connection.
        private void InterruptSocket() { socket.Close(); }

        void Receive(long until)
        {
            if (buffered == wire.Length) throw new IOException(TlsFailed);
            socket.ReceiveTimeout = Left(until);
            int n = socket.Receive(wire, buffered, wire.Length - buffered, SocketFlags.None);
            if (n == 0) throw new IOException(Lost);
            buffered += n;
        }

        void Write(byte[] bytes, int length, long until)
        {
            for (int at = 0; at < length;)
            {
                socket.SendTimeout = Left(until);
                int n = socket.Send(bytes, at, length - at, SocketFlags.None);
                if (n <= 0) throw new IOException(Lost);
                at += n;
            }
        }

        void Retain(Part[] parts)
        {
            int extra = 0;
            foreach (Part p in parts) if (p.Type == Extra) extra = p.Size;
            if (extra < 0 || extra > buffered) throw new IOException(TlsFailed);
            if (extra > 0) Buffer.BlockCopy(wire, buffered - extra, wire, 0, extra);
            buffered = extra;
        }

        void Handshake(string target, byte[] invitation, long until)
        {
            // TLS 1.2 client, strong crypto, manual validation, no automatic
            // client certificate, no reconnect cache. Never build an X509Chain.
            var settings = new Credentials { Version = 4, Protocols = 0x800, Flags = 0x400000 | 8 | 16 | 128 };
            const int flags = 0x80000 | 0x8000 | 0x80 | 0x10 | 8 | 4;
            int attributes, status;
            long expiry;
            if (AcquireCredentialsHandle(null, "Microsoft Unified Security Protocol Provider", 2, IntPtr.Zero,
                ref settings, IntPtr.Zero, IntPtr.Zero, out credential, out expiry) != 0) throw new IOException(TlsFailed);
            acquired = true;
            do
            {
                if (established && buffered == 0) Receive(until);
                using (var incoming = new Buffers(wire, 2, Token, buffered))
                using (var outgoing = new Buffers(plain, 1, Token, plain.Length))
                {
                    if (!established)
                    {
                        status = Start(ref credential, IntPtr.Zero, target, flags, 0, 16, IntPtr.Zero, 0,
                            out context, ref outgoing.Info, out attributes, out expiry);
                        established = status == Continue || status == 0;
                    }
                    else
                    {
                        status = Next(ref credential, ref context, target, flags, 0, 16, ref incoming.Info, 0,
                            ref context, ref outgoing.Info, out attributes, out expiry);
                        if (status == Incomplete) { Receive(until); continue; }
                        Retain(incoming.Parts);
                    }
                    if (status != 0 && status != Continue) throw new IOException(TlsFailed);
                    if (outgoing.Parts[0].Size < 0 || outgoing.Parts[0].Size > plain.Length) throw new IOException(TlsFailed);
                    Write(plain, outgoing.Parts[0].Size, until);
                }
            } while (status != 0);
            IntPtr peer;
            if ((attributes & 0x10) == 0 || Certificate(ref context, 0x53, out peer) != 0 || peer == IntPtr.Zero)
                throw new IOException(TlsFailed);
            try
            {
                using (var leaf = new X509Certificate(peer))
                using (var hash = SHA256.Create())
                {
                    byte[] actual = hash.ComputeHash(leaf.GetRawCertData());
                    int diff = 0;
                    for (int i = 0; i < 32; i++) diff |= actual[i] ^ invitation[7 + i];
                    if (diff != 0) throw new IOException(BadPin);
                }
            }
            finally { CertFreeCertificateContext(peer); }
            if (StreamSizes(ref context, 4, out sizes) != 0 || sizes.Message <= 0 ||
                sizes.Message > 16384 || sizes.Head < 0 || sizes.Tail < 0 || sizes.Head + sizes.Tail > 4096)
                throw new IOException(TlsFailed);
        }

        byte[] Take(int count, long until)
        {
            byte[] result = new byte[count];
            for (int at = 0; at < count;)
            {
                if (available > 0)
                {
                    int n = Math.Min(count - at, available);
                    Buffer.BlockCopy(plain, cursor, result, at, n);
                    at += n; cursor += n; available -= n;
                    continue;
                }
                if (buffered == 0) Receive(until);
                using (var block = new Buffers(wire, 4, Data, buffered))
                {
                    int status, quality;
                    lock (tls)
                    {
                        if (disposed != 0) throw new IOException(Lost);
                        status = DecryptMessage(ref context, ref block.Info, 0, out quality);
                    }
                    if (status == Incomplete) { Receive(until); continue; }
                    if (status != 0) throw new IOException(Lost);
                    foreach (Part part in block.Parts) if (part.Type == Data && part.Size > 0)
                    {
                        Marshal.Copy(part.Address, plain, 0, part.Size);
                        cursor = 0; available = part.Size;
                    }
                    Retain(block.Parts);
                }
            }
            return result;
        }

        byte[] ReadFrame(long until)
        {
            int count = BitConverter.ToInt32(Take(4, until), 0);
            if (count <= 0 || count > MaxFrame) throw new IOException("对局数据长度异常，已断开连接。");
            return Take(count, until);
        }

        void WriteFrame(byte[] data, long until)
        {
            if (data == null || data.Length == 0 || data.Length > MaxFrame)
                throw new IOException("待发送的对局数据长度异常，已断开连接。");
            byte[] frame = new byte[data.Length + 4];
            Buffer.BlockCopy(BitConverter.GetBytes(data.Length), 0, frame, 0, 4);
            Buffer.BlockCopy(data, 0, frame, 4, data.Length);
            try
            {
                for (int at = 0; at < frame.Length;)
                {
                    int n = Math.Min(frame.Length - at, sizes.Message);
                    byte[] record = new byte[sizes.Head + n + sizes.Tail];
                    try
                    {
                        Buffer.BlockCopy(frame, at, record, sizes.Head, n);
                        using (var block = new Buffers(record, 4, Header, sizes.Head))
                        {
                            block.Set(1, Data, sizes.Head, n);
                            block.Set(2, Trailer, sizes.Head + n, sizes.Tail);
                            lock (tls)
                            {
                                if (disposed != 0 || EncryptMessage(ref context, 0, ref block.Info, 0) != 0)
                                    throw new IOException(Lost);
                            }
                            if (block.Parts[0].Size != sizes.Head || block.Parts[1].Size != n ||
                                block.Parts[2].Size < 0 || block.Parts[2].Size > sizes.Tail) throw new IOException(TlsFailed);
                            Write(record, sizes.Head + n + block.Parts[2].Size, until);
                        }
                    }
                    finally { Array.Clear(record, 0, record.Length); }
                    at += n;
                }
            }
            finally { Array.Clear(frame, 0, frame.Length); }
        }

        internal byte[] Read(int timeoutMs)
        {
            lock (input)
            {
                try
                {
                    if (disposed != 0 || timeoutMs < 1) throw new IOException(Lost);
                    return ReadFrame(Deadline(timeoutMs));
                }
                catch (IOException) { Dispose(); throw; }
                catch (SocketException e) { Dispose(); throw new IOException(e.SocketErrorCode == SocketError.TimedOut ? TimedOut : Lost); }
                catch (Exception) { Dispose(); throw new IOException(Lost); }
            }
        }

        internal byte[] Read(int timeoutMs, CancellationToken cancel)
        {
            using (cancel.Register(InterruptSocket))
            {
                try
                {
                    cancel.ThrowIfCancellationRequested();
                    byte[] bytes = Read(timeoutMs);
                    cancel.ThrowIfCancellationRequested();
                    return bytes;
                }
                catch (IOException)
                {
                    cancel.ThrowIfCancellationRequested();
                    throw;
                }
            }
        }

        internal void Send(byte[] data)
        {
            lock (output)
            {
                try { WriteFrame(data, Deadline(8000)); }
                catch (IOException) { Dispose(); throw; }
                catch (SocketException e) { Dispose(); throw new IOException(e.SocketErrorCode == SocketError.TimedOut ? TimedOut : Lost); }
                catch (Exception) { Dispose(); throw new IOException(Lost); }
            }
        }

        // During preparation the peer speaks only in response to a request.
        // Observe closure while the player is choosing without reading another frame.
        internal bool PreparationOpen()
        {
            try
            {
                return disposed == 0 && buffered == 0 && available == 0 && !socket.Poll(0, SelectMode.SelectRead);
            }
            catch (SocketException) { return false; }
            catch (ObjectDisposedException) { return false; }
        }

        public void Dispose()
        {
            if (Interlocked.Exchange(ref disposed, 1) != 0) return;
            socket.Close();
            lock (tls)
            {
                if (established) DeleteSecurityContext(ref context);
                if (acquired) FreeCredentialsHandle(ref credential);
            }
        }
    }
}
