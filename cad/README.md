# Bitcoin Terminal — 3D CAD Enclosure & Angled Desk Stand

Parametric FreeCAD 1.0 enclosure family and low-profile open-frame matte-black desk stand for the **Waveshare ESP32-P4-WiFi6-Touch-LCD-4.3** running **Bitcoin Terminal**.

Inspired by the sleek low-profile open-frame silhouette of modern desk Bitcoin terminals, engineered for **1:1 fit** with **Sandmann's Printables #1828647** 18.0 mm case **plus adaptive thickness support (`13–24 mm`)** via tool-free slide-in spacers.

---

## Attribution & License

- **Reference 18.0 mm case (`cad/reference/KernWaveshare4.3.3mf`, `sandmann_case_cover.stl`)**:
  **@Sandmann_2653173** — *Waveshare ESP32-P4-WiFi6-Touch-LCD-4.3 Case* ([Printables #1828647](https://www.printables.com/model/1828647)), licensed under **GPLv3**.
  Both original Printables variants (Cylinder Screw Head & Tapered Screw Head) share the exact same outer dimensions (`117.0 × 69.0 × 18.0 mm`).
- **Stand, spacers, companion cases (`case_slim_14mm`, `case_battery_22mm`), and FreeCAD source**: Released for the Bitcoin Terminal project under **GPLv3** to maintain compatibility with the Sandmann reference enclosure.

---

## Folder Structure

```text
cad/
├── reference/
│   ├── KernWaveshare4.3.3mf            # Original Sandmann Printables #1828647 archive
│   ├── sandmann_case_cover.stl         # Extracted raw mesh (69 × 117 × 18 mm)
│   └── sandmann_measurements.json      # Measured wall, cutout, boss, and pocket specs
├── src/
│   ├── build_bitcoin_terminal.py       # Parametric FreeCAD 1.0 generator (all PARAMS at top)
│   └── bitcoin_terminal.FCStd          # Native FreeCAD 1.0 project (editable)
├── exports/
│   ├── stl/
│   │   ├── bitcoin_terminal_stand.stl          # Open-frame angled desk stand (18° tilt)
│   │   ├── stand_spacer_sandmann_18mm.stl      # 6.0 mm spacer for Sandmann 18.0 mm case
│   │   ├── stand_spacer_slim_14mm.stl          # 10.0 mm spacer for 14.0 mm slim case
│   │   ├── sandmann_case_cover.stl             # Print-oriented Sandmann 18.0 mm cover
│   │   ├── case_slim_14mm.stl                  # Companion 14.0 mm slim USB-only cover
│   │   └── case_battery_22mm.stl               # Companion 22.0 mm deep battery cover
│   ├── step/                                   # Exact B-Rep STEP files for all 5 parts
│   ├── 3mf/
│   │   └── bitcoin_terminal_stand_kit.3mf      # Multi-body print plate (Stand + both spacers)
│   ├── web/
│   │   ├── bitcoin_terminal_assembly.glb       # Web-optimized assembled 3D showcase (<40k tris)
│   │   ├── bitcoin_terminal_stand.stl          # Web fallback STL (Y-up, +Z front)
│   │   ├── bitcoin_terminal_case.stl           # Web fallback STL (Y-up, +Z front)
│   │   └── screen_placement.json               # Exact 4.3" LCD plane center/size/normal/euler
│   └── json/
│       ├── cad_manifest.json                   # FreeCAD bounding boxes, volumes & params
│       └── verification_results.json           # Automated trimesh collision & clearance report
├── renders/                                    # Multi-angle inspection PNGs
├── verify_geometry.py                          # Automated watertightness & collision test suite
├── package_exports.py                          # Packages 3MF kit, web GLB, and screen JSON
├── render_views.py                             # Generates studio-lit PNG inspection renders
└── verification_report.md                      # Detailed tolerance & clearance test summary
```

---

## Measured Reference Geometry (Sandmann 18.0 mm Case — Landscape)

Viewer looking straight at the display (`LX = 0..117` left→right, `LY = 0..69` bottom→top, `LZ = 0..18` back→front):

| Feature | Exact Measurement |
|---|---|
| Outer envelope | `117.0 × 69.0 × 18.0 mm` |
| Vertical corner fillet | `R = 1.7 mm` |
| Back exterior chamfer | `1.5 mm × 45°` |
| Front glass pocket | `114.70 × 67.10 × 1.30 mm` (for `114.4 × 66.8 mm` board/glass) |
| Active display area (800×480) | `93.60 × 56.16 mm` (bottom lit pixel ≈ `6.27 mm` above `LY=0`) |
| Bottom long edge (`LY = 0`) | **100% clean & flat** (no cutouts) |
| Left short edge (`LX = 0`) | **100% clean & flat** (no cutouts) |
| Right short edge (`LX = 117`) | Dual USB-C at `LY = 26.30` & `43.20`, `9.80 mm` behind glass (`10.4 × 5.0` throat, `14.4 × 9.0` chamfer) |
| Top long edge (`LY = 69`) | 3× buttons Ø`4.8 mm` (`LX = 32.10, 40.45, 48.80`) + microSD `16.6 × 4.4 mm` (`LX = 61.10`), `8.70 mm` behind glass |
| Screw bosses (rear) | 4× Ø6.0 boss / Ø2.8 bore / Ø6.2 countersink, **`92.0 × 50.0 mm` pattern** (`(14.35, 9.50), (14.35, 59.50), (106.35, 9.50), (106.35, 59.50)`), boss top `12.50 mm` behind glass |
| Rear flared cutout | `(14.00, 34.50)`, Ø`8.5 mm` bore → Ø`16.5 mm` outer cone |

---

## Adaptive Thickness Support (`13–24 mm`)

The desk stand features a **24.5 mm deep** tilted pocket (`18.0°` recline) with a fixed rear backrest (`w = 24.5 mm`), **5 support-free vertical acoustic vent slots**, **2 recessed vertical spacer channels**, and a **5.0 mm low front retaining lip** (`1.27 mm` safety margin below the active `56.16 mm` LCD area — zero touchscreen obstruction).

| Case Variant | Thickness | Recommended Spacer | Effective Slot | Front Play |
|---|---|---|---|---|
| `case_slim_14mm` (USB-only) | `14.0 mm` | `stand_spacer_slim_14mm` (`10.0 mm`) | `14.5 mm` | `0.5 mm` |
| **Sandmann Original** (602030 LiPo) | **`18.0 mm`** | **`stand_spacer_sandmann_18mm` (`6.0 mm`)** | **`18.5 mm`** | **`0.5 mm`** |
| `case_battery_22mm` (Large LiPo) | `22.0 mm` | *None* | `24.5 mm` | `2.5 mm` |
| Any third-party `13–24 mm` case | `13–24 mm` | None or closest spacer | `14.5 / 18.5 / 24.5 mm` | Smooth drop-in |

All spacers drop in from the top of the backrest along dual `5.6 mm` tongues mating into `6.0 × 1.2 mm` recessed channels (`0.2 mm/side` FDM sliding clearance), with a top-center finger notch for effortless swapping.

---

## 3D Printing Guide (Support-Free FDM)

| Setting | Recommendation |
|---|---|
| Material | **Matte Black PLA** (Bambu PLA Matte Charcoal / Prusament Jet Black) or **Matte PETG** |
| Nozzle | `0.4 mm` |
| Layer height | `0.16 mm` (best chamfer/bevel smoothness) or `0.20 mm` |
| Perimeters / walls | `3–4 walls` (rigid backrest & crisp lip) |
| Infill | `15–20% Gyroid` |
| Supports | **None required** (all overhangs ≤ 45°; rear vents are vertical rounded slots; front lip slopes smoothly) |
| Print orientation | **Stand**: flat on bottom base (`Z = 0`) · **Spacers**: flat on front face (`Z = 0`, guide tongues pointing up) · **Cases**: flat on back exterior (`Z = 0`) |
| Multi-body plate | Open `exports/3mf/bitcoin_terminal_stand_kit.3mf` directly in Bambu Studio / OrcaSlicer / PrusaSlicer |

Estimated filament weight (20% gyroid):
- Desk stand (`88–91 cm³`): ~**110 g** PLA (with matte hollow infill ~**55–70 g**!)
- 18 mm spacer (`21.5 cm³`): ~**14 g**
- 14 mm spacer (`35.6 cm³`): ~**22 g**

---

## Bill of Materials (BOM)

| Item | Qty | Spec / Notes |
|---|---|---|
| Mainboard + Display | 1 | **Waveshare ESP32-P4-WiFi6-Touch-LCD-4.3** (480×800 IPS capacitive touch) |
| Mounting Screws | 4 | **M2.5 × 5 mm** countersunk or socket-head screws (per Sandmann Printables #1828647) |
| Non-Slip Rubber Feet *(optional)* | 4 | Self-adhesive **Ø8 mm × 2 mm** silicone/rubber pads (recess pockets are Ø`8.4 × 0.8 mm` at `(±54, 11)` & `(±46, 67)`) |
| LiPo Battery — 18 mm case *(optional)* | 1 | **602030** LiPo (per Sandmann's original enclosure) |
| LiPo Battery — 22 mm case *(optional)* | 1 | Larger 1S LiPo up to ~`100 × 55 × 7 mm` (e.g. **605080** / **505060**, 2000–3000 mAh) |
| Power Cable | 1 | Straight **or** 90° right-angle braided USB-C cable (`3.5–4.2 mm` Ø clips into underside right-to-rear-center `5.2 × 4.6 mm` arch tunnel!) |

---

## Minimalist stand alternatives

Two simpler one-piece stands, for comparison with the current one (`renders/stand_variants.png`, `renders/stand_directions.png`):

| | `stand_block` | `stand_fold` |
|---|---|---|
| Shape | Flat slab with a tilted slot, straight front, half-round rear | One folded strip, open at both sides |
| Size | `117 x 66 x 14.5 mm` | `84 x 78.3 x 31.4 mm` |
| Solid volume | `68 cm3` | `46 cm3` |
| Print | Flat, no support | On its side (STL is already turned), no support |

- Both hold the 18 mm Sandmann case at 18 deg, without spacers. For another case thickness change `case_t` and rebuild.
- The device fits with the buttons on top or at the bottom. A pocket in the slot floor keeps the buttons and microSD free. With the buttons at the bottom, turn the picture with the firmware setting `rotate_180`; the buttons cannot be reached while the device is docked.
- The rear of `stand_block` is a half circle over the full width, so the device can stand closer to a room corner: about 100 mm from the front edge to the corner instead of 121 mm, now limited by the device itself. `block_round_rear = False` builds the earlier rectangular shape.
- `stand_block` hides the USB-C cable (`renders/stand_block_cable.png`): a channel in the underside runs from a mouth on each side to one exit in the rear centre, so it works in both directions. Press the cable in from below; nibs hold cables of about 3.7 to 4.5 mm. Use a plug that is angled to the side (leg along the wide side of the plug).
- Without a stand the device lies flat on its back (`renders/device_flat.png`).

```powershell
& "C:\Program Files\FreeCAD 1.0\bin\freecadcmd.exe" "cad\src\build_minimal_stands.py"
python "cad\verify_minimal_stands.py"
```

---

## Regenerating from Parametric Source

```powershell
# 1. Regenerate .FCStd, STLs, STEPs, and cad_manifest.json in FreeCAD 1.0
& "C:\Program Files\FreeCAD 1.0\bin\freecadcmd.exe" "cad\src\build_bitcoin_terminal.py"

# 2. Package print-oriented Sandmann STL, 3MF kit, web GLB, and screen_placement.json
python "cad\package_exports.py"

# 3. Run automated watertightness, collision, USB-C, and screen-lip tests
python "cad\verify_geometry.py"

# 4. Render multi-angle studio PNG inspection views
python "cad\render_views.py"
```

> **The website uses `exports/web/bitcoin_terminal_block.glb`** (device in the block stand), built with `blender -b -P cad/export_web_block.py`.
>
> **Modular 2-group GLB with the adjustable stand**: Load `exports/web/bitcoin_terminal_assembly.glb` (Y-up, `+Z` facing viewer, desk at `Y = 0`, units in `mm`, baked smooth `NORMAL` attributes on 13/13 meshes). Top-level parent nodes: **`DockGroup`** (`Stand`, `Spacer`) and **`HandheldGroup`** (`Case`, `Bezel`, `Screen`, `Buttons`, `USBCPorts`, `USBCTongues`, `USBCPins`, `MicroSD`, `MicroSDSlot`, `RearHardware`, `RearMesh`). Animate `HandheldGroup` along `lift_axis` (`[0, 0.951057, -0.309017]`, `42 mm`) from `exports/web/screen_placement.json` to demonstrate smooth portable dock extraction!
