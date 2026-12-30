# Streamer.bot Integration Guide for SonicMorph

Control **SonicMorph** dynamically from **Streamer.bot v0.2.x & v1.0.x** using OBS Studio's built-in `obs-websocket` v5 **Vendor API** (`vendorName: "obs-sonicmorph"`) — zero extra ports, zero firewall prompts, and instant response to Twitch/YouTube alerts, Channel Points, chat commands, and timers.

---

## Prerequisites

1. **OBS Studio 33+** with the **SonicMorph** plugin installed and at least one **SonicMorph Sound-Reactive Screen** source added to a scene.
2. **OBS WebSocket Server** enabled in OBS: `Tools -> WebSocket Server Settings -> Enable WebSocket server` (default port `4455`).
3. **Streamer.bot** connected to OBS: `Stream Apps -> OBS Studio` (connected, green status).

---

## Fast Start: 1-Click Copy from the OBS Dock

You don't even have to hand-write JSON to get started:

1. In OBS Studio, open **`Docks -> SonicMorph`**.
2. Dial in your visual world, colors, logo, or procedural shape.
3. Open the **`Presets & Bot`** tab and click:
   - **`Copy OBS Raw: Apply Current Look`** — pastes directly into Streamer.bot's **`OBS Studio -> Raw`** sub-action.
   - **`Copy OBS Raw: Trigger Shockwave Burst`** — pastes directly into **`OBS Studio -> Raw`** for raids, subs, or channel points.
   - **`Copy Streamer.bot C#: Apply Current Look`** — pastes directly into **`Core -> C# -> Execute C# Code`**.

---

## Method 1: `OBS Studio -> Raw` Sub-Action (No Code)

1. In Streamer.bot, open an Action and add Sub-Action: **`OBS Studio -> Raw`**.
2. Select your OBS connection and set **Variable Prefix** (default: `obsRaw`).
3. Paste any `CallVendorRequest` JSON payload (more examples in [`examples/obs-raw-actions.json`](examples/obs-raw-actions.json)):

### Example: Trigger a Shockwave Burst on Raid / Sub

```json
{
  "requestType": "CallVendorRequest",
  "requestData": {
    "vendorName": "obs-sonicmorph",
    "requestType": "TriggerBurst",
    "requestData": {
      "effect": "shockwave",
      "color": "#00F5FF",
      "intensity": 1.4,
      "durationMs": 950
    }
  }
}
```

### Example: Switch Preset on Channel Point Redemption

```json
{
  "requestType": "CallVendorRequest",
  "requestData": {
    "vendorName": "obs-sonicmorph",
    "requestType": "SetPreset",
    "requestData": {
      "preset": "Hype Tunnel"
    }
  }
}
```

### Example: Batch Multiple Updates Atomically

Streamer.bot's `OBS Studio -> Raw` sub-action natively accepts OBS WebSocket batch payloads:

```json
{
  "haltOnFailure": false,
  "executionType": 0,
  "requests": [
    {
      "requestType": "CallVendorRequest",
      "requestData": {
        "vendorName": "obs-sonicmorph",
        "requestType": "SetPreset",
        "requestData": {
          "preset": "Hype Tunnel"
        }
      }
    },
    {
      "requestType": "CallVendorRequest",
      "requestData": {
        "vendorName": "obs-sonicmorph",
        "requestType": "TriggerBurst",
        "requestData": {
          "effect": "shockwave",
          "color": "#FFE600",
          "intensity": 1.5,
          "durationMs": 1100
        }
      }
    }
  ]
}
```

### Streamer.bot `OBS Raw` Tips & Gotchas

- **Testing `%variable%` substitution**: The **`Test`** button inside Streamer.bot's OBS Raw dialog sends the literal JSON *without* expanding `%var%` tokens and *without* populating `%obsRaw.*%` output variables. Always right-click your Trigger and choose **`Test Trigger`** (or trigger it from chat/channel points) when testing variables!
- **Quoted numbers & booleans work natively**: If you write `"intensity": "%intensity%"` or `"enabled": "%autoMorph%"` in OBS Raw JSON, SonicMorph automatically parses stringified numbers (`"1.5"`) and booleans (`"true"`, `"1"`, `"on"`, `"yes"`).
- **`sourceName` is always optional**: Omit `"sourceName"` to automatically control the active/first SonicMorph source in your current scene collection. Specify `"sourceName": "My Visualizer"` only if you have multiple SonicMorph sources.
- **Hex colors work natively**: Pass `"#00F5FF"`, `"#FF00AA"`, `"#00F5FFFF"`, or `"#0FF"` directly — no need to convert to OBS packed ABGR integers (though ABGR integers are also accepted).
- **Output variables**: With default prefix `obsRaw`, read returned values like `%obsRaw.responseData.success%`, `%obsRaw.responseData.mode%`, `%obsRaw.responseData.activePreset%`, and `%obsRaw.responseData.primaryColor%`.
- **Streamer.bot v1.0.5+ variable names**: Avoid spaces inside `%variableName%` identifiers.

---

## Method 2: `Execute C# Code` Sub-Action

Use **`CPH.ObsSendRaw("CallVendorRequest", innerJson, connection)`** (unchanged across Streamer.bot v0.2.x and v1.0.x):

> **Important**: The second parameter of `CPH.ObsSendRaw` is the **inner `requestData`** JSON object (`{"vendorName":..., "requestType":..., "requestData":...}`), **not** the outer `{"requestType":"CallVendorRequest",...}` wrapper!

```csharp
using Newtonsoft.Json.Linq;

public class CPHInline
{
    public bool Execute()
    {
        string inner = "{\"vendorName\":\"obs-sonicmorph\",\"requestType\":\"TriggerBurst\",\"requestData\":{\"effect\":\"shockwave\",\"color\":\"#FF00AA\",\"intensity\":1.3,\"durationMs\":900}}";
        string rawResp = CPH.ObsSendRaw("CallVendorRequest", inner, 0);

        JObject parsed = JObject.Parse(rawResp);
        bool ok = parsed["responseData"]?["success"]?.Value<bool>() ?? false;
        if (!ok)
        {
            CPH.LogWarn("SonicMorph error: " + parsed["responseData"]?["error"]?.ToString());
        }
        return true;
    }
}
```

For a complete drop-in controller supporting **`!vibe`**, **`!color`**, **`!burst`**, **`!logo`**, **`!morph`**, **`!presets`**, and **Twitch/YouTube alert reactions** (Raids, Subs, Gift Subs, Cheers, Follows), copy [`examples/SonicMorphController.cs`](examples/SonicMorphController.cs) directly into an `Execute C# Code` sub-action (make sure `Newtonsoft.Json.dll` is checked in the C# References tab — it is bundled with Streamer.bot).

---

## Method 3: Reacting to SonicMorph Events (`OBS Studio -> Vendor Event`)

SonicMorph broadcasts OBS WebSocket `VendorEvent` notifications whenever its state changes:

1. In Streamer.bot, add a Trigger: **`OBS Studio -> Vendor Event`**.
2. Set **Vendor** to `obs-sonicmorph`.
3. Set **Event** to one of the 4 event types below (or leave blank to catch all).
4. Streamer.bot provides `%obsVendorEvent.vendor%` and `%obsVendorEvent.event%`. If your action also needs the full current state (colors, preset, active mode, logo path), follow the trigger with a `GetState` `OBS Raw` call!

### Emitted Vendor Events (`vendorName: "obs-sonicmorph"`)

| Event Name | Flat `eventData` Fields | When Fired |
| :--- | :--- | :--- |
| `ModeChanged` | `sourceName`, `mode` | Auto-morph or manual mode transition completes |
| `PresetChanged` | `sourceName`, `preset` | A built-in or user preset is applied |
| `BurstTriggered` | `sourceName`, `effect`, `color` | Any burst effect is triggered (Dock, Properties, or API) |
| `LogoChanged` | `sourceName`, `logoPath` | Foreground logo image path is changed or cleared (`""`) |

---

## Complete Vendor API Reference (`vendorName: "obs-sonicmorph"`)

All 14 requests accept an optional `"sourceName"` (alias `"inputName"`). Every response includes `"success": true/false` (and `"error": "..."` on failure).

| Request Type | Parameters (`requestData`) | Response Fields (`responseData`) |
| :--- | :--- | :--- |
| `GetState` | `sourceName?` | `success`, `sourceName`, `sourceUuid`, `activePreset`, `mode`, `activeModeA`, `activeModeB`, `modeBlend`, `autoMorph`, `morphIntervalSec`, `morphTransitionSec`, `motionSpeed`, `feedbackStrength`, `bgOpacity`, `palette`, `primaryColor`, `secondaryColor`, `accentColor`, `autoHueDrift`, `logoPath`, `hasLogoTexture`, `logoScale`, `logoOpacity`, `logoOffsetX`, `logoOffsetY`, `logoReactMode`, `logoBlendMode`, `logoGlow`, `shapeMode`, `shapeType`, `shapeScale`, `shapeGlow`, `audioSourceUuid`, `mixTrack` (`0..5`), `followSourceVolume`, `sensitivity`, `bassBoost`, `smoothing`, `width`, `height`, `renderScale`, `hdr16f`, `rtxLowLoadMode`, `isShowing`, `telemetry` (`subBass`, `bass`, `mid`, `high`, `rms`, `beatPulse`), `sourceCount`, `sources` (`[{"name": "..."}]`) |
| `ListPresets` | *(none)* | `success`, `count`, `presets` (`[{"name", "builtin", "mode", "palette", "primaryColor", "secondaryColor", "accentColor", "shapeType"}]`) |
| `SetPreset` | `sourceName?`, `preset` *(required; aliases: `presetName`, `name`)* | `success`, `sourceName`, `preset`, `mode` |
| `SetMode` | `sourceName?`, `mode` *(required; enum ID or `0..4`)*, `transitionMs?` *(or `transitionSec?`)* | `success`, `sourceName`, `mode`, `transitionMs` |
| `NextMode` | `sourceName?`, `transitionMs?` *(or `transitionSec?`)* | `success`, `sourceName`, `transitionMs` |
| `SetAutoMorph` | `sourceName?`, `enabled?` *(alias `autoMorph`)*, `intervalSec?`, `transitionSec?` *(or `transitionMs?`)* | `success`, `sourceName`, `autoMorph`, `morphIntervalSec`, `morphTransitionSec` |
| `SetColors` | `sourceName?`, `primary?`, `secondary?`, `accent?` *(hex `#RGB`/`#RRGGBB`/`#RRGGBBAA` or ABGR int)*, `autoHueDrift?` | `success`, `sourceName`, `palette`, `primaryColor`, `secondaryColor`, `accentColor`, `autoHueDrift` |
| `SetPalette` | `sourceName?`, `palette` *(required; enum ID or `0..7`)*, `autoHueDrift?` | `success`, `sourceName`, `palette`, `primaryColor`, `secondaryColor`, `accentColor`, `autoHueDrift` |
| `SetLogo` | `sourceName?`, `path?`, `scale?`, `opacity?`, `offsetX?`, `offsetY?`, `reactMode?`, `blendMode?`, `glow?` | `success`, `sourceName`, `logoPath`, `logoScale`, `logoOpacity`, `logoOffsetX`, `logoOffsetY`, `logoReactMode`, `logoBlendMode`, `logoGlow` |
| `ClearLogo` | `sourceName?` | `success`, `sourceName`, `logoPath` (`""`) |
| `SetShape` | `sourceName?`, `mode?`, `type?`, `scale?`, `glow?` | `success`, `sourceName`, `shapeMode`, `shapeType`, `shapeScale`, `shapeGlow` |
| `SetReactivity` | `sourceName?`, `sensitivity?`, `bassBoost?`, `smoothing?`, `motionSpeed?`, `feedbackStrength?`, `bgOpacity?`, `renderScale?`, `hdr16f?`, `rtxLowLoadMode?` | `success`, `sourceName`, plus all updated numeric/bool fields |
| `TriggerBurst` | `sourceName?`, `effect?` *(default `"shockwave"`)*, `color?`, `intensity?` (`0.1..3.0`), `durationMs?` *(or `durationSec?`, `100..6000` ms)* | `success`, `sourceName`, `effect`, `intensity`, `durationMs`, `color?` |
| `Randomize` | `sourceName?` | `success`, `sourceName`, `mode`, `palette`, `shapeType`, `primaryColor`, `secondaryColor`, `accentColor` |

---

## Valid Enum IDs & Built-in Presets

All enum string IDs are case-insensitive and ignore spaces, underscores, and hyphens (e.g., `"neon_tunnel"`, `"Neon Tunnel"`, `"tunnel"`, and `1` are all accepted).

| Category | Valid Values |
| :--- | :--- |
| **Visual Modes** (`mode`) | `aurora_plasma` (`0`), `neon_tunnel` (`1`), `kaleidoscope_mandala` (`2`), `spectrum_halo` (`3`), `liquid_feedback` (`4`) |
| **Palettes** (`palette`) | `cyber_neon` (`0`), `sunset_vapor` (`1`), `emerald_pulse` (`2`), `solar_flare` (`3`), `arctic_aurora` (`4`), `deep_violet` (`5`), `auto_rainbow` (`6`), `custom` (`7`) |
| **Logo React Modes** (`reactMode`) | `pulse_and_glow` (`0`), `pulse_only` (`1`), `float_orbit` (`2`), `beat_bounce` (`3`), `beat_spin` (`4`), `static` (`5`) |
| **Logo Blend Modes** (`blendMode`) | `normal` (`0`), `additive` (`1`), `screen` (`2`) |
| **Shape Modes** (`shapeMode`) | `auto_fallback` (`0`), `always_behind_logo` (`1`), `shapes_only` (`2`), `off` (`3`) |
| **Shape Types** (`shapeType`) | `waveform_ring` (`0`), `ring` (`1`), `hexagon` (`2`), `diamond` (`3`), `starburst` (`4`), `triangle_prism` (`5`), `double_orbit` (`6`) |
| **Burst Effects** (`effect`) | `shockwave` (`1`), `flash` (`2`), `warp` (`3`), `strobe` (`4`), `palette_shift` (`5`), `logo_spin` (`6`) |
| **Built-in Presets** (`preset`) | `Cyber Pulse`, `Chill Aurora`, `Hype Tunnel`, `Minimal Halo`, `Liquid Dream`, `Stream Branded` |

---

## Troubleshooting

- **`ResourceNotFound` (600) from OBS WebSocket**: Confirm SonicMorph is loaded in OBS (`Help -> Log Files -> View Current Log` should show `[obs-sonicmorph] Registered obs-websocket vendor 'obs-sonicmorph'`). Make sure `vendorName` is exactly `"obs-sonicmorph"`.
- **`success: false` with `"No SonicMorph source found"`**: Add at least one **SonicMorph Sound-Reactive Screen** source in the active OBS scene collection (or double-check spelling of `"sourceName"`).
- **OBS Raw `%var%` sent literally**: Use **Test Trigger** instead of the Raw sub-action's built-in **Test** button.
