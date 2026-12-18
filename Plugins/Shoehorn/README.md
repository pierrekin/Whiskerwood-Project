# Shoehorn

An Unreal Engine editor plugin for relaxing property and function access and widening object types.

## Install

Copy this repository into `Plugins/Shoehorn` in your Unreal project and enable `Shoehorn` in your `.uproject` file.

## Configuration

By default, Shoehorn reads `Config/Shoehorn.jsonc`.

To load additional files or per-mod overrides, configure `OverridePaths` in `Config/DefaultShoehorn.ini` (or under **Project Settings → Plugins → Shoehorn**):

```ini
[/Script/Shoehorn.ShoehornSettings]
+OverridePaths=Content/Mods/*/shoehorn.jsonc
```

Paths are relative to the project root and support `*` wildcards.

## Override file format

Override files use JSONC (JSON with `//` and `/* */` comments):

```jsonc
{
  "rules": [
    {
      "match": "/Script/MyGame.*",
      "where": { "withFlags": ["CPF_Edit"], "withoutFlags": ["CPF_EditConst"] },
      "access": "writable"
    },
    {
      "match": "/Script/MyGame.*",
      "where": { "withFlags": ["CPF_Edit", "CPF_EditConst"] },
      "access": "readable"
    }
  ],
  "properties": {
    "/Script/MyGame.House": {
      // Allow mods to adjust house capacity
      "MaxResidents": "writable"
    },
    "/Script/MyGame.AgentPanel": {
      "ListView": "readable"
    },
    "/Script/MyGame.School": {
      "EducationTarget": ["writable", "edit"]
    },
    "/Game/UI/MyWidget.MyWidget_C": {
      "Target": {
        "access": "writable",
        "widen": { "from": "/Game/UI/Control.Control_C", "to": "/Script/UMG.UserWidget" }
      }
    }
  },
  "functions": {
    "/Script/Engine.Actor": {
      "SomeInternalFunc": "callable"
    }
  },
  "types": {
    "/Script/MyGame.SomeStruct": ["blueprintType"]
  }
}
```

### Options

- **Rules**: wildcard rules applied before explicit overrides. Each entry has `match` (glob against the type path), optional `where` (`withFlags`, `withoutFlags`, `blueprintSupported`), and property actions (`access`, `edit`, `setFlags`, `clearFlags`).
- **Properties**: `"readable"`, `"writable"`, `"edit"` (clears `CPF_EditConst`), or an object with `access`, `edit`, `widen` (`{ "from": "...", "to": "..." }`), `retype` (`{ "from": "UInt16Property", "to": "IntProperty" }` for compatible scalar fields), `setFlags`, and `clearFlags`.
- **Functions**: `"callable"`, `"pure"`, `"overrideable"`, or an object with `callable`, `pure`, `overrideable`, `widenParams` (`{ "ParamName": { "from": "...", "to": "..." } }`), `setFlags`, and `clearFlags`.
- **Types**: `"blueprintType"`, `"blueprintable"`.

When multiple files override the same field, the most relaxed rule wins. `widen` and `retype` require matching `"from"` types and only allow valid ancestor classes or compatible scalar swaps. Overrides that have no effect (the target already satisfies them) are reported as errors by default (`bErrorOnNoOpOverrides` in `DefaultShoehorn.ini`).

## Console commands

- `Shoehorn.Status` — log loaded files and applied override counts.
- `Shoehorn.Reload` — reload override files and re-apply them without restarting the editor.
