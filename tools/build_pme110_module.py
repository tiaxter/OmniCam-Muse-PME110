"""Build the KernelSU zip for the PME110 (MediaTek) from this repository and a PME110 module.

module/payload and module/system hold the upstream PMA110 (Snapdragon) files: flashing them on a
PME110 replaces its camera configuration and native libraries with those of another phone. This
script takes payload/ from an existing PME110 module, and the scripts, module.prop, patches/, our GR LUTs
and the APK from this repository. customize.sh patches the phone's own camera_unit_config and
libAlgoInterface.so while flashing; the packaged config (patch_pop_streams.py) is the fallback. The base's
libAlgoInterface.so comes from an older firmware and crashes the current camera: it is left out.

The base is a PME110 release zip (CI uses the public v4.4.4-pme110.20), or comes from the phone:
  adb exec-out "su -c 'cd /data/adb/modules/ricoh_pop_pme110 && tar cf - --exclude=./merged .'" > base.tar

The four gr.*.rgba.bin LUTs are vendor files: keep them, and a zip that contains them, private.
tools/extract_gr_luts.py gets them from a firmware. Without --gr-luts the module uses ours (make_gr_luts.py).

Usage: python3 build_pme110_module.py --base base.zip|base.tar --apk signed.apk [--gr-luts DIR] --out OUT.zip
"""
import argparse
import json
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

from patch_pop_streams import patch

ROOT = Path(__file__).resolve().parent.parent
SCRIPTS = ["module.prop", "customize.sh", "post-fs-data.sh", "post-mount.sh", "service.sh"]
GR_LUTS = ["gr.posi.rgba.bin", "gr.nega.rgba.bin", "gr.bw.rgba.bin", "gr.hi.bw.rgba.bin"]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--base", type=Path, required=True)
    parser.add_argument("--apk", type=Path, required=True)
    parser.add_argument("--gr-luts", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory() as temp:
        base, stage = Path(temp, "base"), Path(temp, "stage")
        if zipfile.is_zipfile(args.base):
            with zipfile.ZipFile(args.base) as archive:
                archive.extractall(base)
        else:
            with tarfile.open(args.base) as tar:
                tar.extractall(base, filter="data")
        if (base / "system/odm/lib64/libBasicTonePhotoX9.so").exists():
            raise SystemExit("the base contains Snapdragon libraries: not a PME110 module")
        stage.mkdir()
        # The phone's own patched library, if the base was flashed with one: customize.sh makes it again.
        shutil.copytree(base / "payload", stage / "payload", ignore=shutil.ignore_patterns("libAlgoInterface.so*"))
        for name in SCRIPTS:
            shutil.copyfile(ROOT / "module" / name, stage / name)
        for name in ["patches", "payload/gr_luts"]:
            shutil.copytree(ROOT / "module" / name, stage / name, dirs_exist_ok=True)

        config_path = stage / "payload/camera_unit_config"
        config = json.loads(config_path.read_text(encoding="utf-8"))
        patch(config)
        with open(config_path, "w", encoding="utf-8", newline="\n") as f:
            json.dump(config, f, indent=2, ensure_ascii=False)

        if args.gr_luts:
            for name in GR_LUTS:
                shutil.copyfile(args.gr_luts / name, stage / "payload/meishe_lut" / name)

        prop = (stage / "module.prop").read_text(encoding="utf-8")
        version = next(line for line in prop.splitlines() if line.startswith("version="))[len("version="):]
        version = version.removeprefix("Muse ").strip()
        shutil.copyfile(args.apk, stage / f"omnicam-muse-{version}.apk")
        subprocess.run([sys.executable, str(ROOT / "tools/zip_module.py"), str(stage), str(args.out)], check=True)


if __name__ == "__main__":
    main()
