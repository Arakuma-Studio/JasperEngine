#!/usr/bin/env python3
# S103 AC7 (docs/specs/S103-android-compile-in-editor.md): an Android template plus the repack equals a full Gradle
# build of the same project, the same native libraries and content, signed with the same key.
#
#   android_template_parity.py apk <repacked.apk> <gradle-unsigned.apk> --min-sdk N
#   android_template_parity.py aab <repacked.aab> <gradle-unsigned.aab> --min-sdk N
#
# The Gradle build is signed here with the repack's key (zipalign + apksigner, or jarsigner), then:
#   APK: the entry lists are equal (signature files aside); classes*.dex, lib/**, assets/** and the Java resources are
#        byte-identical; `aapt2 dump resources` and `aapt2 dump xmltree AndroidManifest.xml` print the same text;
#        apksigner verify passes on both.
#   AAB: `bundletool dump manifest|resources|config` print the same text; the module entry lists, the dex, lib/,
#        assets/, root/ and every BUNDLE-METADATA/ file are byte-identical; build-apks --mode=universal of each gives
#        APKs that pass the APK comparison.
# Needs ANDROID_HOME (build-tools), java, and BUNDLETOOL (the jar) for a bundle; the key: JASPER_PARITY_KEYSTORE
# (default ~/.android/debug.keystore, alias androiddebugkey, password android).
import argparse
import difflib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

SIGNATURE = re.compile(r"^META-INF/([^/]+\.(SF|RSA|DSA|EC)|MANIFEST\.MF)$")


def build_tools() -> Path:
    root = Path(os.environ["ANDROID_HOME"]) / "build-tools"
    versions = sorted((p for p in root.iterdir() if (p / "aapt2").exists()), key=lambda p: [int(x) if x.isdigit() else 0 for x in re.split(r"[.-]", p.name)])
    if not versions:
        sys.exit("no build-tools under " + str(root))
    return versions[-1]


def run(args, capture=True) -> str:
    done = subprocess.run([str(a) for a in args], capture_output=capture, text=True)
    if done.returncode != 0:
        sys.exit(f"FAIL: {' '.join(map(str, args))} exited {done.returncode}\n{done.stdout}\n{done.stderr}")
    return done.stdout


def key():
    store = os.environ.get("JASPER_PARITY_KEYSTORE", str(Path.home() / ".android" / "debug.keystore"))
    return store, os.environ.get("JASPER_PARITY_ALIAS", "androiddebugkey"), os.environ.get("JASPER_PARITY_PASS", "android")


class Report:
    def __init__(self, what):
        self.what = what
        self.failures = []
        self.checks = 0

    def equal(self, name, a, b):
        self.checks += 1
        if a == b:
            return
        if isinstance(a, str) and isinstance(b, str):
            diff = "".join(list(difflib.unified_diff(a.splitlines(True), b.splitlines(True), "repack", "gradle", n=1))[:40])
        else:
            diff = f"  repack: {a!r:.300}\n  gradle: {b!r:.300}"
        self.failures.append(f"{self.what}: {name} differs\n{diff}")


def entries(path: Path):
    with zipfile.ZipFile(path) as z:
        return {i.filename: z.read(i.filename) for i in z.infolist() if not i.is_dir()}


def compare_apk(report: Report, repack: Path, gradle: Path, tools: Path):
    a, b = entries(repack), entries(gradle)
    names_a = sorted(n for n in a if not SIGNATURE.match(n))
    names_b = sorted(n for n in b if not SIGNATURE.match(n))
    report.equal("the entry list (signature files aside)", "\n".join(names_a) + "\n", "\n".join(names_b) + "\n")
    for name in sorted(set(names_a) & set(names_b)):
        code = re.match(r"^classes\d*\.dex$", name) or name.startswith("lib/") or name.startswith("assets/")
        java = not (name in ("AndroidManifest.xml", "resources.arsc") or name.startswith("res/") or code)
        if code or java:
            report.equal(name, a[name], b[name])
    aapt2 = tools / "aapt2"
    report.equal("aapt2 dump resources", run([aapt2, "dump", "resources", repack]), run([aapt2, "dump", "resources", gradle]))
    report.equal("aapt2 dump xmltree AndroidManifest.xml", run([aapt2, "dump", "xmltree", "--file", "AndroidManifest.xml", repack]),
                 run([aapt2, "dump", "xmltree", "--file", "AndroidManifest.xml", gradle]))
    for apk in (repack, gradle):
        run([tools / "apksigner", "verify", apk])
        report.checks += 1


def sign_apk(unsigned: Path, out: Path, tools: Path, min_sdk: int):
    store, alias, password = key()
    aligned = out.with_suffix(".aligned.apk")
    run([tools / "zipalign", "-P", "16", "-f", "4", unsigned, aligned])
    run([tools / "apksigner", "sign", "--ks", store, "--ks-key-alias", alias, "--ks-pass", "pass:" + password, "--key-pass", "pass:" + password,
         "--v1-signing-enabled", "true" if min_sdk < 24 else "false", "--v2-signing-enabled", "true", "--v3-signing-enabled", "true",
         "--out", out, aligned])
    aligned.unlink()


def sign_aab(unsigned: Path, out: Path):
    store, alias, password = key()
    run(["jarsigner", "-keystore", store, "-storepass", password, "-keypass", password, "-digestalg", "SHA-256", "-signedjar", out, unsigned, alias])


def universal(bundle: Path, work: Path) -> Path:
    store, alias, password = key()
    apks = work / (bundle.stem + ".apks")
    run(["java", "-jar", os.environ["BUNDLETOOL"], "build-apks", "--mode=universal", "--bundle=" + str(bundle), "--output=" + str(apks), "--overwrite",
         "--ks=" + store, "--ks-key-alias=" + alias, "--ks-pass=pass:" + password, "--key-pass=pass:" + password])
    out = work / (bundle.stem + "-universal.apk")
    with zipfile.ZipFile(apks) as z:
        out.write_bytes(z.read("universal.apk"))
    return out


def compare_aab(report: Report, repack: Path, gradle: Path, tools: Path, work: Path):
    bundletool = ["java", "-jar", os.environ["BUNDLETOOL"]]
    for what in ("manifest", "resources", "config"):
        extra = ["--values"] if what == "resources" else []
        report.equal(f"bundletool dump {what}", run(bundletool + ["dump", what, "--bundle=" + str(repack)] + extra),
                     run(bundletool + ["dump", what, "--bundle=" + str(gradle)] + extra))
    a, b = entries(repack), entries(gradle)
    for module in sorted({n.split("/")[0] for n in list(a) + list(b) if "/" in n and not n.startswith(("META-INF/", "BUNDLE-METADATA/"))}):
        la = sorted(n for n in a if n.startswith(module + "/"))
        lb = sorted(n for n in b if n.startswith(module + "/"))
        report.equal(f"the {module} module's entry list", "\n".join(la) + "\n", "\n".join(lb) + "\n")
    meta_a = sorted(n for n in a if n.startswith("BUNDLE-METADATA/"))
    meta_b = sorted(n for n in b if n.startswith("BUNDLE-METADATA/"))
    report.equal("the BUNDLE-METADATA list", "\n".join(meta_a) + "\n", "\n".join(meta_b) + "\n")
    for name in sorted(set(a) & set(b)):
        parts = name.split("/")
        if name.startswith("BUNDLE-METADATA/") or (len(parts) > 2 and parts[1] in ("dex", "lib", "assets", "root")):
            report.equal(name, a[name], b[name])
    apk_a, apk_b = universal(repack, work / "repack"), universal(gradle, work / "gradle")
    sub = Report(report.what + " (universal APKs)")
    compare_apk(sub, apk_a, apk_b, tools)
    report.failures += sub.failures
    report.checks += sub.checks


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("format", choices=["apk", "aab"])
    parser.add_argument("repack", type=Path)
    parser.add_argument("gradle", type=Path)
    parser.add_argument("--min-sdk", type=int, default=21)
    args = parser.parse_args()
    tools = build_tools()
    with tempfile.TemporaryDirectory(prefix="je-parity-") as tmp:
        work = Path(tmp)
        (work / "repack").mkdir()
        (work / "gradle").mkdir()
        signed = work / ("gradle-signed." + args.format)
        if args.format == "apk":
            sign_apk(args.gradle, signed, tools, args.min_sdk)
        else:
            sign_aab(args.gradle, signed)
        report = Report(f"{args.repack.name} vs the full Gradle build")
        if args.format == "apk":
            compare_apk(report, args.repack, signed, tools)
        else:
            compare_aab(report, args.repack, signed, tools, work)
        keep = os.environ.get("JASPER_PARITY_KEEP")
        if keep:
            shutil.copy(signed, Path(keep) / signed.name)
    for failure in report.failures:
        print("FAIL:", failure)
    if report.failures:
        sys.exit(f"AC7 parity: {len(report.failures)} of {report.checks} checks differ ({args.repack.name})")
    print(f"ok: AC7 parity of {args.repack.name}: {report.checks} checks equal")


if __name__ == "__main__":
    main()
