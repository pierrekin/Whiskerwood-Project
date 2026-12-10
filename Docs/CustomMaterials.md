# Custom Materials & Shaders

You can author brand-new Unreal Materials (including `Custom` HLSL nodes) in your mod and cook them into your `.pak`. Before creating a custom Material, check whether a **Material Instance** of a game master material is enough.

## Material Instance vs. Custom Material

Most buildings, props, and foliage in Whiskerwood use two master materials:

- **`/Game/Material/VividBasis/M_VividBasis`** — static, opaque, UV-mapped PBR with built-in winter snow, thermal-vision overlay, and instanced rendering.
- **`/Game/Material/VividFoliage/M_VividFoliage_Base`** — foliage/crops with wind and seasonal hooks.

Right-click either material (or one of its `MI_*` instances) and choose **Create Material Instance** if you only need to swap textures or tint parameters (see `Content/Mods/CopperSlides` for an example).

Create a **custom Material** when you need behavior those masters do not support, such as:

- Non-opaque shading (translucent glass, ice, stained glass, crystals).
- World-space or procedural patterns that stay continuous across adjacent grid tiles without UV seams.
- Animated or time-driven emissive / UV-scrolling effects.
- Custom reactions to the game's weather, lighting, or heat systems (e.g., frost creeping across glass instead of opaque snow on top).

Always create **one Master Material** and drive visual variants through **Material Instances** (`MaterialInstanceConstant`), rather than duplicating the master shader.

---

## Whiskerwood-Specific Requirements

### 1. Enable `Used with Instanced Static Meshes`

Whiskerwood draws placed grid actors through `GridActorInstanceRenderer` as Instanced Static Meshes, while the build preview draws them as regular `StaticMeshComponent`s.

If **Used with Instanced Static Meshes** (`bUsedWithInstancedStaticMeshes`) is not enabled on your Material before cooking, the build preview will look fine, **but the placed building will render with the default grey checker material**.

In the Material Details panel, search for **Used with Instanced Static Meshes** and check it.

### 2. Reading Game World State (MPCs, not Cooked Material Functions)

Unreal strips Material Function expression graphs when cooking a shipped game, so **you cannot call Whiskerwood's cooked `MF_*` Material Functions** (such as `MF_TerrainMetaData` or `MF_HeatVisualization`) inside a custom Material.

Instead, read the game's live **Material Parameter Collections** directly using a `CollectionParameter` node:

| Material Parameter Collection | Useful Parameters | Notes |
| --- | --- | --- |
| `/Game/Code/Systems/TerrainVisualization/ProcGenBlock/MP_TerrainMetaDataParameters` | `GlobalHeat` (`0.0`–`1.0`), `ThermalVision` (`0` or `1`), `IsDay` / `IsNight` (`0` or `1`), `TerrainOffset`, `MapSize`, `CellSize`, `MaxMapSize` | `GlobalHeat` is normalized (`uint8 / 255`): ~`0.29` in deep winter, ~`0.38` chilly, ~`0.50` mild, ~`0.71` peak summer. |
| `/Game/Code/Systems/TerrainVisualization/ProcGenBlock/WindParams` | `windSpeed`, `windIntensity` | Drives foliage/cloth sway. |
| `/Game/Code/Experimental/SliceParams` | `sliceHeight` | Underground slice cutoff height. |
| `/Game/Material/Aim/MPC_AimRollerSpin` | `RollerTime`, `RollerTimePrev` | Drives roller/conveyor spin animations. |

### 3. Cross-Platform Shader Rules (`Custom` HLSL Nodes)

Your mod's cooked `.pak` carries **both `PCD3D_SM5` and `PCD3D_SM6`** shader maps for Windows (D3D11/D3D12), while the editor compiles for your host RHI (D3D, Vulkan on Linux, or Metal on macOS). Keep `Custom` HLSL nodes portable so they compile cleanly across all targets:

- **Use explicit `float`, `float2`, `float3`, `float4` types.** Avoid mixing `half` / `min16float` with `float` implicitly, which breaks or warns under Metal/DXC.
- **Avoid raw `.Sample()` / `.Load()` calls on textures.** Use Unreal's `Texture2DSample(Tex, TexSampler, UV)` helper, or pass pre-sampled values into the `Custom` node as inputs.
- **Avoid bitwise integer ops and SM6-only intrinsics** (such as wave ops) inside `Custom` nodes, since the game also cooks and falls back to `PCD3D_SM5`.
- **Keep `WorldPosition` math in `float3` inside `Custom` nodes.** Unreal automatically converts LWC `AbsoluteWorldPosition` when wired into a `Custom` node input; scale it down (e.g. `WorldPos * 0.05`) before `sin()`/`frac()` hashes to preserve precision.
- **Keep loops small and statically bounded** (e.g. `for (int i = 0; i <= 1; i++)`) so FXC (SM5), DXC (SM6), and Metal all unroll cleanly.

---

## Example Mod: `Content/Mods/FrostedGlass`

`Content/Mods/FrostedGlass` is a complete, self-contained example mod that adds three buildable decorative glass wall panels (**Greenhouse Glass Wall**, **Amber Glass Wall**, **Emerald Glass Wall**) under **Decorations → Frosted Glass**:

- **`M_FrostedGlass`** — Translucent (`TLM_Surface`) master material with `bUsedWithInstancedStaticMeshes = true`.
  - Reads `GlobalHeat`, `IsNight`, and `ThermalVision` from `MP_TerrainMetaDataParameters`.
  - Includes a `FrostPreviewOverride` parameter (`-1.0` = automatic from `GlobalHeat`, or `0.0`–`1.0` to preview winter frost in the Material Editor viewport).
  - Uses two portable `Custom` HLSL nodes:
    - `FrostCrystalPattern`: 3D world-space Voronoi frost crystals continuous across adjacent tiles, creeping inward from pane borders as temperatures drop below `FrostStartHeat` (`0.48`) toward `FrostFullHeat` (`0.28`).
    - `NightAndThermalEmissive`: warm interior glow at night (`IsNight`) that switches to a temperature-tinted thermal overlay when `ThermalVision` is toggled on.
- **`MI_FrostedGlass_Clear`**, **`MI_FrostedGlass_Amber`**, **`MI_FrostedGlass_Emerald`** — Material Instances overriding only tint, opacity, roughness, and night-glow parameters.
- **`BP_FrostedGlass_*`** — Framed `GridActor` panels using `/Engine/BasicShapes/Cube` (no external textures or meshes required).
- **`BP_Startup`** — Registers the three panels in `GridActors`, `BuildingIcons`, and the `toolbar_decor` toolbar.
- **`PAL_FrostedGlass`** — Primary Asset Label (Chunk `23`, Always Cook, Label Assets in My Directory).

---

## Example Mod: `Content/Mods/SeamlessRoad`

`Content/Mods/SeamlessRoad` is a second self-contained example mod showing how to build a modular surface whose pattern flows seamlessly across adjacent tiles instead of repeating on each piece. It adds two buildable decorative stone tiles (**Tiled Flagstone (Control)** and **Seamless Flagstone (World-Space)**) under **Decorations → Seamless Road** so you can place both side by side and compare:

- **`M_SeamlessRoad`** — Opaque PBR master material with `bUsedWithInstancedStaticMeshes = true`.
  - Switches between per-tile UVs (`UseWorldSpace = 0.0`) and continuous world-space coordinates (`UseWorldSpace = 1.0`, derived from `AbsoluteWorldPosition` scaled by `StoneScale`).
  - Uses a portable `Custom` HLSL node (`FlagstoneVoronoi`) to generate irregular Voronoi flagstones with analytical bevel normals, crevice-masked dirt and moss, and per-stone albedo/roughness variation — all continuous across tile seams when `UseWorldSpace = 1.0`.
  - Reads `GlobalHeat` and `ThermalVision` from `MP_TerrainMetaDataParameters` for winter snow accumulation and thermal-vision overlay, with a `SnowPreviewOverride` parameter (`-1.0` = automatic from `GlobalHeat`) for Material Editor previewing.
- **`MI_SeamlessRoad_Control`** (`UseWorldSpace = 0.0`) and **`MI_SeamlessRoad_Mossy`** (`UseWorldSpace = 1.0`) — Material Instances with identical weathering parameters so `UseWorldSpace` is the only difference.
- **`BP_SeamlessRoad_Control`**, **`BP_SeamlessRoad_Mossy`** — Flat `GridActor` slabs using `/Engine/BasicShapes/Cube` (no external textures or meshes required).
- **`BP_Startup`** — Registers both tiles in `GridActors`, `BuildingIcons`, and the `toolbar_decor` toolbar.
- **`PAL_SeamlessRoad`** — Primary Asset Label (Chunk `24`, Always Cook, Label Assets in My Directory).
