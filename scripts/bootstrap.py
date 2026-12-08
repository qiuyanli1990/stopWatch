#!/usr/bin/env python3
"""Fetch pinned dependencies without changing other ESP-IDF installations."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
DEPENDENCIES = (
    ("third_party/esp-webrtc-solution", "https://github.com/coin0/esp-webrtc-solution.git",
     "b57d626c9a885c75a216a5b2deccc6bc2fe2e045"),
    ("third_party/M5PM1", "https://github.com/m5stack/M5PM1.git",
     "8f1f1a60b3040088cd0ca2b9eb9d024ccc4d907f"),
    ("third_party/M5IOE1", "https://github.com/m5stack/M5IOE1.git",
     "37db04861687858b6748f5dbd1a84439a6635c46"),
)
IDF = (".tools/esp-idf", "https://github.com/espressif/esp-idf.git",
       "735507283d5b2f9fb363a1901172dbd9e847945d")
IDF_SUBMODULES = (
    "components/bootloader/subproject/components/micro-ecc/micro-ecc",
    "components/spiffs/spiffs",
    "components/mbedtls/mbedtls", "components/lwip/lwip", "components/esp_wifi/lib",
    "components/esp_phy/lib", "components/esp_coex/lib", "components/heap/tlsf",
)


def run(*args, env=None):
    subprocess.run(args, cwd=ROOT, env=env, check=True)


def checkout(spec):
    relative, remote, commit = spec
    path = ROOT / relative
    if not (path / ".git").exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        run("git", "init", str(path))
        run("git", "-C", str(path), "remote", "add", "origin", remote)
        run("git", "-C", str(path), "fetch", "--depth", "1", "origin", commit)
        run("git", "-C", str(path), "checkout", "--detach", commit)
    current = subprocess.check_output(
        ["git", "-C", str(path), "rev-parse", "HEAD"], text=True).strip()
    if current != commit:
        raise RuntimeError(f"{relative} is at {current}, expected {commit}; leaving it unchanged")


def patch_render_codec_requirement():
    # Both implementations use the 1.x esp_codec_dev API; BSP/capture require 1.x.
    path = ROOT / "third_party/esp-webrtc-solution/components/av_render/idf_component.yml"
    source = path.read_text()
    old = 'espressif/esp_codec_dev:  "^2.0.0-beta1"'
    new = 'espressif/esp_codec_dev:  "~1.6"'
    if old in source:
        path.write_text(source.replace(old, new))
    elif new not in source:
        raise RuntimeError("Unexpected av_render manifest; refusing to patch")


def patch_render_write_status():
    path = ROOT / "third_party/esp-webrtc-solution/components/av_render/render_impl/i2s_render.c"
    source = path.read_text()
    old = "        int ret = esp_codec_dev_write(i2s->play_handle, audio_data->data, audio_data->size);"
    new = "        ret = esp_codec_dev_write(i2s->play_handle, audio_data->data, audio_data->size);"
    if old in source:
        path.write_text(source.replace(old, new))
    elif new not in source:
        raise RuntimeError("Unexpected I2S render implementation; refusing to patch")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install-idf", action="store_true")
    args = parser.parse_args()
    for dependency in DEPENDENCIES:
        checkout(dependency)
    patch_render_codec_requirement()
    patch_render_write_status()
    manifest = ROOT / "third_party/esp-webrtc-solution/components/esp_webrtc/idf_component.yml"
    source = manifest.read_text()
    patched = source.replace("  tempotian/av_render:\n    require:",
                            "  tempotian/av_render:\n    override_path: ../av_render\n    require:")
    if patched != source:
        manifest.write_text(patched)
    if args.install_idf:
        checkout(IDF)
        run("git", "-C", str(ROOT / IDF[0]), "submodule", "update", "--init", "--recursive",
            "--depth", "1", *IDF_SUBMODULES)
        env = dict(os.environ, IDF_TOOLS_PATH=str(ROOT / ".tools/espressif"))
        tools = ROOT / IDF[0] / "tools/idf_tools.py"
        run(sys.executable, str(tools), "--non-interactive", "install", "xtensa-esp-elf",
            "esp32ulp-elf", "esp-rom-elfs", env=env)
        run(sys.executable, str(tools), "--non-interactive", "install-python-env", env=env)
    print("Pinned dependencies are ready.")


if __name__ == "__main__":
    main()

