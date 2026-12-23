"""Fix the POP (retro_camera_case) stream list in a PME110 camera_unit_config.

On camera 7.006.304 POP hangs or crashes on capture with the original list:
- the HAL returns an error for the capture_meta RAW stream on every capture frame, so the
  camera waits forever for the picture;
- without the tuning_data streams the HAL finds no tuning buffer and aborts the camera
  (convertTuningMetaBuffer cacheId:-1).

The tuning_data entries are copied from sat_photo_case, the normal photo mode.
module/payload/camera_unit_config is the upstream (PMA110) file: use the PME110 one.

Usage: python3 patch_pop_streams.py <camera_unit_config> <output>
"""
import json
import sys


def patch(config):
    usecases = config["usecase_info"]
    tuning = [s for s in usecases["sat_photo_case"] if next(iter(s)).startswith("tuning_data")]
    if not tuning:
        raise SystemExit("sat_photo_case has no tuning_data streams: not a PME110 config")
    streams = [s for s in usecases["retro_camera_case"] if "capture_meta" not in s]
    usecases["retro_camera_case"] = streams + [s for s in tuning if s not in streams]


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    with open(sys.argv[1], encoding="utf-8") as f:
        config = json.load(f)
    patch(config)
    with open(sys.argv[2], "w", encoding="utf-8", newline="\n") as f:
        json.dump(config, f, indent=2, ensure_ascii=False)


if __name__ == "__main__":
    main()
