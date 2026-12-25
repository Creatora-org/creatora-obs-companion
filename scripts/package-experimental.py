"""Package the native OBS 33 CI builds."""
import argparse
import hashlib
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import tarfile
import tempfile

PLUGIN = "creatora-obs-companion"
MAC_TLS = "libqsecuretransportbackend.dylib"


def mac_bundle(stage, binary, version, arch):
    bundle = stage / (PLUGIN + ".plugin")
    contents = bundle / "Contents"
    (contents / "MacOS").mkdir(parents=True)
    (contents / "Resources").mkdir()
    executable = contents / "MacOS" / PLUGIN
    shutil.copyfile(binary, executable)
    executable.chmod(0o755)
    with (contents / "Info.plist").open("wb") as stream:
        plistlib.dump({
            "CFBundleExecutable": PLUGIN,
            "CFBundleIdentifier": "org.creatora.obs-companion",
            "CFBundleName": "Creatora OBS Companion",
            "CFBundlePackageType": "BNDL",
            "CFBundleShortVersionString": version,
            "CFBundleVersion": version,
        }, stream)

    # OBS provides the core Qt frameworks. Ship the additional WebSockets module.
    framework = "QtWebSockets.framework"
    qt = Path(os.environ["QT_ROOT_DIR"])
    source = qt / "lib" / framework
    target = contents / "Frameworks" / framework
    shutil.copytree(source, target, symlinks=True,
                    ignore=shutil.ignore_patterns("Headers", "*.dSYM", "*_debug*"))
    # OBS can ship QtNetwork without its dynamically loaded TLS backend.
    tls = contents / "PlugIns" / "tls" / MAC_TLS
    tls.parent.mkdir(parents=True)
    shutil.copyfile(qt / "plugins" / "tls" / tls.name, tls)
    tls.chmod(0o755)
    for path in (executable, target / "QtWebSockets", tls):
        subprocess.run(["lipo", str(path), "-verify_arch", arch], check=True)
    for path in (target, tls, bundle):
        subprocess.run(["codesign", "--force", "--options", "runtime", "--sign", "-", str(path)], check=True)
    subprocess.run(["codesign", "--verify", "--deep", str(bundle)], check=True)
    return bundle


def package(platform, build, version, output, arch=None):
    expected = {"macos": "arm64", "linux": "x86_64"}[platform]
    if arch is None:
        arch = expected
    if arch != expected:
        raise ValueError(f"Unsupported package: {platform} {arch}")
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        raise ValueError("Invalid build version")
    extensions = (".so", ".dylib") if platform == "macos" else (".so",)
    binaries = [p for p in build.rglob(PLUGIN + ".*") if p.is_file()
                and p.name in {PLUGIN + ext for ext in extensions} and p.stat().st_size]
    if len(binaries) != 1:
        raise ValueError(f"Expected one {platform} plugin binary, found {binaries}")

    output.mkdir(parents=True, exist_ok=True)
    extension = "pkg" if platform == "macos" else "tar.gz"
    archive = output / f"{PLUGIN}-v{version}-obs33.0-{platform}-{arch}-experimental.{extension}"
    with tempfile.TemporaryDirectory() as temp:
        if platform == "macos":
            payload = Path(temp) / "payload"
            destination = "/Library/Application Support/obs-studio/plugins"
            bundle = mac_bundle(payload, binaries[0], version, arch)
            # OBS 33 discovers modern bundles under the current user's Library.
            components = Path(temp) / "components.plist"
            components.write_bytes(plistlib.dumps([{
                "RootRelativeBundlePath": str(bundle.relative_to(payload)),
                "BundleIsRelocatable": False,
                "BundleIsVersionChecked": True,
                "BundleOverwriteAction": "upgrade",
                "BundleHasStrictIdentifier": True,
            }]))
            component = Path(temp) / "Companion.pkg"
            subprocess.run([
                "pkgbuild", "--root", str(payload), "--install-location", destination,
                "--component-plist", str(components), "--ownership", "recommended",
                "--identifier", "org.creatora.obs-companion.pkg", "--version", version,
                str(component),
            ], check=True)
            distribution = Path(temp) / "Distribution.xml"
            distribution.write_text("""<installer-gui-script minSpecVersion="2">
  <title>Creatora OBS Companion</title>
  <options customize="never" hostArchitectures="arm64"/>
  <domains enable_anywhere="false" enable_currentUserHome="true" enable_localSystem="false"/>
  <choices-outline><line choice="companion"/></choices-outline>
  <choice id="companion" visible="false">
    <pkg-ref id="org.creatora.obs-companion.pkg"/>
  </choice>
  <pkg-ref id="org.creatora.obs-companion.pkg">Companion.pkg</pkg-ref>
</installer-gui-script>
""", encoding="utf-8")
            subprocess.run([
                "productbuild", "--distribution", str(distribution),
                "--package-path", temp, str(archive),
            ], check=True)
        else:
            root = Path(temp) / PLUGIN
            (root / "data").mkdir(parents=True)
            shutil.copy2(binaries[0], root / (PLUGIN + ".so"))
            with tarfile.open(archive, "w:gz") as tar:
                tar.add(root, arcname=root.name)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    archive.with_name(archive.name + ".sha256").write_bytes(f"{digest}  {archive.name}\n".encode("ascii"))
    print(archive)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=("macos", "linux"))
    parser.add_argument("build", type=Path)
    parser.add_argument("version")
    parser.add_argument("output", type=Path)
    parser.add_argument("--arch", choices=("x86_64", "arm64"))
    args = parser.parse_args()
    package(args.platform, args.build, args.version, args.output, args.arch)
