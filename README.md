# Tornado

**0.2.13 · Windows x64** · [Download the ready-to-play ZIP](https://github.com/s14t3r/Tornado/releases/download/v0.2.13/Tornado-v0.2.13-win64.zip)

A controllable tornado for **GTA VI story mode** on Windows with VODKA and
ViceHook. Place the funnel where you're looking, leave it in one spot or
have it follow you. Choose whether it lifts pedestrians, vehicles and loose
objects. The game supplies the smoke, clouds, dust, lighting and thunder.

**Quick start** — Face an open stretch of road, press **L1 / LB + D-pad Right**
and enable **Tornado active**. The funnel starts 75 m ahead. Turn off
**Follow player** to walk around it, or choose **Place ahead** to move it
into view again.

## Installation

1. Install [ViceHook](https://github.com/0x000NULL/vicehook) 0.26.0 or newer
   with Lua API 2. Use `ViceLua.asi` for Kerosene or a setup without a menu.
   ViceMenu includes its own Lua host.
2. Download the **win64.zip** file from [Releases](https://github.com/s14t3r/Tornado/releases/latest).
   Extract it into the game root. Merge its `mods`
   folder with the existing one. If building from source, copy the three
   files into the same layout.
3. Start story mode. If the game is already running, the default **Insert**
   shortcut reloads all ViceHook plugins. Give the physics bridge a few
   seconds to connect.

```text
mods/
├── TornadoPhysics.asi
└── scripts/
    └── tornado/
        ├── main.lua
        └── manifest.ini
```

Keep the plugin and both script files on the same version. To uninstall,
turn off the tornado, exit the game and remove the three files above.
Settings are kept separately in `store.json` in the script directory.

## Controls

| Input | Action |
| --- | --- |
| L1 / LB + D-pad Right | Open or close Tornado controls |
| D-pad and Cross / A | Navigate the controls and change settings |
| Circle / B | Close the window |
| F13 | Toggle the tornado |
| F14 | Toggle follow mode |
| F15 / F16 / F17 | Toggle lift for pedestrians / vehicles / objects |
| Arrow keys | Move the funnel or adjust its offset while following |
| Page Up / Page Down | Raise the base up to 30 m or lower it back to the ground |
| Q / E | Cycle through Calm breeze, Storm and Tornado |

The arrow keys and height shortcuts work with the menus closed. Follow
mode keeps the original bearing as you turn the camera. Set **Distance**
to 0 m to center the funnel on the player, or move it up to 150 m away.

| Setting | Range | What changes |
| --- | --- | --- |
| Size | 0.5–3× | Funnel width, visible height and lift radius |
| Height | 0.8–3× | Visible height independently of the lift radius |
| Thickness | 0.7–2× | Smoke coverage at the same emitter count |
| Bright lightning | On / off | Flash duration and local illumination |
| Car deformation | 1–64× | Collision deformation on lifted vehicles, default 18× |

## What to expect

- The tornado skips the player, the player's vehicle, pedestrians inside
  vehicles and mission entities. If **Magneto** is installed, Tornado also
  skips its held targets, including groups of up to 32.
- Vehicle damage depends on the model and impact. Tornado resets its
  deformation multiplier to 1× on release and leaves existing dents in
  place. This can replace another mod's multiplier. Magneto takes control
  of the multiplier when it picks up a vehicle.
- The mod checks the selected weather every 250 ms and reapplies it if
  another script changes it. Turn the tornado off to restore the previous
  weather and return wind and rain to game control.
- The funnel uses 72 reusable particle emitters. Thirty form the core, 27
  spiral around it, 12 add ground smoke and dust, and three form the cloud
  cap. If a cloud or factory smoke effect fails to start, the mod tries
  another smoke effect.

## Troubleshooting

**Waiting for physics bridge** — Check that `TornadoPhysics.asi` sits beside
`ViceHook.dll` in `mods` and matches the Lua version. After loading into
story mode, check `ViceHook.log` for `TornadoPhysics` startup and
`world pools ready`. The tornado stays off if the bridge cannot scan the world.

**Funnel out of view or above the road** — Face the desired location and
select **Place ahead**. Hold **Page Down** to remove any manual height offset.
If effects are missing, check the startup emitter counts in `ViceHook.log`.
The log also reports scan, lift and visual timings every ten seconds while active.

## Build and test

Use the **x64 Native Tools Command Prompt for Visual Studio** with the
C++ workload and Windows SDK installed. Put CMake 3.21 or newer and Ninja
on `PATH`. Set `VICEHOOK_SDK` to the extracted SDK directory containing
`inc`, `lib` and `sim`. This project was built with ViceHook SDK 0.27.1.

Run these commands from the repository root, replacing the example path.

```bat
set "VICEHOOK_SDK=C:\path\to\ViceHook\SDK"
Build.cmd
build-ninja\vhsim\PhysicsProtocolTest.exe
cmake --install build-ninja --prefix stage
```

Copy the resulting `stage\mods` folder to the game root.
The game plugin is `build-ninja\TornadoPhysics.asi`. Keep the simulator's
`vhsim\ViceHook.dll` in the build directory. It is a test double.

The Lua tests need Python and [Lupa](https://pypi.org/project/lupa/) with
Lua 5.4 support.

```bat
python -m pip install lupa
python test_lua.py
```

The tests cover bridge messages, placement, controls, weather restoration,
Magneto handoff, particle spacing and lift velocities. Check appearance,
weather stability and frame rate in the game.
