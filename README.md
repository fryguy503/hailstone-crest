# Hailstone Crest

Crest is now built into Hailstone. In Modern, open **EQ → UI Managers → Nameplate Manager** to configure your nameplates.

If you installed Crest through **Add-ons**, choose **Review add-ons** at login or open **Add-ons → My add-ons**. Select **Remove** and confirm to uninstall Crest, or choose **Keep add-on** to keep it without another reminder for this reason. Your saved Crest settings stay available for the built-in manager to import.

Crest 0.3.4 stays inactive when the built-in manager is available. On older clients with Crest already installed, type `/crest` to open its settings. The rest of this guide describes the standalone add-on.

The archived Lua release is available as `v0.3.0-preview.4` for Hailstone builds that support it.

## Complete visual themes

The included visual designs change frames, fills, label placement, target decorations, indicators and cast layout together:

| Theme | Appearance |
|---|---|
| Default | Balanced solid frame, names above, resources and casts grouped together |
| Bare | Thin unframed strips, names below, side indicators, detached cast bar |
| Inset | Square boxed bars, inset names, health on the right, target chevrons |
| Forged | Raised metal bevels, glossy fills, side indicators, target brackets |
| Glass | Rounded glass frames, inset names, lower indicators, detached casts |
| Runic | Angular ornamental frame, segmented fills, side sigils and chevrons |
| Split | Lightweight health strip, narrower separate cast bar and side indicators |
| Tactical | Segmented dashboard bars, inset labels, lower indicators and brackets |

Tank, Healer, Large, Cast Focus, Raid and Classic Names provide six additional role-oriented setups. The fourteen examples are also included as `.crest` profile files.

## Controls

- **Click plates to target** starts enabled. A real left click selects the displayed unit; dragging, open UI windows, cursor items and invalid/deleted units keep their normal input protections. Right clicks do not attack or activate the unit through Crest.
- **Show plates through walls** starts disabled. When enabled, it permits displaying and manually selecting otherwise occluded plates. Invisible/hidden actors, host name switches, distance/frustum limits and the server's spell/action rules still apply.
- Every color has a visible swatch. Click it for a hue wheel, RGB inputs, hexadecimal entry and quick colors. Changes are visible immediately.
- Under **Indicators**, set **Concealment display** to **Parentheses + tags** (default), **Parentheses only**, **Tags**, **Name suffix**, or **Off**. Tags use the configured indicator placement and scale. **Parentheses only** displays names such as `(Crypt Guardian)` for any known type of concealment.
- Under **Text**, enable **Color name and level by con** to use the actor's consider color for those labels. Set **Level position** to **below** to place the level directly under the health bar.
- Settings cover per-unit appearances, combat/rest/target styling, health/mana/endurance, cast timing, known auras, numeric/shared marks, low-health and aggro emphasis, bounded stacking, a personal resource window, literal name rules and profile import/export.

Settings are kept separately per server, world, and character. Up to sixteen named profiles and sixty-four ordered literal name rules are supported. Profile imports contain bounded data. In crowded frames, Crest prioritizes the target and nearer plates within the native canvas drawing budget.

## Managed add-on behavior

Crest installs as a managed add-on with an **Enabled** switch in **Add-ons → My add-ons**. The DLL handles packet observations, world-plate geometry, rendering and stacking. Modern and Gamepad use the bundled settings panel. Hailstone supplies filtered world anchors, clipping, depth and guarded manual input.

Disabling/removing the managed add-on removes its presentation hooks and hit areas. Updating it preserves the activation choice. Capability ceilings and server policy still apply. Release publication is separate from source development and local packaging.

`/crest` opens settings. `/crest on`, `off`, `toggle`, `save`, `status` and `help` are optional shortcuts. Turning replacement off restores ordinary captions.

## Supplied data and safety

Remote HP is normally a percentage. Actual HP is shown only for yourself. Resource bars use the host's known self/group values, supplemented by exact received updates for current group/extended-target actors. Unknown values remain hidden; a legitimate zero remains visible. Supplemental resource observations clear when tracking scope, entity identity or actor lifetime ends.

On **Bastion - Production** through `login.bastiongame.com`, Crest can display server-provided concealment detection, pacify, mez and shared marker symbols. Status expires after five seconds without a complete refresh. Shared marks follow the server's group and raid scopes. Hailstone's standard nameplate features are available across servers.

`INV` means regular invisibility, `IVU` means invisibility to undead, and `INV+IVU` means both. `HID` indicates observed concealment with no known matching type. Crest can read the exact types from a compatible server's NPC snapshots or from effects Hailstone knows for your character and current target. Host visibility rules determine which actors have plates.

All packet handlers observe only. Crest sends no custom packets, does not automate combat, and writes no game assets. Manual targeting uses the normal host target path. Cast bars do not claim interruptibility, and aura badges show only known self/current-target buffs. Missing local spell art uses a vector fallback.

The declared capabilities are `read,commands,ui,extend,packets`. `packets` is optional at runtime: if denied, host-known bars still work while supplemental hints/pools remain unavailable. No action, movement, automatic-targeting, chat-send, network or login capability is requested.

## Authoring and validation

See the [native guide](native/README.md) for the DLL build, native tests and packaging commands.

To build the archived Lua edition from source, use Hailstone’s official packager:

```powershell
python tools/package.py --client-source <compatible-hailstone-source> --lua lua
```

The package is a managed Lua add-on (`autoload 1`) using the reusable `hailstone.nameplates` service. It submits generic drawing primitives; the host contains no Crest bar, skin, preset or stacking recipes. Output goes into `release/0.3.0-preview.4/` so earlier previews remain separate. `tools/verify_package.py` verifies the add-on archive and source bytes without a client bundle.

The optional `tools/preview.cpp` evaluates the actual shipped presets through Crest’s engine and renderer with Lua and Dear ImGui, then writes an offline comparison image. It uses no private client headers or client engine library.

Run the Lua checks with `tools/test.ps1 -Lua <lua.exe>`. See [validation details](docs/VALIDATION.md) for exact checks, external-fixture limitations, and live acceptance still pending. No push or release publication is performed by these tools.
