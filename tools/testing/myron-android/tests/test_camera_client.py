#!/usr/bin/env python3
"""Exercise the native camera client with the public vendor-generated interfaces."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kernel", type=Path)
    parser.add_argument("modules", type=Path)
    args = parser.parse_args()
    native = args.kernel / "drivers/firmware/qcom/smcinvoke/camera.c"
    code = "\n".join(line for line in native.read_text().splitlines() if not line.startswith("#include"))
    wrapper = Path(__file__).with_name("camera_client.c").read_text()
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        api = Path("linux/firmware/qcom/camera_object.h")
        (tmp / api).parent.mkdir(parents=True)
        (tmp / api).symlink_to((args.kernel / "include" / api).resolve())
        source = tmp / "camera.c"
        source.write_text(wrapper.replace("/* DRIVER FUNCTIONS */", code))
        subprocess.run([os.environ.get("TEST_CC", "cc"), "-std=gnu11", "-Wall",
                        "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                        "-I", tmp, "-I", args.modules / "qcom/opensource/securemsm-kernel/include",
                        source, "-o", tmp / "test"], check=True)
        subprocess.run([tmp / "test"], check=True)


if __name__ == "__main__":
    main()
