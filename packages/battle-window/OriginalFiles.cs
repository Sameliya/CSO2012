using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;
using Microsoft.Win32.SafeHandles;

namespace Reunion.Battle
{
    internal static class OriginalFiles
    {
        private const string Prefix = "cso2012/Counter-Strike Online/";
        private const string Host = "cso2012-ds.exe";
        private const string Missing = "缺少原版游戏文件，请选择完整的 cso2012.zip 原包。";

        private sealed class Entry
        {
            public long size { get; set; }
            public string sha256 { get; set; }
        }

        private static Dictionary<string, Entry> Manifest()
        {
            var files = new Dictionary<string, Entry>(StringComparer.Ordinal);
            using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("client.json"))
            {
                if (stream == null) throw new InvalidDataException("安装包缺少原版文件清单。");
                using (var reader = new StreamReader(stream, Encoding.UTF8))
                {
                    var entries = new JavaScriptSerializer().Deserialize<Dictionary<string, Entry>>(reader.ReadToEnd());
                    foreach (var pair in entries)
                    {
                        string name = pair.Key;
                        if (!name.StartsWith("Bin/", StringComparison.Ordinal) &&
                            !name.StartsWith("Data/", StringComparison.Ordinal)) continue;
                        int slash = name.LastIndexOf('/');
                        string folder = name.Substring(0, slash), leaf = name.Substring(slash + 1);
                        if ((folder != "Bin" && folder != "Bin/HShield" && folder != "Data") ||
                            leaf.Length == 0 || leaf.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
                            leaf.TrimEnd(' ', '.') != leaf || pair.Value == null || pair.Value.size < 0 ||
                            pair.Value.sha256 == null || pair.Value.sha256.Length != 64)
                            throw new InvalidDataException("安装包中的原版文件清单无效。");
                        files.Add(name, pair.Value);
                    }
                }
            }
            if (files.Count != 78) throw new InvalidDataException("安装包中的原版文件清单不完整。");
            return files;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct FileInfoByHandle
        {
            public FileAttributes Attributes;
            public uint CreatedLow, CreatedHigh, AccessLow, AccessHigh, WrittenLow, WrittenHigh;
            public uint Volume, SizeHigh, SizeLow, Links, IndexHigh, IndexLow;
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern SafeFileHandle CreateFile(string path, uint access, FileShare share,
            IntPtr security, FileMode mode, uint flags, IntPtr template);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GetFileInformationByHandle(SafeFileHandle file, out FileInfoByHandle info);

        private static void CheckHandle(SafeFileHandle file, string path, bool directory)
        {
            FileInfoByHandle info;
            if (!GetFileInformationByHandle(file, out info) ||
                (info.Attributes & FileAttributes.ReparsePoint) != 0 ||
                ((info.Attributes & FileAttributes.Directory) != 0) != directory ||
                (!directory && info.Links != 1))
                throw new InvalidDataException("文件类型异常，或检测到重定向、硬链接：" + path);
        }

        // Open the entry itself, then inspect the same handle used for reading.
        // Keep each parent open without delete sharing while preparing its children.
        internal sealed class Paths : IDisposable
        {
            private readonly List<IDisposable> held = new List<IDisposable>();
            private const uint OpenReparsePoint = 0x00200000, BackupSemantics = 0x02000000;
            internal string HostDirectory { get; set; }

            private SafeFileHandle Open(string path, bool directory, bool exclusive = false)
            {
                uint access = directory ? 0x80u : exclusive ? 0xc0000000u : 0x80000000u;
                var share = directory ? FileShare.ReadWrite : exclusive ? FileShare.None : FileShare.Read;
                var mode = exclusive ? FileMode.OpenOrCreate : FileMode.Open;
                var handle = CreateFile(path, access, share, IntPtr.Zero, mode,
                    OpenReparsePoint | BackupSemantics, IntPtr.Zero);
                if (handle.IsInvalid)
                {
                    int error = Marshal.GetLastWin32Error();
                    handle.Dispose();
                    if (exclusive && (error == 32 || error == 33))
                        throw new InvalidDataException("此文件夹已有加入器在运行，请关闭另一个实例后重试。");
                    if (error == 5 || error == 19)
                        throw new UnauthorizedAccessException();
                    if (error == 2 || error == 3) throw new FileNotFoundException(Missing, path);
                    throw new IOException("无法读取文件或目录：" + path + "（系统错误 " + error + "）");
                }
                held.Add(handle);
                CheckHandle(handle, path, directory);
                return handle;
            }

            internal void Lock(string path) { Open(path, false, true); }

            internal string DirectoryPath(string path, bool create)
            {
                if (create) Directory.CreateDirectory(path);
                Open(path, true);
                return path;
            }

            internal string Absolute(string path, bool directory)
            {
                if (String.IsNullOrWhiteSpace(path)) throw new InvalidDataException("请选择完整的本机文件路径。");
                path = path.Replace('/', '\\');
                if (path.Length < 3 || path[1] != ':' || path[2] != '\\' || path.IndexOf(':', 2) >= 0)
                    throw new InvalidDataException("请选择带有盘符的本机完整路径。");
                string full = Path.GetFullPath(path);
                if (!String.Equals(path.TrimEnd('\\'), full.TrimEnd('\\'), StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("路径中包含重定向或无效的目录名。");
                var chain = new Stack<string>();
                var parent = new DirectoryInfo(directory ? full : Path.GetDirectoryName(full));
                for (; parent != null; parent = parent.Parent) chain.Push(parent.FullName);
                foreach (string folder in chain) DirectoryPath(folder, false);
                return full;
            }

            internal FileStream Read(string path)
            {
                var stream = new FileStream(Open(path, false), FileAccess.Read, 65536, false);
                held.Add(stream);
                return stream;
            }

            public void Dispose()
            {
                for (int i = held.Count - 1; i >= 0; --i) held[i].Dispose();
            }
        }

        private static void Verify(Stream input, FileStream output, string name, Entry expected, byte[] buffer,
                                   CancellationToken cancel)
        {
            long remaining = expected.size;
            using (var hash = SHA256.Create())
            {
                for (;;)
                {
                    cancel.ThrowIfCancellationRequested();
                    int n = input.Read(buffer, 0, buffer.Length);
                    if (n == 0) break;
                    remaining -= n;
                    if (remaining < 0) throw new InvalidDataException("原版文件长度不符：" + name);
                    hash.TransformBlock(buffer, 0, n, buffer, 0);
                    if (output != null) output.Write(buffer, 0, n);
                }
                hash.TransformFinalBlock(buffer, 0, 0);
                if (remaining != 0 || !String.Equals(BitConverter.ToString(hash.Hash).Replace("-", ""),
                    expected.sha256, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("原版文件校验失败：" + name + "。请检查原包或使用干净的安装目录。");
            }
        }

        private static void Inspect(Paths paths, string folder, string prefix,
            Dictionary<string, Entry> files, HashSet<string> existing, byte[] buffer, CancellationToken cancel)
        {
            foreach (string path in Directory.EnumerateFileSystemEntries(folder))
            {
                cancel.ThrowIfCancellationRequested();
                string name = prefix + Path.GetFileName(path);
                if (name == "Bin" || name == "Data" || name == "Bin/HShield")
                {
                    paths.DirectoryPath(path, false);
                    Inspect(paths, path, name + "/", files, existing, buffer, cancel);
                    continue;
                }
                // The portable launcher verifies its own host independently.
                if (name == Host) { paths.Read(path); continue; }
                Entry expected;
                if (!files.TryGetValue(name, out expected) || !existing.Add(name))
                    throw new InvalidDataException("运行目录中存在清单以外的文件或目录：" + name);
                var stream = paths.Read(path);
                if (stream.Length != expected.size) throw new InvalidDataException("原版文件长度不符：" + name);
                Verify(stream, null, name, expected, buffer, cancel);
            }
        }

        private static ZipArchive OpenArchive(Stream input)
        {
            try { return new ZipArchive(input, ZipArchiveMode.Read, true); }
            catch (InvalidDataException error)
            {
                throw new InvalidDataException("无法打开所选压缩包，请选择完整的 cso2012.zip 原包。", error);
            }
        }

        private static void Stage(Paths paths, string host, string runtime, string archive,
            Dictionary<string, Entry> files, HashSet<string> existing, byte[] buffer, CancellationToken cancel)
        {
            var pending = new Queue<KeyValuePair<string, string>>();
            try
            {
                using (var zip = OpenArchive(paths.Read(archive)))
                {
                    var selected = new Dictionary<string, ZipArchiveEntry>(StringComparer.Ordinal);
                    foreach (var source in zip.Entries)
                    {
                        cancel.ThrowIfCancellationRequested();
                        if (!source.FullName.StartsWith(Prefix, StringComparison.Ordinal)) continue;
                        string name = source.FullName.Substring(Prefix.Length);
                        Entry expected;
                        if (!files.TryGetValue(name, out expected)) continue;
                        if (selected.ContainsKey(name) || source.Length != expected.size)
                            throw new InvalidDataException("原包中的文件重复或长度不符：" + name);
                        selected.Add(name, source);
                    }
                    if (selected.Count != files.Count) throw new InvalidDataException("所选原包缺少 2012 版所需的文件。");
                    foreach (var pair in files)
                    {
                        cancel.ThrowIfCancellationRequested();
                        if (existing.Contains(pair.Key)) continue;
                        string temp = Path.Combine(host, ".original-" + Guid.NewGuid().ToString("N") + ".tmp");
                        using (var input = selected[pair.Key].Open())
                        using (var output = new FileStream(temp, FileMode.CreateNew, FileAccess.Write,
                                                           FileShare.None, 65536, FileOptions.SequentialScan))
                        {
                            pending.Enqueue(new KeyValuePair<string, string>(temp, pair.Key));
                            Verify(input, output, pair.Key, pair.Value, buffer, cancel);
                            output.Flush(true);
                            CheckHandle(output.SafeFileHandle, temp, false);
                        }
                    }
                }
                // Destination names come exclusively from the embedded manifest.
                // No output is installed until every missing entry passed SHA-256.
                cancel.ThrowIfCancellationRequested();
                foreach (string sub in new[] { "Bin", @"Bin\HShield", "Data" })
                    paths.DirectoryPath(Path.Combine(runtime, sub), true);
                while (pending.Count != 0)
                {
                    var pair = pending.Peek();
                    string target = Path.Combine(runtime, pair.Value.Replace('/', '\\'));
                    File.Move(pair.Key, target);
                    pending.Dequeue();
                }
                // Re-open and verify the installed tree, including unexpected
                // additions that appeared during a long first extraction.
                existing.Clear();
                Inspect(paths, runtime, "", files, existing, buffer, CancellationToken.None);
                if (existing.Count != files.Count) throw new InvalidDataException(Missing);
            }
            finally
            {
                foreach (var pair in pending) File.Delete(pair.Key);
            }
        }

        internal static void Prepare(string root, string archive, CancellationToken cancel = default(CancellationToken))
        {
            using (Open(root, archive, cancel)) { }
        }

        // A verified play session keeps the original files and their directory
        // chain open until the supervisor exits.
        internal static Paths Open(string root, string archive, CancellationToken cancel)
        {
            var paths = new Paths();
            bool ready = false;
            try
            {
                cancel.ThrowIfCancellationRequested();
                // The original module opens its data through Win32 ANSI paths.
                string basePath = root.TrimEnd('\\');
                var ansi = Encoding.Default;
                if (ansi.GetByteCount(basePath) > 150 || ansi.GetString(ansi.GetBytes(basePath)) != basePath)
                    throw new InvalidDataException("请将加入器解压到较短的本机路径，例如 C:\\CSO2012。");
                var files = Manifest();
                var existing = new HashSet<string>(StringComparer.Ordinal);
                var buffer = new byte[1024 * 1024];
                bool install = !String.IsNullOrEmpty(archive);
                root = paths.Absolute(root, true);
                if (install) archive = paths.Absolute(archive, false);
                string local = paths.DirectoryPath(Path.Combine(root, ".local"), install);
                string host = paths.DirectoryPath(Path.Combine(local, "host"), install);
                paths.Lock(Path.Combine(host, "join.lock"));
                string runtime = paths.DirectoryPath(Path.Combine(host, "runtime"), install);
                Inspect(paths, runtime, "", files, existing, buffer, cancel);
                if (install) Stage(paths, host, runtime, archive, files, existing, buffer, cancel);
                else if (existing.Count != files.Count) throw new InvalidDataException(Missing);
                paths.HostDirectory = host;
                ready = true;
                return paths;
            }
            catch (FileNotFoundException error) { throw new InvalidDataException(Missing, error); }
            catch (PathTooLongException error) { throw new InvalidDataException("路径过长，请使用较短的本机路径。", error); }
            catch (UnauthorizedAccessException error) { throw new IOException("没有访问权限，请使用可写的本机安装目录。", error); }
            catch (IOException error) { throw new IOException("无法准备原版文件，请检查原包、安装路径和磁盘空间。" + error.Message, error); }
            finally { if (!ready) paths.Dispose(); }
        }
    }
}
