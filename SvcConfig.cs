using System;
using System.Collections.Generic;
using System.IO;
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
                    config.Services[serviceKey] = currentService;
                    continue;
                }

                if (indent > 0 && currentService != null)
                {
                    if (!TrySplitKeyValue(trimmed, out string key, out string value))
                        return null;

                    value = Unquote(value);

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