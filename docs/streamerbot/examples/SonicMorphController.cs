/*
 * SonicMorphController.cs — Ready-to-paste Streamer.bot C# Controller (v0.2.x & v1.0.x)
 *
 * Setup in Streamer.bot:
 *   1. Create an Action and add Sub-Action: Core -> C# -> Execute C# Code.
 *   2. Paste this entire file into the Code Editor.
 *   3. In References, ensure Newtonsoft.Json.dll is checked (bundled with Streamer.bot).
 *   4. Attach Triggers:
 *        - Chat Commands: !vibe, !color, !burst, !logo, !morph, !presets
 *        - Alerts: Twitch/YouTube Raid, Sub, Resub, Gift Sub, Cheer/Bits, Follow, Channel Point Redemptions
 *   5. Optional: Set SourceName below if you have multiple SonicMorph sources (leave "" for auto-target).
 */

using System;
using System.Collections.Generic;
using System.Text.RegularExpressions;
using Newtonsoft.Json.Linq;

public class CPHInline
{
    private const string VendorName = "obs-sonicmorph";

    // Optional: set to a specific OBS source name, or leave empty to target the active/first SonicMorph source.
    private const string SourceName = "";

    // Optional: set to your OBS connection name in Streamer.bot, or leave empty to use connection index 0.
    private const string ObsConnectionName = "";

    // Allowlisted logo aliases for !logo <name> chat/moderator commands (prevents arbitrary filesystem paths from chat).
    private static readonly Dictionary<string, string> LogoMap = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
    {
        { "main",  @"C:\StreamAssets\Logos\main-logo.png" },
        { "hype",  @"C:\StreamAssets\Logos\hype-badge.png" },
        { "chill", @"C:\StreamAssets\Logos\chill-emblem.png" }
    };

    // Friendly color names for !color <primary> [secondary] [accent]
    private static readonly Dictionary<string, string> NamedColors = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
    {
        { "cyan",    "#00F5FF" },
        { "aqua",    "#00F5FF" },
        { "pink",    "#FF00AA" },
        { "magenta", "#FF00CC" },
        { "purple",  "#8B2CFF" },
        { "violet",  "#6C2BFF" },
        { "blue",    "#1E90FF" },
        { "indigo",  "#4B0082" },
        { "green",   "#00FF88" },
        { "emerald", "#00E676" },
        { "mint",    "#4CE0B3" },
        { "lime",    "#AEEA00" },
        { "yellow",  "#FFE600" },
        { "gold",    "#FFD700" },
        { "orange",  "#FF7A00" },
        { "red",     "#FF2A55" },
        { "crimson", "#DC143C" },
        { "white",   "#FFFFFF" }
    };

    private static readonly Regex HexColorRegex = new Regex("^#?(?:[0-9A-Fa-f]{3}|[0-9A-Fa-f]{6}|[0-9A-Fa-f]{8})$", RegexOptions.Compiled);

    public bool Execute()
    {
        // 1. Check chat command triggers (!vibe, !color, !burst, !logo, !morph, !presets)
        string command = GetArg("command").Trim().ToLowerInvariant();
        string rawInput = GetArg("rawInput").Trim();

        if (!string.IsNullOrEmpty(command))
        {
            switch (command)
            {
                case "!vibe":
                    return HandleVibeCommand(rawInput);
                case "!color":
                case "!colors":
                    return HandleColorCommand(rawInput);
                case "!burst":
                    return HandleBurstCommand(rawInput);
                case "!logo":
                    return HandleLogoCommand(rawInput);
                case "!morph":
                    return HandleMorphCommand(rawInput);
                case "!presets":
                    return HandlePresetsCommand();
            }
        }

        // 2. Check explicit Streamer.bot action arguments (useful when invoking from Channel Points / sub-actions)
        string explicitPreset = GetArg("sonicPreset");
        if (!string.IsNullOrEmpty(explicitPreset))
            return SetPreset(explicitPreset);

        string explicitBurst = GetArg("sonicBurst");
        if (!string.IsNullOrEmpty(explicitBurst))
            return TriggerBurst(explicitBurst, GetArg("sonicColor"), 1.35, 950);

        // 3. Auto-react to common streaming alert triggers (Raid, Sub, GiftSub, Cheer, Follow)
        string triggerCategory = GetArg("triggerCategory").ToLowerInvariant();
        string triggerName = GetArg("triggerName").ToLowerInvariant();

        if (triggerName.Contains("raid"))
        {
            SetPreset("Hype Tunnel");
            TriggerBurst("shockwave", "#FFE600", 1.7, 1200);
            TriggerBurst("logo_spin", "#00F5FF", 1.4, 1000);
            return true;
        }

        if (triggerName.Contains("gift") || triggerName.Contains("sub"))
        {
            TriggerBurst("shockwave", "#FF00AA", 1.45, 950);
            TriggerBurst("logo_spin", "", 1.2, 850);
            return true;
        }

        if (triggerName.Contains("cheer") || triggerName.Contains("bits") || triggerName.Contains("super chat"))
        {
            TriggerBurst("flash", "#00F5FF", 1.35, 800);
            TriggerBurst("palette_shift", "", 1.1, 750);
            return true;
        }

        if (triggerName.Contains("follow"))
        {
            TriggerBurst("shockwave", "#00FF88", 1.1, 750);
            return true;
        }

        if (triggerCategory.Contains("reward") || triggerName.Contains("reward") || triggerName.Contains("redemption"))
        {
            string rewardName = GetArg("rewardName").ToLowerInvariant();
            if (rewardName.Contains("random"))
                return Randomize();
            if (rewardName.Contains("spin"))
                return TriggerBurst("logo_spin", "#FFE600", 1.3, 1000);
            return TriggerBurst("shockwave", "#00F5FF", 1.3, 900);
        }

        // Default fallback: smooth morph to next visual world
        return NextMode(2000);
    }

    // =========================================================================
    // Chat Command Handlers
    // =========================================================================

    private bool HandleVibeCommand(string input)
    {
        if (string.IsNullOrWhiteSpace(input))
            return Randomize();

        string key = input.Trim().ToLowerInvariant();

        // Short friendly aliases for presets and modes
        switch (key)
        {
            case "cyber":
            case "pulse":
                return SetPreset("Cyber Pulse");
            case "chill":
            case "lofi":
            case "aurora":
                return SetPreset("Chill Aurora");
            case "hype":
            case "tunnel":
            case "party":
                return SetPreset("Hype Tunnel");
            case "minimal":
            case "clean":
            case "halo":
                return SetPreset("Minimal Halo");
            case "liquid":
            case "dream":
            case "trippy":
                return SetPreset("Liquid Dream");
            case "branded":
            case "logo":
                return SetPreset("Stream Branded");
            case "random":
            case "shuffle":
                return Randomize();
            case "kaleidoscope":
            case "mandala":
                return SetMode("kaleidoscope_mandala", 2000);
        }

        // Try matching a preset name directly first; if not found, try as a visual mode ID.
        JObject presetResp = CallVendor("SetPreset", new JObject { ["preset"] = input.Trim() });
        if (IsSuccess(presetResp))
            return true;

        return SetMode(input.Trim(), 2000);
    }

    private bool HandleColorCommand(string input)
    {
        if (string.IsNullOrWhiteSpace(input))
            return TriggerBurst("palette_shift", "", 1.0, 800);

        string[] parts = input.Split(new[] { ' ', ',' }, StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length == 1)
        {
            // Could be a palette name like "!color sunset" or a single color like "!color cyan"
            string singleColor = ResolveColor(parts[0]);
            if (!string.IsNullOrEmpty(singleColor))
                return SetColors(singleColor, null, null, false);

            JObject palResp = CallVendor("SetPalette", new JObject { ["palette"] = parts[0] });
            return IsSuccess(palResp);
        }

        string primary = ResolveColor(parts[0]);
        string secondary = parts.Length >= 2 ? ResolveColor(parts[1]) : null;
        string accent = parts.Length >= 3 ? ResolveColor(parts[2]) : null;

        if (string.IsNullOrEmpty(primary) && string.IsNullOrEmpty(secondary) && string.IsNullOrEmpty(accent))
        {
            CPH.LogWarn("SonicMorph !color: no valid colors found in '" + input + "'");
            return false;
        }

        return SetColors(primary, secondary, accent, false);
    }

    private bool HandleBurstCommand(string input)
    {
        string effect = "shockwave";
        string color = "";

        if (!string.IsNullOrWhiteSpace(input))
        {
            string[] parts = input.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length >= 1)
                effect = parts[0].ToLowerInvariant();
            if (parts.Length >= 2)
                color = ResolveColor(parts[1]) ?? "";
        }

        return TriggerBurst(effect, color, 1.35, 900);
    }

    private bool HandleLogoCommand(string input)
    {
        if (string.IsNullOrWhiteSpace(input) || input.Equals("clear", StringComparison.OrdinalIgnoreCase) ||
            input.Equals("off", StringComparison.OrdinalIgnoreCase) || input.Equals("none", StringComparison.OrdinalIgnoreCase))
        {
            return ClearLogo();
        }

        string trimmed = input.Trim();
        if (LogoMap.TryGetValue(trimmed, out string mappedPath))
            return SetLogo(mappedPath, 0.40, "pulse_and_glow", "normal", 0.80);

        // Allow moderators / broadcasters to pass an explicit %logoPath% argument safely
        string explicitPath = GetArg("logoPath");
        if (!string.IsNullOrEmpty(explicitPath))
            return SetLogo(explicitPath, 0.40, "pulse_and_glow", "normal", 0.80);

        CPH.LogWarn("SonicMorph !logo: unknown alias '" + trimmed + "'. Add it to LogoMap in SonicMorphController.cs.");
        return false;
    }

    private bool HandleMorphCommand(string input)
    {
        if (string.IsNullOrWhiteSpace(input))
            return NextMode(2000);

        if (input.Equals("on", StringComparison.OrdinalIgnoreCase) || input.Equals("true", StringComparison.OrdinalIgnoreCase))
            return IsSuccess(CallVendor("SetAutoMorph", new JObject { ["enabled"] = true }));

        if (input.Equals("off", StringComparison.OrdinalIgnoreCase) || input.Equals("false", StringComparison.OrdinalIgnoreCase))
            return IsSuccess(CallVendor("SetAutoMorph", new JObject { ["enabled"] = false }));

        return SetMode(input.Trim(), 2000);
    }

    private bool HandlePresetsCommand()
    {
        JObject resp = CallVendor("ListPresets", new JObject());
        if (!IsSuccess(resp))
            return false;

        JArray presets = resp["presets"] as JArray;
        if (presets == null || presets.Count == 0)
            return true;

        List<string> names = new List<string>();
        foreach (JToken token in presets)
        {
            string name = token["name"]?.ToString();
            if (!string.IsNullOrEmpty(name))
                names.Add(name);
        }

        CPH.SetArgument("sonicPresetsList", string.Join(", ", names));
        CPH.LogInfo("SonicMorph presets: " + string.Join(", ", names));
        return true;
    }

    // =========================================================================
    // Reusable SonicMorph API Helpers
    // =========================================================================

    private bool SetPreset(string presetName)
    {
        return IsSuccess(CallVendor("SetPreset", new JObject { ["preset"] = presetName }));
    }

    private bool SetMode(string modeId, int transitionMs = 2000)
    {
        return IsSuccess(CallVendor("SetMode", new JObject
        {
            ["mode"] = modeId,
            ["transitionMs"] = transitionMs
        }));
    }

    private bool NextMode(int transitionMs = 2000)
    {
        return IsSuccess(CallVendor("NextMode", new JObject { ["transitionMs"] = transitionMs }));
    }

    private bool SetColors(string primaryHex, string secondaryHex, string accentHex, bool? autoHueDrift = null)
    {
        JObject payload = new JObject();
        if (!string.IsNullOrEmpty(primaryHex))
            payload["primary"] = primaryHex;
        if (!string.IsNullOrEmpty(secondaryHex))
            payload["secondary"] = secondaryHex;
        if (!string.IsNullOrEmpty(accentHex))
            payload["accent"] = accentHex;
        if (autoHueDrift.HasValue)
            payload["autoHueDrift"] = autoHueDrift.Value;

        return IsSuccess(CallVendor("SetColors", payload));
    }

    private bool TriggerBurst(string effectId, string colorHex = "", double intensity = 1.25, int durationMs = 900)
    {
        JObject payload = new JObject
        {
            ["effect"] = string.IsNullOrWhiteSpace(effectId) ? "shockwave" : effectId,
            ["intensity"] = intensity,
            ["durationMs"] = durationMs
        };
        if (!string.IsNullOrWhiteSpace(colorHex))
            payload["color"] = colorHex;

        return IsSuccess(CallVendor("TriggerBurst", payload));
    }

    private bool SetLogo(string filePath, double scale = 0.38, string reactMode = "pulse_and_glow", string blendMode = "normal", double glow = 0.75)
    {
        return IsSuccess(CallVendor("SetLogo", new JObject
        {
            ["path"] = filePath,
            ["scale"] = scale,
            ["reactMode"] = reactMode,
            ["blendMode"] = blendMode,
            ["glow"] = glow
        }));
    }

    private bool ClearLogo()
    {
        return IsSuccess(CallVendor("ClearLogo", new JObject()));
    }

    private bool Randomize()
    {
        return IsSuccess(CallVendor("Randomize", new JObject()));
    }

    // =========================================================================
    // Low-Level OBS WebSocket Transport
    // =========================================================================

    private JObject CallVendor(string requestType, JObject requestData)
    {
        JObject data = requestData ?? new JObject();
        if (!string.IsNullOrEmpty(SourceName) && data["sourceName"] == null)
            data["sourceName"] = SourceName;

        JObject inner = new JObject
        {
            ["vendorName"] = VendorName,
            ["requestType"] = requestType,
            ["requestData"] = data
        };

        int conn = ResolveObsConnection();
        string raw = CPH.ObsSendRaw("CallVendorRequest", inner.ToString(Newtonsoft.Json.Formatting.None), conn);
        if (string.IsNullOrWhiteSpace(raw))
        {
            CPH.LogWarn("SonicMorph: empty response from OBS WebSocket for " + requestType);
            return new JObject { ["success"] = false, ["error"] = "Empty response from OBS WebSocket" };
        }

        try
        {
            JObject root = JObject.Parse(raw);
            JObject responseData = root["responseData"] as JObject ?? root;
            if (!IsSuccess(responseData))
            {
                CPH.LogWarn("SonicMorph " + requestType + " failed: " + (responseData["error"]?.ToString() ?? raw));
            }
            return responseData;
        }
        catch (Exception ex)
        {
            CPH.LogWarn("SonicMorph JSON parse error (" + requestType + "): " + ex.Message);
            return new JObject { ["success"] = false, ["error"] = ex.Message };
        }
    }

    private int ResolveObsConnection()
    {
        if (string.IsNullOrEmpty(ObsConnectionName))
            return 0;
        int idx = CPH.ObsGetConnectionByName(ObsConnectionName);
        return idx >= 0 ? idx : 0;
    }

    private static bool IsSuccess(JObject responseData)
    {
        return responseData != null && (responseData["success"]?.Value<bool>() ?? false);
    }

    private string GetArg(string key)
    {
        if (args != null && args.TryGetValue(key, out object value) && value != null)
            return value.ToString();
        return string.Empty;
    }

    private static string ResolveColor(string token)
    {
        if (string.IsNullOrWhiteSpace(token))
            return null;

        string t = token.Trim();
        if (NamedColors.TryGetValue(t, out string hex))
            return hex;

        if (HexColorRegex.IsMatch(t))
            return t.StartsWith("#") ? t.ToUpperInvariant() : "#" + t.ToUpperInvariant();

        return null;
    }
}
