using System;
using System.IO;
using System.Reflection;
using System.Security.Cryptography;
using System.Threading;

namespace Reunion.Battle
{
    public static class PortableRuntime
    {
        public static IDisposable Open(string root, string archive)
        {
            bool prepare = !String.IsNullOrEmpty(archive);
            var paths = OriginalFiles.Open(root, archive, CancellationToken.None);
            try
            {
                string build = paths.DirectoryPath(Path.Combine(paths.HostDirectory, "build"), prepare);
                const string checker = "host-check.exe";
                foreach (string entry in Directory.EnumerateFileSystemEntries(build))
                    if (Path.GetFileName(entry) != checker)
                        throw new InvalidDataException("Unexpected entry in the native supervisor directory.");
                VerifyProgram(paths, build, checker, prepare);
                VerifyProgram(paths, Path.Combine(paths.HostDirectory, "runtime"), "cso2012-ds.exe", prepare);
                return paths;
            }
            catch
            {
                paths.Dispose();
                throw;
            }
        }

        private static void VerifyProgram(OriginalFiles.Paths paths, string directory, string name, bool prepare)
        {
            string path = Path.Combine(directory, name);
            using (var resource = Assembly.GetExecutingAssembly().GetManifestResourceStream(name))
            using (var hash = SHA256.Create())
            {
                if (resource == null) throw new InvalidDataException("The server package is incomplete.");
                if (prepare && !File.Exists(path))
                {
                    string incoming = Path.Combine(directory, ".pack-" + Guid.NewGuid().ToString("N") + ".tmp");
                    try
                    {
                        using (var output = new FileStream(incoming, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                        {
                            resource.CopyTo(output);
                            output.Flush(true);
                        }
                        File.Move(incoming, path);
                    }
                    finally { File.Delete(incoming); }
                    resource.Position = 0;
                }
                var installed = paths.Read(path);
                if (resource.Length != installed.Length ||
                    Convert.ToBase64String(hash.ComputeHash(resource)) != Convert.ToBase64String(hash.ComputeHash(installed)))
                    throw new InvalidDataException("Native program verification failed: " + name);
            }
        }
    }
}
