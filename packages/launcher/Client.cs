using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Web.Script.Serialization;

namespace Reunion
{
    internal sealed class Settings
    {
        internal Uri Api = new Uri("http://127.0.0.1:8080/");
        internal IPAddress GameHost = IPAddress.Loopback;
        internal int? GamePort;

        internal static Settings Parse(string[] args)
        {
            var value = new Settings();
            for (int i = 0; i < args.Length; i += 2)
            {
                if (i + 1 == args.Length) throw new ArgumentException("启动参数缺少值。");
                string item = args[i + 1];
                switch (args[i])
                {
                    case "--api":
                        Uri uri;
                        if (!Uri.TryCreate(item, UriKind.Absolute, out uri)
                            || uri.UserInfo.Length != 0 || uri.PathAndQuery != "/" || uri.Fragment.Length != 0
                            || uri.Port <= 0 || (uri.Scheme != "https" && !(uri.Scheme == "http" && uri.Host == "127.0.0.1")))
                            throw new ArgumentException("注册服务地址应使用 HTTPS 或本机地址 http://127.0.0.1。");
                        value.Api = uri;
                        break;
                    case "--game-host":
                        IPAddress host;
                        if (!IPAddress.TryParse(item, out host) || host.AddressFamily != System.Net.Sockets.AddressFamily.InterNetwork
                            || host.ToString() != item)
                            throw new ArgumentException("游戏服务器地址应为 IPv4。");
                        value.GameHost = host;
                        break;
                    case "--lobby-port":
                        int port;
                        if (!int.TryParse(item, NumberStyles.None, CultureInfo.InvariantCulture, out port) || port < 1 || port > 65535)
                            throw new ArgumentException("大厅端口应为 1 到 65535 之间的整数。");
                        value.GamePort = port;
                        break;
                    default:
                        throw new ArgumentException("不支持此启动参数。");
                }
            }
            return value;
        }
    }

    internal sealed class Availability
    {
        internal bool Online;
        internal bool Registration;
        internal bool Game;
        internal bool LobbyOnline;
        internal int? LobbyPort;
        internal string GameStatus;
    }

    internal enum Registration { Success, Invalid, Duplicate, Busy, Unavailable, Offline, Unknown }

    internal sealed class Master : IDisposable
    {
        private readonly HttpClient http;
        internal Master(Uri api) : this(api, new HttpClientHandler {
            AllowAutoRedirect = false, UseCookies = false, UseProxy = !api.IsLoopback
        }) { }

        internal Master(Uri api, HttpMessageHandler handler)
        {
            http = new HttpClient(handler) {
                BaseAddress = api, Timeout = TimeSpan.FromSeconds(6), MaxResponseContentBufferSize = 16384
            };
        }

        internal static bool ValidUsername(string name)
        {
            return Regex.IsMatch(name, @"\A[A-Za-z0-9_]{4,16}\z");
        }

        internal static bool ValidPassword(string password)
        {
            return Regex.IsMatch(password, @"\A[!-~]{8,32}\z");
        }

        private static Dictionary<string, object> ReadJson(string json)
        {
            try
            {
                var parser = new JavaScriptSerializer { RecursionLimit = 6, MaxJsonLength = 16384 };
                return parser.Deserialize<Dictionary<string, object>>(json) ?? new Dictionary<string, object>();
            }
            catch (ArgumentException) { }
            catch (InvalidOperationException) { }
            return new Dictionary<string, object>();
        }

        private static bool IsTrue(Dictionary<string, object> data, string key)
        {
            object value;
            return data.TryGetValue(key, out value) && true.Equals(value);
        }

        internal async Task<Availability> Status()
        {
            try
            {
                using (var response = await http.GetAsync("api/status").ConfigureAwait(false))
                {
                    if (response.StatusCode != HttpStatusCode.OK) return new Availability();
                    var data = ReadJson(await response.Content.ReadAsStringAsync().ConfigureAwait(false));
                    object registration, ready, port;
                    if (!data.TryGetValue("registration", out registration) || !(registration is bool)
                        || !data.TryGetValue("gameReady", out ready) || !(ready is bool))
                        return new Availability();
                    if (data.TryGetValue("lobbyPort", out port) && port != null &&
                        (!(port is int) || (int)port < 1 || (int)port > 65535))
                        return new Availability();
                    if (data.ContainsKey("client")) return new Availability();
                    object description;
                    data.TryGetValue("gameStatus", out description);
                    string message = description as string;
                    return new Availability {
                        Online = true, Registration = (bool)registration, Game = (bool)ready, LobbyPort = (int?)port,
                        LobbyOnline = port != null && http.BaseAddress.IsLoopback && IsTrue(data, "lobbyReady"),
                        GameStatus = !string.IsNullOrWhiteSpace(message) && message.Length <= 30 && !Regex.IsMatch(message, @"[\p{C}]") ? message : null
                    };
                }
            }
            catch (HttpRequestException) { }
            catch (TaskCanceledException) { }
            catch (InvalidOperationException) { }
            return new Availability();
        }

        internal async Task<Registration> Register(string username, string password)
        {
            if (!ValidUsername(username) || !ValidPassword(password)) return Registration.Invalid;
            try
            {
                string json = new JavaScriptSerializer().Serialize(new { username, password });
                using (var body = new StringContent(json, Encoding.UTF8, "application/json"))
                using (var response = await http.PostAsync("api/auth/register", body).ConfigureAwait(false))
                {
                    switch ((int)response.StatusCode)
                    {
                        case 201:
                            var data = ReadJson(await response.Content.ReadAsStringAsync().ConfigureAwait(false));
                            object name;
                            if (IsTrue(data, "ok") && data.TryGetValue("username", out name) && username.Equals(name))
                                return Registration.Success;
                            return Registration.Unknown;
                        case 400: return Registration.Invalid;
                        case 409: return Registration.Duplicate;
                        case 429: return Registration.Busy;
                        default: return (int)response.StatusCode >= 500 ? Registration.Unavailable : Registration.Unknown;
                    }
                }
            }
            catch (HttpRequestException) { return Registration.Offline; }
            catch (TaskCanceledException) { return Registration.Offline; }
            catch (InvalidOperationException) { return Registration.Unknown; }
        }

        public void Dispose() { http.Dispose(); }
    }

    internal sealed class ClientFiles
    {
        public sealed class Entry
        {
            public long size { get; set; }
            public string sha256 { get; set; }
        }

        internal readonly string Root;
        private readonly Settings settings;
        internal ClientFiles(Settings config, string root)
        {
            Root = Path.GetFullPath(root);
            settings = config;
        }

        internal static string DefaultRoot
        {
            get { return Path.GetFullPath(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "..", "client", "Counter-Strike Online")); }
        }

        internal string Check()
        {
            try
            {
                using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("client.json"))
                using (var reader = new StreamReader(stream))
                using (var sha = SHA256.Create())
                {
                    var manifest = new JavaScriptSerializer().Deserialize<Dictionary<string, Entry>>(reader.ReadToEnd());
                    foreach (var item in manifest)
                    {
                        string ext = Path.GetExtension(item.Key).ToLowerInvariant();
                        if (ext != ".exe" && ext != ".asi" && ext != ".dll" && ext != ".nar") continue;
                        string path = Path.Combine(Root, item.Key);
                        var file = new FileInfo(path);
                        if (!file.Exists) return "缺少客户端文件 " + file.Name + "。\r\n请先运行 scripts\\client-prepare.ps1 准备客户端。";
                        if (file.Length != item.Value.size) return "客户端文件版本不匹配，请检查 " + file.Name + "。";
                        // Large archives are hashed during preparation. Recheck the native modules at launch.
                        if (ext == ".nar") continue;
                        using (var contents = file.OpenRead())
                        {
                            string hash = BitConverter.ToString(sha.ComputeHash(contents)).Replace("-", "");
                            if (!hash.Equals(item.Value.sha256, StringComparison.OrdinalIgnoreCase))
                                return "客户端文件校验失败，请检查 " + file.Name + "。";
                        }
                    }
                    return null;
                }
            }
            catch (IOException) { return "客户端文件正在使用或无法读取，请稍后重试。"; }
            catch (UnauthorizedAccessException) { return "当前用户无权读取客户端目录。"; }
        }

        internal ProcessStartInfo Command(Availability status)
        {
            string bin = Path.Combine(Root, "Bin");
            var start = new ProcessStartInfo {
                FileName = Path.Combine(bin, "cstrike-online.exe"), WorkingDirectory = bin,
                Arguments = string.Format(CultureInfo.InvariantCulture, "-ip {0} -lobbyport {1}",
                    settings.GameHost, settings.GamePort ?? status.LobbyPort ?? 19001),
                UseShellExecute = false
            };
            foreach (var key in new [] { "CSO_PG_PORT", "CSO_PG_OWNER", "CSO_PG_PASSWORD", "CSO_CHECK_PASSWORD", "PGPASSWORD", "DATABASE_URL" })
                start.EnvironmentVariables.Remove(key);
            return start;
        }
    }
}
