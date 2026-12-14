"""Package tested RAL targets and their corresponding source trees."""
import argparse
import io
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile
import urllib.request
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
DEPENDENCIES = {
    "juce": ["LICENSE.md", "modules/juce_audio_processors/format_types/VST3_SDK/LICENSE.txt"],
    "clap_extensions": ["LICENSE.md", "clap-libs/clap/LICENSE", "clap-libs/clap-helpers/LICENSE"],
    "ixwebsocket": ["LICENSE.txt"],
    "opus": ["COPYING"],
    "samplerate": ["COPYING"],
    "json": ["LICENSE.MIT"],
}


def binary(build, output, stem, platform):
    artefacts = build / "RAL_artefacts" / "Release"
    vst = artefacts / "VST3" / "RAL.vst3"
    clap = artefacts / "CLAP" / "RAL.clap"
    if not vst.is_dir() or not (clap.is_dir() if platform.startswith("macos") else clap.is_file()):
        raise RuntimeError(f"Missing plugin formats under {artefacts}")
    with tempfile.TemporaryDirectory() as work:
        root = Path(work) / stem
        root.mkdir()
        shutil.copytree(vst, root / vst.name, symlinks=True)
        if clap.is_dir():
            shutil.copytree(clap, root / clap.name, symlinks=True)
        else:
            shutil.copy2(clap, root / clap.name)
        for file in ("LICENSE", "NOTICE.md", "docs/RAL-instrukcja.pdf"):
            shutil.copy2(ROOT / file, root / Path(file).name)
        licenses = root / "licenses"
        licenses.mkdir()
        shutil.copy2(ROOT / "licenses/GPL-3.0.txt", licenses)
        for dependency, files in DEPENDENCIES.items():
            for file in files:
                label = dependency + "-" + file.replace("/", "-")
                shutil.copyfile(build / "_deps" / (dependency + "-src") / file, licenses / label)
        if platform.startswith(("macos", "windows")):
            include = re.search(r"^OPENSSL_INCLUDE_DIR:PATH=(.+)$",
                                (build / "CMakeCache.txt").read_text(), re.M).group(1).strip()
            header = (Path(include) / "openssl" / "opensslv.h").read_text()
            parts = [re.search(rf"^#\s*define\s+OPENSSL_VERSION_{key}\s+(\d+)", header, re.M).group(1)
                     for key in ("MAJOR", "MINOR", "PATCH")]
            version = ".".join(parts)
            upstream = f"https://codeload.github.com/openssl/openssl/tar.gz/refs/tags/openssl-{version}"
            source = output / f"OpenSSL-{version}-Source.tar.gz"
            with urllib.request.urlopen(upstream, timeout=60) as response:
                source.write_bytes(response.read())
            with tarfile.open(source) as tar:
                license_file = tar.extractfile(f"openssl-openssl-{version}/LICENSE.txt")
                (licenses / "OpenSSL-LICENSE.txt").write_bytes(license_file.read())
            (licenses / "OpenSSL-Source.txt").write_text(source.name + "\n")
        if platform.startswith("macos"):
            for plugin in (root / vst.name, root / clap.name):
                subprocess.run(["codesign", "--force", "--sign", "-", str(plugin)], check=True)
                subprocess.run(["codesign", "--verify", "--strict", str(plugin)], check=True)
            subprocess.run(["ditto", "-c", "-k", "--keepParent", str(root),
                            str(output / f"{stem}.zip")], check=True)
        else:
            shutil.make_archive(str(output / stem), "zip", work, stem)
    with ZipFile(output / f"{stem}.zip") as zip_file:
        if zip_file.testzip():
            raise RuntimeError("Plugin ZIP failed validation")


def source(build, output, version):
    stem = f"RAL-{version}-Corresponding-Source"
    project = subprocess.check_output(["git", "archive", "HEAD"], cwd=ROOT)
    with tarfile.open(output / f"{stem}.tar.gz", "w:gz") as archive:
        with tarfile.open(fileobj=io.BytesIO(project)) as tracked:
            for member in tracked:
                payload = tracked.extractfile(member) if member.isfile() else None
                member.name = f"{stem}/{member.name}"
                archive.addfile(member, payload)
        for dependency in DEPENDENCIES:
            path = build / "_deps" / (dependency + "-src")
            if not path.is_dir():
                raise RuntimeError(f"Missing source tree {path}")
            archive.add(path, f"{stem}/vendor/{dependency}",
                        filter=lambda item: None if ".git" in Path(item.name).parts else item)


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("build", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("version")
parser.add_argument("platform", choices=("linux-x64", "windows-x64", "macos-arm64"))
args = parser.parse_args()
args.output = args.output.resolve()
args.output.mkdir(parents=True, exist_ok=True)
binary(args.build, args.output, f"RAL-{args.version}-{args.platform}", args.platform)
if args.platform == "linux-x64":
    source(args.build, args.output, args.version)
    shutil.copy2(ROOT / "docs/RAL-instrukcja.pdf", args.output)
