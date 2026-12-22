"""Run with the path to droidvm_config_probe. Does not start a guest."""
import itertools
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def case(gpu, fb, rotate, battery):
    devices = []
    if rotate:
        devices.append({"type": "SCREEN_ROTATION"})
    if battery:
        devices.extend([{"type": "GOLDFISH_BATTERY"}] * 2)
    config = dict(name="Display test", id="12345678-1234-4234-9234-123456789abc",
                  hypervisor="GUNYAH", peripherals=devices, gpu_vram_mb=3072,
                  screens={"gpu-0": dict(enabled=gpu, width=1920, height=1080),
                           "simplefb": dict(enabled=fb, width=1280, height=720)})
    return dict(op="crosvm", name=str((gpu, fb, rotate, battery)), config=config,
                boot=dict(uefi=True, vars_enabled=False),
                host=dict(has_gunyah=True, data_dir="/data/data/cn.classfun.droidvm"), run={})


def main(probe):
    modes = list(itertools.product([False, True], repeat=4))
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "cases.json"
        path.write_text(json.dumps([case(*mode) for mode in modes]))
        results = json.loads(subprocess.check_output([probe, str(path)]))
    assert len(results) == len(modes)
    for (gpu, fb, rotate, battery), row in zip(modes, results):
        args = row["argv"]
        assert args.count("--battery") == int(battery), row
        assert ("--no-usb" in args) == (not rotate), row
        assert ("DROIDVM_HID_SENSOR" in str(row["env"])) == rotate, row
        assert args.count("--simplefb") == int(fb or (gpu and rotate)), row
        assert any("gpu-boot-bar=true" in arg for arg in args) == (gpu and rotate), row
        assert any("vram-mb=3072" in arg for arg in args) == gpu, row
    print(f"Passed {len(modes)} guest device configurations")


if __name__ == "__main__":
    main(sys.argv[1])
