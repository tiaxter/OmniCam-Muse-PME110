# OmniCam Muse (PME110 port)

[中文](README.md) | **English**

**A camera enhancement module for the OPPO Find X9s Pro (PME110, Dimensity 9500).** Ported from the upstream Find X9 Ultra (PMA110) version; the current version is Muse 4.4.4-pme110, for camera app 7.006.121.

Muse reaches deep into the stock HAL, camera framework and imaging pipeline: it reworks image quality, colour and interaction logic, and brings back the modes and colour-grading assets that model-based policies had split apart.

Muse consists of a KernelSU module and an LSPosed settings app: the module bind-mounts over the camera configuration and resources under `/odm`, while hooks and native libraries work inside the Camera and Gallery processes. Disabling the module restores everything.

## Features

### Image quality

- **Natural photo mode**: disable AI detail enhancement (text and textures are no longer redrawn by the network, and hair sharpening is disabled with it), disable local contrast enhancement (LCE), and add extra softening; each has its own switch. Softening does not apply to Master or Ricoh mode.
- **25MP output**: relaxes the light, ISO, temperature and motion conditions for the 25MP auto-switch. Together with "Hi-Res priority" in the camera settings, it makes 25MP output trigger noticeably more often.
- **Hasselblad Hi-Res 200MP**: removes the face detection gate. Scenes without a large face also use the true 200M full-pixel readout; the other conditions (1.0×, good light, HDR off) stay stock.

### Master colour

Eight colour families, which can be blended into the stock master colour or replace it entirely.

| Family | Contents |
|---|---|
| OPPO | Stock master colour; choose Find X9 Ultra, Find X8 Ultra or Find X7 Ultra |
| Basic | Scene colour calibrated with Adobe Standard, then a single transfer curve: Standard, Passthrough, Rec.709, Gamma |
| HNCS | Hasselblad Natural Colour; colour mapping and tone curve are each set to "Standard" or "Reproduction" |
| Lumix | 15 photo styles of the Panasonic S9, including L.ClassicNeo, 709 Like, Cinelike D2 / V2, Flat and several monochromes |
| Film | 20 Spektrafilm stocks: negatives pair with 8 papers or print films, reversal stocks are scanned directly, CMY densities are adjustable separately |
| Canon | EOS R5 Standard, Portrait, Landscape, Neutral, Faithful, Monochrome |
| Darktable | Sigmoid, Filmic and AgX tone mapping, with adjustable black and white points, toe, shoulder, contrast and hue preservation |
| Leica M9 | Leica M9 colour matrix and tone rendering |

- **Blend mode**: tone and colour are each mixed into the stock look by weight; **Replace mode**: the stock look is fully replaced.
- **Exposure alignment**: aligns the exposure of the chosen colour to the stock master mode by middle grey, midtones, highlights or white point.

### Additions to the Master mode effects bar

- **Grain**: strength and size are adjusted on two independent scales, with the same interaction as colour temperature and tint in Pro mode. Available on every filter, including "Standard" which has no LUT; values are saved per filter.
- **Contrast**: -100 to 100, using the Ricoh GR contrast curve, applied before the stock tone.

### Master filters

- **Extra filters**: legacy classics, Leica, Fuji, Ricoh and film simulations.
- **List management**: long press and drag to reorder, show or hide as you like; presets of hidden filters keep working.
- **Sync across modes**: Photo, Portrait and Hasselblad Hi-Res share the order and visibility of the master filters.
- **Special effects**: Neon applies CineStill 800T style halation and grain, Wakō applies Portra highlight bloom.
- **Import and backup**: batch import of Rec.709 `.cube` LUTs; the configuration can be backed up and restored.

### Optical simulation

- **Physical soft light for Master mode**: each of the three soft light levels is replaced by an optical simulation of a real filter: HDF for weak, 1/4 Black Mist for medium, White Mist for strong. Scattering is computed on scene light, so highlight bloom matches the physical filter. "Disable contrast enhancement" skips HDRTransform's local detail fusion when a replaced soft light level is in use; it is off by default.
- **Physical film for Wakō**: simulates Portra 400's emulsion scatter, halation and edge effects from Kodak's measured sharpness; applied to saved photos.

### Modes

- **Ricoh GR**: ported from the realme GT8, with tone, focal length bar, snap focus, and camera and gallery watermarks; adds the GR shutter sound and long exposure cue; the GR watermark can be turned off separately; the mode position can be moved by long press and drag.
- **POP retro**: ported from the Reno16, switchable between SDR (brighter, with a CCD flavour) and Ultra HDR; can output medium resolution in good light, and keeps the original size when faces are in frame.
- **X10 series**: colour palette, plus the Clear and Amber filters.
- **Hasselblad Hi-Res**: adds the filter, palette and soft light entries.
- **XPAN**: photos can be saved as live photos that play a negative developing animation with the stock XPAN shutter sound; the large and small viewfinder masks and the developing animation can each be turned off; the XPAN watermark appears only in XPAN mode.
- **Tilt-shift mode**.

### Video

- **4K / 60fps filters**: normal video keeps filters at 4K and 60fps instead of dropping to 1080p30.
- **Pro video ISZ**: unlocks in-sensor zoom (2× on the main camera, 6× on the telephoto), also with O-Log2.

### Gallery

- **Re-editing**: filters and palettes from camera shots can be edited again in Gallery, with Muse and master filters added to the Gallery filter list; the GR watermark can be edited on Ricoh mode photos.
- **Watermarks**: Hasselblad, LUMO and Ricoh watermarks are open to all photos, and photos without model information, such as screenshots, get this phone's name; Muse and imported filters show their own names on the watermark.
- **Batch watermark editing**: select several photos and open it from "More"; pick a style on the first one and it is applied to the rest in the background. You can leave Gallery, and a notification shows live progress; choosing "None" removes watermarks in batch.
- **Address link**: tap the address in the photo details to open the shooting location in a map app.

- **Quick filter strip**: swipe up or long press on the master card or palette entry to open the filter strip; only the centre item and 4 on each side are drawn as you scroll.

### Shooting habits

- **Shutter sound**: still plays in silent and vibrate modes, with a switch for each and its own volume.
- **Per-mode memory**: each mode remembers its own flash and live photo settings.
- **Quick launch key**: goes straight to a chosen mode, including ones missing from the stock quick launch list such as Master and GR, instead of the last used mode.
- **Model disguise**: the model name in the watermark and in the photo's EXIF can be replaced with a custom preset.

### Settings app

- **Injection status**: checks LSPosed, the KSU mount, camera and gallery injection and symbol matching one by one; the card turns green when all pass.
- **Instant effect**: any settings change stops the camera process in the background, so the new settings apply when you return to the camera.
- **Maintenance**: one-tap restart of Camera and Gallery; continuous system log recording, exported together with the camera log after you reproduce a problem.

- **Capture dumps**: enabled separately on the log page: RAW, ccmVec (floating-point RGB after stock WB/CCM and before gamma) and HDRTransform input/output dumps. Off by default; they take effect after the camera process restarts.

## Installation

Requires root (KernelSU) and LSPosed.

1. Build `OmniCam-Muse-<version>-KSU.zip` (see "Building").
2. Flash the module (ID `ricoh_pop_pme110`) in KernelSU Manager and reboot. The module bundles the settings app (package `local.jiege.camera`), which is installed during flashing.
3. Enable OmniCam Muse in LSPosed and tick **System Framework, Camera, Gallery** as its scope.
4. Force stop the camera and open it again.

The settings are in the OmniCam Muse app on the launcher, or on the module page in LSPosed. To revert, disable the module in KernelSU Manager and reboot; all mounts are removed with it.

## Building

Environment: Windows, JDK 17, Android SDK 37, NDK 29.0.14206865, CMake 3.22.1, Python (with numpy and pycryptodome), Git for Windows. Put `sdk.dir=…` in `local.properties` (ignored by git).

```powershell
$env:OMNICAM_PYTHON = 'python'
.\build.ps1
```

`build.ps1` runs, in order, the colour catalog check, the offline tests, the script syntax check and `assembleRelease`.

- **Signing**: if `port.keystore` (ignored by git) is in the root directory, or `OMNICAM_KEYSTORE` is set, the build reads `OMNICAM_STORE_PASSWORD`, `OMNICAM_KEY_ALIAS` and `OMNICAM_KEY_PASSWORD` to sign, and packages `OmniCam-Muse-<version>-KSU.zip`; otherwise it only produces an unsigned APK.
- **PME110**: `module/payload` and `module/system` hold the upstream Snapdragon (PMA110) files. Build the PME110 zip with `tools/build_pme110_module.py`, which takes `payload/` from an existing PME110 module: a release zip or the one installed on the phone (usage in the script).
- **Master grain on the PME110**: while the module is flashed, the phone's own `libAlgoInterface.so` is patched with `module/patches/libAlgoInterface.json` (generated by `tools/patch_grain_gate_mtk.py`). It only fits the library of camera 7.006.304; any other is left alone, and after a firmware update the factory library is used until the module is flashed again. Grain shows in the final photo, processed a few seconds after leaving the viewfinder or opening the thumbnail, not in the quick one.
- **GitHub Actions**: `.github/workflows/build.yml` builds the signed APK and the PME110 zip on every push and offers both as artifacts of the run. `payload/` comes from the public v4.4.4-pme110.20 release, pinned by SHA-256. Signing uses the repository secrets `OMNICAM_KEYSTORE_BASE64`, `OMNICAM_STORE_PASSWORD`, `OMNICAM_KEY_ALIAS` and `OMNICAM_KEY_PASSWORD`; without them a one-off test key is used, the files are named `-testkey`, and the APK cannot update an installed app.
- **GR LUTs**: `tools/make_gr_luts.py` computes look-alike Posi, Nega, BW and Hi BW LUTs from a formula with a few parameters (Posi and Nega fitted with the originals as the reference). The originals are not included; `tools/extract_gr_luts.py` extracts them from a firmware you downloaded. Do not publish them or a zip that contains them.
- Certificates and passwords are not committed. APKs signed with a different certificate cannot be installed over each other.

## Adapting to other models

You are welcome to use this project as a reference for other models. Many features, however, change low-level configuration: camera configuration under `/odm`, colour-grading and LUT resources, HAL decision nodes and native libraries. These are tied to the model and camera version and cannot be copied as they are. Before porting, read `docs/MODULE.md` for how each feature works and which files it touches, then check them one by one against the target model's own configuration.

## Layout

| Path | Contents |
|---|---|
| `app/` | Settings app and hooks: Java (`hook/*`), Kotlin (`ui/*`), C++ (`cpp/*`, master colour engine `master_*`, soft light `soft_light*`) |
| `module/` | KSU module: scripts, `payload/` configuration and resources, `system/odm/lib64/` libraries |
| `tools/` | Resource generation and offline tests: `mastercolor/` (master colour), `softlight/` (soft light weights), `symbols/` (obfuscated symbol fingerprints), `offline_tests/` |
| `tools/refs.py` | Location of reference material outside the repository (the root can be changed with `MUSE_REFS`) |
| `docs/` | `MODULE.md`: how each feature works and the files involved; `DEV_NOTES.md`: device operations and troubleshooting |

## Not verified

- Physical soft light "Disable contrast enhancement": on-device toggling after merging into the main line, saved photos at the different soft light levels, and mode switching.

- Quick launch key mode: cold start, warm start and restoring the remembered mode were verified only by simulating the key's intent with adb (`spruce_double_tap_launch_from_framework`); the modes were not verified one by one with the physical key.
- Log export: the system save dialog was not completed on a real device and the zip contents were not checked; the flow where "Restart camera" opens the app info page without root access is not verified.
- Exposure alignment: only LMTLut3 is used for stock (in reality the lux and colour temperature parameters select and blend among six tables); neutral grey ramp, main path, no lux blend; the HNCS intent / tone curve variants and x7u are not in the table; the aligned brightness was not checked by shooting on a real device.
- Find X8 Ultra master colour: uses the four stock X8U master LMTs directly (PKJ110 17.0.0.104), on the basis that the LMT input encoding (hybridraw built-in gamma) and ODT_Photo of the two phones are byte-for-byte identical; whether their CCM target gamut and metering grey point match was not checked. When mapping X8U's two colour temperature nodes (50 / 600) onto this phone's three, the middle node uses a blend weight of 0.591, with a maximum weight error of 0.23. X8U saved photos go through `processCVTM_master` while this phone uses the HDRT main path; downstream rendering differences are outside the scope of the port. Nothing was shot on the device.
- Display of the five bottom bar pages of the settings app (Home, Capture, Master colour, Master filters, More) on a real device: dark mode, status card colours, the newly drawn bottom bar icons.
- POP SDR style: whether saved photos match the old SDR version; the front SDR main image (the BasicTone input format after NOPing `0x24BE164`) and a regression of the rear sliders.
- Normal front photos (not POP) are unaffected by the POP decision guard; the same guard in the `unlock25mp` variant.
- Portrait and front palette with Ultra HDR off; the ordering when palette and filter are both enabled; regression of Night, Pro and Master modes.
- Regression of POP at all zoom levels (1x, 2x, 10x); whether the `rear_ultra_tele` full-size stream is used in POP.
- Gallery palette: saved results and HDR photos; output of the module filters in the Gallery filter list.
- Editing the Ricoh watermark in Gallery: editing and saving the watermark when opening a Ricoh mode photo directly in Gallery.
- Hasselblad, LUMO and Ricoh watermarks open to all photos in Gallery (`WatermarkSeriesUnlock`): the three series have appeared on the device for camera photos; not verified for photos without an EXIF model, such as screenshots: the watermark text after filling in this phone's manufacturer and marketing name, the parameter line of the Ricoh watermark on non-Ricoh photos (all-zero GRInfo), and saving.
- Batch watermark editing (`BatchWatermark`): adding a Hasselblad watermark to 3 photos was run on the device (the first is styled and saved in the foreground, then it returns to the home screen; the rest save on a private virtual display in about 5 s each, with a live notification showing progress and result). Batch removal by choosing ⊘ on the first photo was also run on the device (3 photos restored to the unwatermarked originals). Not verified: batches with the Ricoh GR and personalised frame styles; long batches of dozens of photos and locking the screen midway; the system-side allowance (`ActivityTaskSupervisor.isCallerAllowedToLaunchOnDisplay`) was verified only on this phone's ROM. With Gallery's default save mode, each photo is saved as a new file.
- Filter names on master watermarks: module and imported filters show their own names on saved watermarks and on watermarks after applying a custom preset.
- Tilt-shift: front camera and quick video capture; the interaction for adjusting the position and strength of the blur band.
- Opening a map from the address in Gallery details: the jump to Tencent Maps (not installed on the test phone); whether it opens directly when only one map app is installed.
- Colour Fx Blue (`master_fx_blue.h`): only the Post slot stage and offline tests exist (X9U DNG neutral development samples and their synthetic variants, rendered through a 64³ baked table); there is no entry in the adjustment bar yet and it was not run on the device; HLG is decoded to display-linear P3 with the ARIB standard curve.
- Two-scale master grain: neither the UI (expanding/collapsing the two scales, title positions, reset) nor the saved photos for each filter were verified on the device; the default size of 42 for 800T Neon comes from MasterNeonGlow; whether the preview follows the grain is not verified; the look when strength exceeds the stock value and the effective upper limit of the Meishe grain amount are not verified.
- Quick filter panel (`LegacyFilterPanel`): verified on the device in Master and Photo modes (open, select, shoot, tap outside to exit, sliding all 52 items to the end, frame rate); swipe up in landscape was only derived from the rotation math, portrait was verified on the device; this phone has no custom presets, so showing custom preset names and applying their parameters is not verified; other modes with a palette, such as Portrait, and the front camera are not verified; the behaviour with "Long press" and "Off" was only accepted by users.
- The target method of `SeamlessBlurGuard` matched uniquely only in an offline replay of camera 7.006.103; DexKit resolution was not run on a real device.
- Soft light (`soft_light.cpp`): test shots only in Master mode with the 1x main camera, under an indoor desk lamp and fluorescent light; zoom, other lenses, night point light sources and backlight were not tried; the preview texture is RGBA8 HLG and the pyramid uses RGBA16F, run only on this phone's GPU. Saved P010 is decoded as BT.601 full range (the meaning of `EMsYuvColorMatrix` 0 / `EMsYuvRange` 1 is inferred from the enum order). Conversion between HLG and scene light is done per channel with the neutral axis curve of the master pipeline; the colour part of the LMT and the chroma blend above lux 280 are not accounted for; the current HDF model (10% coverage, about 20% scattering, clipped light sources scattered and transmitted at 2.6 times true brightness, halo based on a 28 mm field of view) was only test shot in Master mode at 1x under an indoor desk lamp; the 2.6 was calibrated with a single desk lamp RAWMax (measured lower bound 1.8) and was not checked in clear daylight, night point light sources or backlight; light sources at the frame edge end up about 0.2–0.3 stops below the clipping point after vignetting, and the clipping test does not compensate for it. At 50 megapixels Black Mist takes about 4.5 s and HDF about 2.5 s, processed in the background. White Mist has not been run on the device.
- XPAN developing live photo: Gallery playback and editor position were checked only with the bordered watermark `hassel_style_xpan_1` and the burned-in style; the `videoDisplayRect` rewrite for other border styles, live photos without a watermark and landscape shooting are not verified.
- XPan viewfinder cleanup: the large and small viewfinders are told apart by the ratio of the mask frame's short side to the screen's short side (about 0.93 for large, 0.67 for small, threshold 0.8), tested only with the two portrait viewfinders of this phone; collapsing and thumbnail refresh with the developing animation turned off were not verified during burst shooting.

## Licence and credits

This project is released under [GPL-3.0](LICENSE). The Lumix, film, Canon, Darktable and other colour engines are based on [PhotonCamera](https://github.com/bjzhou/PhotonCamera); the film simulation comes from [Spektrafilm](https://github.com/andreavolpato/spektrafilm). For third-party sources and their licences, see [NOTICE.md](NOTICE.md).
