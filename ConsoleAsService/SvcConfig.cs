using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

namespace ConsoleAsService
{
    public class SvcConfig
    {
        public string Version { get; set; }
        public Dictionary<string, ServiceItem> Services { get; set; } = new Dictionary<string, ServiceItem>();
        public bool TryGetByConfigName(string configName, out ServiceItem service)
        {
            service = null;
            if (string.IsNullOrWhiteSpace(configName) || Services == null)
                return false;

            foreach (ServiceItem item in Services.Values)
            {
                if (item != null && string.Equals(item.ConfigName, configName, StringComparison.OrdinalIgnoreCase))
                {
                    service = item;
                    return true;
                }
            }

            return false;
        }

        public bool TryGetBtSystemName(string systemName, out ServiceItem service)
        {
            service = null;
            if (string.IsNullOrWhiteSpace(systemName) || Services == null)
                return false;

            foreach (ServiceItem item in Services.Values)
            {
                if (item != null && string.Equals(item.SystemName, systemName, StringComparison.OrdinalIgnoreCase))
                {
                    service = item;
                    return true;
                }
            }

            return false;
        }
    }

    public class NetHookOptions
    {
        public bool Enabled { get; set; } = false;
        public bool Log { get; set; } = true;
        public bool LogDebug { get; set; } = false;
        public bool LogFallback { get; set; } = true;
        public bool FallbackDirect { get; set; } = true;
        public string NoProxy { get; set; } = "192.168.0.0/24,10.0.0.0/24,10.0.0.1";
        public bool RemoteDns { get; set; } = false;
        public bool Udp { get; set; } = false;
        public string ProxyType { get; set; } = "socks5";   // socks5 | http | https
        public bool ProxyTls { get; set; } = false;
        public bool ProxyTlsInsecure { get; set; } = false;
        public bool BypassLocal { get; set; } = true;
        public string ProxyHost { get; set; } = "127.0.0.1";
        public int ProxyPort { get; set; } = 1080;
        public string ProxyUser { get; set; } = "";
        public string ProxyPass { get; set; } = "";
        public string Dll { get; set; } = "";               // необязательно: свой путь к NetHookXX.dll

        public static string Serialize(NetHookOptions o, string indent)
        {
            if (o == null) o = new NetHookOptions();
            StringBuilder sb = new StringBuilder();
            sb.AppendLine(indent + "NetHook:");
            sb.AppendLine(indent + "  Enabled: " + (o.Enabled ? "true" : "false"));
            sb.AppendLine(indent + "  Log: " + (o.Log ? "true" : "false"));
            sb.AppendLine(indent + "  LogDebug: " + (o.LogDebug ? "true" : "false"));
            sb.AppendLine(indent + "  LogFallback: " + (o.LogFallback ? "true" : "false"));
            sb.AppendLine(indent + "  RemoteDns: " + (o.RemoteDns ? "true" : "false"));
            sb.AppendLine(indent + "  Udp: " + (o.Udp ? "true" : "false"));
            sb.AppendLine(indent + "  ProxyType: " + (string.IsNullOrWhiteSpace(o.ProxyType) ? "socks5" : o.ProxyType));
            sb.AppendLine(indent + "  ProxyTls: " + (o.ProxyTls ? "true" : "false"));
            sb.AppendLine(indent + "  ProxyTlsInsecure: " + (o.ProxyTlsInsecure ? "true" : "false"));            
            sb.AppendLine(indent + "  ProxyHost: " + (o.ProxyHost ?? "127.0.0.1"));
            sb.AppendLine(indent + "  ProxyPort: " + (o.ProxyPort > 0 ? o.ProxyPort : 1080));
            sb.AppendLine(indent + "  ProxyUser: '" + (o.ProxyUser ?? "") + "'");
            sb.AppendLine(indent + "  ProxyPass: '" + (o.ProxyPass ?? "") + "'");
            sb.AppendLine(indent + "  FallbackDirect: " + (o.FallbackDirect ? "true" : "false"));
            sb.AppendLine(indent + "  NoProxy: '" + (o.NoProxy ?? "") + "'");
            sb.AppendLine(indent + "  BypassLocal: " + (o.BypassLocal ? "true" : "false"));
            if (!string.IsNullOrWhiteSpace(o.Dll))
                sb.AppendLine(indent + "  Dll: " + o.Dll);
            return sb.ToString();
        }
    }

    public class ServiceItem
    {
        public string ConfigName { get; set; }
        public string SystemName { get; set; }
        public string DisplayName { get; set; }
        public string Description { get; set; }
        public string Executable { get; set; }
        public string Arguments { get; set; }
        public int LogDays { get; set; }
        public bool RedirectStdIO { get; set; } = true;

        public int StopWaitMs { get; set; } = 5000;
        public bool StopKillTree { get; set; } = true;
        public int StopMethod { get; set; } = 15;
        public int RestartDelayMs { get; set; } = 1000;
        public int RestartMaxTries { get; set; } = int.MaxValue;
        public string EnvFile { get; set; }
        public string PriorityClass { get; set; }   // Idle|BelowNormal|Normal|AboveNormal|High|RealTime
        public ulong ProcessorAffinity { get; set; } // битовая маска ядер (0xFF = все)
        public bool Mute { get; set; }              // заглушить процесс (аудио) при запуске
        public NetHookOptions NetHook { get; set; } = new NetHookOptions();
    }

    public class YamlConfigReader
    {
        public const string RequiredHeaderKey = "ConsoleAsService";
        public const string RequiredHeaderValue = "v1";

        /// <summary>
        /// Creates the default config file (default_config.yml) and returns the SvcConfig model.
        /// </summary>
        public static SvcConfig CreateDefaultConfig(string filePath = "default_config.yml")
        {
            SvcConfig defaultConfig = new SvcConfig
            {
                Version = RequiredHeaderValue,
                Services = new Dictionary<string, ServiceItem>
                {
                    ["max_user_bot"] = new ServiceItem
                    {
                        ConfigName = "max_user_bot",
                        SystemName = "MaxBotTuyaNarodmonService",
                        DisplayName = "MaxBotTuyaNarodmon Service",
                        Description = "dkxce Max Bot (max_user_bot Tuya) Narodmon Sender",
                        Executable = "max_user_bot.exe",
                        Arguments = string.Empty,
                        LogDays = 7,
                        RedirectStdIO = true
                    }
                }
            };

            StringBuilder sb = new StringBuilder();
            sb.AppendLine($"{RequiredHeaderKey}: {defaultConfig.Version}");

            foreach (KeyValuePair<string, ServiceItem> kvp in defaultConfig.Services)
            {
                ServiceItem svc = kvp.Value;
                sb.AppendLine($"{kvp.Key}:");
                sb.AppendLine($"  ConfigName: {svc.ConfigName}");
                sb.AppendLine($"  SystemName: {svc.SystemName}");
                sb.AppendLine($"  DisplayName: {svc.DisplayName}");
                sb.AppendLine($"  Description: {svc.Description}");
                sb.AppendLine($"  Executable: {svc.Executable}");
                sb.AppendLine($"  Arguments: '{svc.Arguments}'");
                sb.AppendLine($"  LogDays: {svc.LogDays}");
                sb.AppendLine($"  RedirectStdIO: {(svc.RedirectStdIO ? "true" : "false")}");
                sb.AppendLine($"  StopWaitMs: {svc.StopWaitMs}");
                sb.AppendLine($"  StopKillTree: {(svc.StopKillTree ? "true" : "false")}");
                sb.AppendLine($"  StopMethod: {svc.StopMethod}");
                sb.AppendLine($"  RestartDelayMs: {svc.RestartDelayMs}");
                sb.AppendLine($"  RestartMaxTries: {svc.RestartMaxTries}");
                sb.AppendLine($"  EnvFile: '{svc.EnvFile}'");
                sb.AppendLine($"  PriorityClass: {(string.IsNullOrEmpty(svc.PriorityClass) ? "Normal" : svc.PriorityClass)}");
                sb.AppendLine($"  ProcessorAffinity: 0x{svc.ProcessorAffinity.ToString("X")}");
                sb.AppendLine($"  Mute: {(svc.Mute ? "true" : "false")}");
                sb.Append(NetHookOptions.Serialize(svc.NetHook, "  "));
            }

            string directory = Path.GetDirectoryName(filePath);
            if (!string.IsNullOrEmpty(directory) && !Directory.Exists(directory))
            {
                Directory.CreateDirectory(directory);
            }

            // UTF8 without BOM (new UTF8Encoding(false)) — standard for YAML files
            File.WriteAllText(filePath, sb.ToString(), new UTF8Encoding(false));

            return defaultConfig;
        }

        /// <summary>
        /// Serializes one service into a clean YAML fragment (header + this service only).
        /// </summary>
        public static string SerializeService(ServiceItem svc)
        {
            StringBuilder sb = new StringBuilder();
            sb.AppendLine($"{RequiredHeaderKey}: {RequiredHeaderValue}");
            sb.AppendLine($"{svc.SystemName}:");
            sb.AppendLine($"  ConfigName: {svc.ConfigName}");
            sb.AppendLine($"  SystemName: {svc.SystemName}");
            sb.AppendLine($"  DisplayName: {svc.DisplayName}");
            sb.AppendLine($"  Description: {svc.Description}");
            sb.AppendLine($"  Executable: {svc.Executable}");
            sb.AppendLine($"  Arguments: '{svc.Arguments}'");
            sb.AppendLine($"  LogDays: {svc.LogDays}");
            sb.AppendLine($"  RedirectStdIO: {(svc.RedirectStdIO ? "true" : "false")}");
            sb.AppendLine($"  StopWaitMs: {svc.StopWaitMs}");
            sb.AppendLine($"  StopKillTree: {(svc.StopKillTree ? "true" : "false")}");
            sb.AppendLine($"  StopMethod: {svc.StopMethod}");
            sb.AppendLine($"  RestartDelayMs: {svc.RestartDelayMs}");
            sb.AppendLine($"  RestartMaxTries: {svc.RestartMaxTries}");
            sb.AppendLine($"  EnvFile: '{svc.EnvFile}'");
            sb.AppendLine($"  PriorityClass: {(string.IsNullOrEmpty(svc.PriorityClass) ? "Normal" : svc.PriorityClass)}");
            sb.AppendLine($"  ProcessorAffinity: 0x{svc.ProcessorAffinity.ToString("X")}");
            sb.AppendLine($"  Mute: {(svc.Mute ? "true" : "false")}");
            sb.Append(NetHookOptions.Serialize(svc.NetHook, "  "));
            return sb.ToString();
        }

        public SvcConfig ReadFromFile(string filePath)
        {
            if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath))
                return null;

            try
            {
                string[] lines = File.ReadAllLines(filePath, Encoding.UTF8);
                return ParseLines(lines);
            }
            catch
            {
                return null;
            }
        }

        public SvcConfig ParseFromText(string text)
        {
            if (string.IsNullOrWhiteSpace(text))
                return null;
            try
            {
                return ParseLines(text.Replace("\r\n", "\n").Split('\n'));
            }
            catch
            {
                return null;
            }
        }

        private SvcConfig ParseLines(string[] lines)
        {
            SvcConfig config = null;
            ServiceItem currentService = null;
            NetHookOptions currentNetHook = null;
            bool headerChecked = false;

            foreach (string rawLine in lines)
            {
                if (string.IsNullOrWhiteSpace(rawLine) || rawLine.TrimStart().StartsWith("#"))
                    continue;

                int indent = GetIndentation(rawLine);
                string trimmed = rawLine.Trim();

                if (!headerChecked)
                {
                    if (indent != 0 || !TrySplitKeyValue(trimmed, out string hKey, out string hVal))
                        return null;

                    if (hKey != RequiredHeaderKey || hVal != RequiredHeaderValue)
                        return null;

                    config = new SvcConfig { Version = hVal };
                    headerChecked = true;
                    continue;
                }

                if (indent == 0 && trimmed.EndsWith(":"))
                {
                    string serviceKey = trimmed.TrimEnd(':').Trim();
                    if (string.IsNullOrEmpty(serviceKey))
                        return null;

                    currentService = new ServiceItem();
                    currentNetHook = null;
                    config.Services[serviceKey] = currentService;
                    continue;
                }

                if (indent > 0 && currentService != null)
                {
                    if (trimmed.Equals("NetHook:", StringComparison.OrdinalIgnoreCase))
                    {
                        currentNetHook = new NetHookOptions();
                        currentService.NetHook = currentNetHook;
                        continue;
                    }

                    if (!TrySplitKeyValue(trimmed, out string key, out string value))
                        return null;

                    value = Unquote(value);

                    if (currentNetHook != null && indent >= 4)
                    {
                        if (!ApplyNetHookKey(currentNetHook, key, value))
                            return null;
                        continue;
                    }

                    currentNetHook = null;

                    switch (key)
                    {
                        case "ConfigName":
                            currentService.ConfigName = value;
                            break;
                        case "SystemName":
                            currentService.SystemName = value;
                            break;
                        case "DisplayName":
                            currentService.DisplayName = value;
                            break;
                        case "Decription":
                        case "Description":
                            currentService.Description = value;
                            break;
                        case "Executable":
                            currentService.Executable = value;
                            break;
                        case "Arguments":
                            currentService.Arguments = value;
                            break;
                        case "LogDays":
                            if (int.TryParse(value, out int days))
                                currentService.LogDays = days;
                            else
                                return null;
                            break;
                        case "RedirectStdIO":
                            if (bool.TryParse(value, out bool redirect))
                                currentService.RedirectStdIO = redirect;
                            else
                                return null;
                            break;
                        case "StopWaitMs":
                            if (int.TryParse(value, out int stopWait))
                                currentService.StopWaitMs = stopWait;
                            else
                                return null;
                            break;
                        case "StopMethod":
                            if (int.TryParse(value, out int stopMethod))
                                currentService.StopMethod = stopMethod;
                            else
                                return null;
                            break;
                        case "StopKillTree":
                            if (bool.TryParse(value, out bool killTree))
                                currentService.StopKillTree = killTree;
                            else
                                return null;
                            break;
                        case "RestartDelayMs":
                            if (int.TryParse(value, out int restartDelay))
                                currentService.RestartDelayMs = restartDelay;
                            else
                                return null;
                            break;
                        case "RestartMaxTries":
                            if (int.TryParse(value, out int restartTries))
                                currentService.RestartMaxTries = restartTries;
                            else
                                return null;
                            break;
                        case "EnvFile":
                            currentService.EnvFile = value;
                            break;
                        case "PriorityClass":
                            string pc = value;
                            if (pc.Equals("Idle", StringComparison.OrdinalIgnoreCase) ||
                                pc.Equals("BelowNormal", StringComparison.OrdinalIgnoreCase) ||
                                pc.Equals("Normal", StringComparison.OrdinalIgnoreCase) ||
                                pc.Equals("AboveNormal", StringComparison.OrdinalIgnoreCase) ||
                                pc.Equals("High", StringComparison.OrdinalIgnoreCase) ||
                                pc.Equals("RealTime", StringComparison.OrdinalIgnoreCase))
                            {
                                currentService.PriorityClass = pc;
                            }
                            else
                                return null;
                            break;
                        case "ProcessorAffinity":
                            if (TryParseAffinity(value, out ulong affinity))
                                currentService.ProcessorAffinity = affinity;
                            else
                                return null;
                            break;
                        case "Mute":
                            if (bool.TryParse(value, out bool mute))
                                currentService.Mute = mute;
                            else
                                return null;
                            break;
                    }
                }
                else
                {
                    return null;
                }
            }

            if (config == null || config.Services.Count == 0)
                return null;

            return config;
        }

        private static bool ApplyNetHookKey(NetHookOptions nh, string key, string value)
        {
            switch (key)
            {
                case "Enabled":
                    if (!bool.TryParse(value, out bool en)) return false;
                    nh.Enabled = en; return true;
                case "Log":
                    if (!bool.TryParse(value, out bool logOn)) return false;
                    nh.Log = logOn; return true;
                case "LogFallback":
                case "Fallback":
                    if (!bool.TryParse(value, out bool fb)) return false;
                    nh.LogFallback = fb; return true;
                case "FallbackDirect":
                    if (!bool.TryParse(value, out bool fd)) return false;
                    nh.FallbackDirect = fd; return true;
                case "NoProxy":
                    nh.NoProxy = value; return true;
                case "LogDebug":
                case "Debug":
                    if (!bool.TryParse(value, out bool dbg)) return false;
                    nh.LogDebug = dbg; return true;
                case "RemoteDns":
                    if (!bool.TryParse(value, out bool rdns)) return false;
                    nh.RemoteDns = rdns; return true;
                case "Udp":
                    if (!bool.TryParse(value, out bool udp)) return false;
                    nh.Udp = udp; return true;
                case "ProxyType":
                    if (!string.IsNullOrWhiteSpace(value)) nh.ProxyType = value.Trim();
                    return true;
                case "ProxyTls":
                    if (!bool.TryParse(value, out bool tls)) return false;
                    nh.ProxyTls = tls; return true;
                case "BypassLocal":
                    if (!bool.TryParse(value, out bool bypass)) return false;
                    nh.BypassLocal = bypass; return true;
                case "ProxyTlsInsecure":
                    if (!bool.TryParse(value, out bool tlsIns)) return false;
                    nh.ProxyTlsInsecure = tlsIns; return true;
                case "ProxyHost":
                    nh.ProxyHost = value; return true;
                case "ProxyPort":
                    if (!int.TryParse(value, out int port)) return false;
                    nh.ProxyPort = port; return true;
                case "ProxyUser":
                    nh.ProxyUser = value; return true;
                case "ProxyPass":
                    nh.ProxyPass = value; return true;
                case "Dll":
                    nh.Dll = value; return true;
                default:
                    return true;
            }
        }

        private int GetIndentation(string line)
        {
            int count = 0;
            foreach (char c in line)
            {
                if (c == ' ') count++;
                else if (c == '\t') count += 2;
                else break;
            }
            return count;
        }

        // Парсит битовую маску ядер: "0xFF", "FF" (hex), "255" (десятичное) — 
        // если есть буквы A-F, трактуем как hex.
        private static bool TryParseAffinity(string value, out ulong mask)
        {
            mask = 0;
            if (string.IsNullOrWhiteSpace(value)) return false;
            string s = value.Trim();
            if (s.StartsWith("0x", StringComparison.OrdinalIgnoreCase))
                s = s.Substring(2);
            try
            {
                if (s.Any(ch => (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F')))
                    mask = Convert.ToUInt64(s, 16);
                else
                    mask = Convert.ToUInt64(s, 10);
                return true;
            }
            catch { return false; }
        }

        private bool TrySplitKeyValue(string line, out string key, out string value)
        {
            key = null;
            value = null;

            int colonIndex = line.IndexOf(':');
            if (colonIndex <= 0)
                return false;

            key = line.Substring(0, colonIndex).Trim();
            value = line.Substring(colonIndex + 1).Trim();
            return true;
        }

        private string Unquote(string value)
        {
            if (value.Length >= 2)
            {
                if ((value.StartsWith("'") && value.EndsWith("'")) ||
                    (value.StartsWith("\"") && value.EndsWith("\"")))
                {
                    return value.Substring(1, value.Length - 2);
                }
            }
            return value;
        }
    }
}





