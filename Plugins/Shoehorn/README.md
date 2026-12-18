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
        "widen": "/Script/UMG.UserWidget"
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

- **Properties**: `"readable"`, `"writable"`, `"edit"` (clears `CPF_EditConst`), or an object with `access`, `edit`, `widen`, `retype` (`"IntProperty"`, `"Int64Property"`, `"FloatProperty"`, `"DoubleProperty"` for compatible scalar fields like `uint16` → `int32`), `setFlags`, and `clearFlags`.
- **Functions**: `"callable"`, `"pure"`, `"overrideable"`, or an object with `callable`, `pure`, `overrideable`, `widenParams`, `setFlags`, and `clearFlags`.
- **Types**: `"blueprintType"`, `"blueprintable"`.

When multiple files override the same field, the most relaxed rule wins. Type widening only allows ancestor classes of the original type.

## Console commands

- `Shoehorn.Status` — log loaded files and applied override counts.
- `Shoehorn.Reload` — reload override files and re-apply them without restarting the editor.
