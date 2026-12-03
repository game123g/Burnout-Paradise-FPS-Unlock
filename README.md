# Burnout Paradise FPS Unlock

A lightweight `dinput8.dll` wrapper that unlocks frame rates up to **120 FPS** in **Burnout Paradise: The Ultimate Box (`v1.1.0.0`)** while correcting high-speed vehicle handling for frame rates above 60 FPS.

This project is designed for the Steam version of Burnout Paradise (`v1.1.0.0`).

This project was made with assistance from Google Gemini.

---

## Installation

1. Place `dinput8.dll` and `dinput8.ini` into your **Burnout Paradise** root directory (in the same folder as `BurnoutParadise.exe`).

### Linux (Wine and Proton)
Set Wine or Proton to load the local `dinput8.dll` wrapper before falling back to the built-in library:

* **Wine:**
  ```bash
  WINEDLLOVERRIDES="dinput8=n,b" wine BurnoutParadise.exe
  ```
* **Steam (Proton) Launch Options:**
  ```bash
  WINEDLLOVERRIDES="dinput8=n,b" %command%
  ```

---

## Configuration (`dinput8.ini`)

```ini
[Settings]
FPSLimit=120
VSync=1
```

| Key | Accepted Values | Description |
| :--- | :--- | :--- |
| `FPSLimit` | `60` - `120` | Target maximum frame rate (default: `120`). |
| `VSync` | `0` or `1` | `1` enables `D3DPRESENT_INTERVAL_ONE` (VSync); `0` enables `D3DPRESENT_INTERVAL_IMMEDIATE`. |

---

## Technical Overview of Applied Patches

All patches are applied dynamically in memory at startup targeting **BurnoutParadise.exe `v1.1.0.0`**:

1. **QPC Spin-Wait Frame Limiter Bypass** (`RVA 0x43A1DC` in `fcn.0083a1b0`)
   Changes a conditional jump (`jne`, `0x75`) to an unconditional jump (`jmp`, `0xEB`) so the engine skips its built-in 60 FPS `QueryPerformanceCounter` spin-wait loop, unlocking frame rates above 60 FPS up to the configured limit (`60` to `120` FPS).

2. **Initial Engine Target FPS Constant** (`RVA 0x11A468 + 6`)
   Replaces the hardcoded `60` (`0x3C`) target frame rate value written into the engine subsystem structure during startup with the active monitor refresh rate.

3. **DirectX 9 Display Mode and VSync Refresh Rate Checks** (`RVA 0x3CD1E2 + 2`, `RVA 0x13E1A0 + 2`, `RVA 0x1403B5 + 2`)
   Replaces hardcoded `60 Hz` (`0x3C`) comparisons in the display mode enumerator, `CreateDevice`, and `ResetDevice` routines with the monitor refresh rate so fullscreen mode and VSync lock to the display's native refresh rate container (such as `120 Hz`) instead of falling back to `60 Hz`.

4. **Main Loop Frame Pacing and Variable Delta-Time Synchronization** (`RVA 0x65D36C` in `.rdata` and `RVA 0x11AADA` calling `fcn.0083a1b0`)
   Grants write access to the shared frame delta-time float constant in `.rdata` and hooks the single main-loop frame tick call site synchronously without background threads. Enforces a 1 ms resolution software frame limiter when VSync is disabled or the monitor refresh rate exceeds `FPSLimit`, and updates both the shared delta-time slot and the primary world clock slot (`offset 0x9F72EC`) with the true measured frame time every frame—keeping menus, UI animations, and world speed at `1.0x` across variable frame rates and consecutive launches.

5. **Physics World Time-Scale Monitor** (`RVA 0x289410` calling `fcn.00689f30`)
   Hooks a single call site inside the physics pipeline to capture pointers to the physics world time-scale slot (`offset 0x4FCA0`) and the Showtime time-scale slot (`offset 0x4FC88`), allowing the player physics gate to detect active slow-motion events.

6. **Player Vehicle Physics Update Gate with Low-Speed, Bike, and Slow-Motion Pass-Through** (`RVA 0x2896CF` calling `fcn.00695c30` at `RVA 0x295C30`)
   Intercepts the player vehicle handling and dynamics solver call using a 60 Hz QPC accumulator during high-speed car driving (stepping 60 times per second with an exact `1/60s` timestep to correct high-speed steering, drifting, and counter-steering at frame rates above 60 FPS without speed-sensitive steering overdamping). Reads the 3D linear velocity vector from the primary wheel/body struct (`[pPlayerCar + 0x17DA0] + 0x50`) and passes frames through natively below `15.0 m/s` (`speedSq < 225.0f`, ~33.5 mph / 54 km/h) with an accumulator reset to avoid a slight visual blur during initial acceleration (caused by camera/chassis offset from the 60 Hz step), while also passing through natively for:
   * **Motorbikes** (verified via front wheel vtable pointer at `offset 0x17DA0` against `RVA 0x69C2C0`)
   * **Showtime launch triggers** (`offset 0x35FA5`)
   * **Active slow-motion events** (`timeScale < 1.0`)

7. **DirectX 9 Presentation Parameters Interceptor** (`RVA 0x3CE177` and `RVA 0x547F31` calling `fcn.00947b70`)
   Hooks the `D3DPRESENT_PARAMETERS` builder to enforce the monitor's native refresh rate and configure VSync (`D3DPRESENT_INTERVAL_ONE` vs. `D3DPRESENT_INTERVAL_IMMEDIATE`) from `dinput8.ini` whenever the device is created or reset.

---

## Building from Source (Arch Linux and MinGW-w64)

### 1. Install Dependencies
```bash
sudo pacman -S mingw-w64-gcc mingw-w64-crt mingw-w64-headers mingw-w64-winpthreads mingw-w64-binutils
```

### 2. Compile `dinput8.dll`
```bash
i686-w64-mingw32-g++ -shared -O2 -Wall -Wextra -masm=intel -Wl,--enable-stdcall-fixup -static -static-libgcc -static-libstdc++ dinput8.cpp dinput8.def -o dinput8.dll -ld3d9 -lgdi32 -luser32 -lwinmm
```
