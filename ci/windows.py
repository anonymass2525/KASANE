"""Build one KASANE milestone on a clean GitHub Windows runner."""
import datetime as dt
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import preview

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
LOG = BUILD / "evidence"
SDK = "9fad9770f2ae8542ab1a548a68c1ad1ac690abe0"
SDK_TREE = "2b7fc6abf314f6a16e57cc8ef71529d74a4ecce9"
MODULES = {
    "base": "3d2e82f8e6bff59c1d8b7a27491a29c2286b5206",
    "cmake": "de6e54eeaaab35b7145f5c32c279b5e892146e04",
    "pluginterfaces": "31d6eeba6daaa3e2a8bfbe3e7a90ca0b7fbfbc1c",
    "public.sdk": "a3911a4615dabbfdfd9d181ee26b05c70c289a95",
}


def need(condition, message):
    if not condition:
        raise RuntimeError(message)


def git(repo, *args):
    return subprocess.check_output(["git", "-C", repo, *args], text=True).strip()


def run(label, *args):
    print(f"Running {label}", flush=True)
    filename = LOG / (label + ".txt")
    with filename.open("wb") as f:
        rc = subprocess.call(args, stderr=subprocess.STDOUT, stdout=f)
    output = filename.read_text(encoding="utf-8", errors="replace")
    print(output if rc or label in ("msvc", "validator") else output[-1200:], flush=True)
    need(rc == 0, f"{label} failed ({rc})")
    return output


def preflight():
    sha = git(ROOT, "rev-parse", "HEAD")
    need(sha == os.environ["GITHUB_SHA"], "Checkout mismatch")
    source = (ROOT / "src/Plugin.cpp").read_text(encoding="utf-8")
    versions = re.findall(r'"Metautil","([0-9]+\.[05]\.0)",kVstVersionString', source)
    need(len(versions) == 1 and versions[0] != "0.0.0", "Use a half-version milestone")
    version = versions[0]
    if os.environ["GITHUB_EVENT_NAME"] == "push":
        request = "ci/windows-request.json"
        need(git(ROOT, "diff", "--name-only", "HEAD^", "HEAD") == request,
             "The build request must be the only change")
        data = json.loads((ROOT / request).read_text(encoding="utf-8"))
        need(data["version"] == version and data["source"] == git(ROOT, "rev-parse", "HEAD^"),
             "Build request does not identify this source")
        need(type(data["active_jobs"]) is int and data["active_jobs"] in (0, 1), "No slot")
        stamp = dt.datetime.strptime(data["checked_at_utc"], "%Y-%m-%dT%H:%M:%SZ")
        age = (dt.datetime.now(dt.timezone.utc) - stamp.replace(tzinfo=dt.timezone.utc)).total_seconds()
        need(-60 <= age <= 1200, "Recheck queue capacity")
    else:
        need(os.environ["GITHUB_EVENT_NAME"] == "workflow_dispatch", "Unknown event")
    print(f"KASANE {version}  {sha}", flush=True)
    return version, sha


def build_validator(work):
    sdk, out = work / "sdk", work / "obj"
    g = ["git", "-c", "core.autocrlf=false"]
    run("init", *g, "init", sdk)
    run("origin", *g, "-C", sdk, "remote", "add", "origin", "https://github.com/steinbergmedia/vst3sdk.git")
    run("fetch", *g, "-C", sdk, "fetch", "--no-tags", "--depth=1", "origin", SDK)
    run("checkout", *g, "-C", sdk, "checkout", "--detach", SDK)
    need(git(sdk, "rev-parse", "HEAD^{tree}") == SDK_TREE, "SDK tree mismatch")
    run("modules", *g, "-C", sdk, "submodule", "update", "--init", "--depth=1", "--", *MODULES)
    for name, rev in MODULES.items():
        need(git(sdk / name, "rev-parse", "HEAD") == rev, f"Wrong SDK module {name}")
    for f in (ROOT / "third_party/pluginterfaces").rglob("*"):
        if f.is_file():
            reference = sdk / f.relative_to(ROOT / "third_party")
            need(f.read_bytes() == reference.read_bytes(), f"SDK file mismatch: {f.name}")
    run("configure", "cmake", "-S", sdk, "-B", out, "-G", "Visual Studio 17 2022", "-A", "x64",
        "-DSMTG_ENABLE_VSTGUI_SUPPORT=OFF", "-DSMTG_ENABLE_VST3_PLUGIN_EXAMPLES=OFF",
        "-DSMTG_ENABLE_VST3_HOSTING_EXAMPLES=ON", "-DSMTG_RUN_VST_VALIDATOR=ON")
    run("validator-build", "cmake", "--build", out, "--config", "Release", "--target", "validator",
        "--parallel", "2")
    tools = list(out.rglob("validator.exe"))
    need(len(tools) == 1, "Expected one validator.exe")
    return tools[0]


def digest(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()


def check_validator(text):
    result = re.findall(r"Result:\s*(\d+) tests passed,\s*(\d+) tests failed", text)
    need(result == [("47", "0")] and "Failed to setup test!" not in text
         and "Failed to teardown test!" not in text, "Incomplete or unsuccessful validator tests")


def main():
    os.chdir(ROOT)
    LOG.mkdir(parents=True, exist_ok=True)
    version, sha = preflight()
    need(os.name == "nt", "MSVC requires Windows")
    bundle = BUILD / "msvc/KASANE.vst3"
    inner = bundle / "Contents/x86_64-win/KASANE.vst3"
    need(not bundle.exists(), "Expected clean output")
    run("msvc", "cmd.exe", "/d", "/c", "Build-MSVC.cmd")
    host = (BUILD / "msvc/msvc-test.txt").read_text(encoding="utf-8")
    for marker in ("Windows native LoadLibrary host", "PASS 120 rate", "PASS REVOICE capture",
                   "PASS REVOICE song", "PASS Win32 editor pixels", "ALL PASS ("):
        need(marker in host, "Missing host test result: " + marker)
    plugin_hash = digest(inner)
    with tempfile.TemporaryDirectory(dir=os.environ["RUNNER_TEMP"]) as d:
        validator = build_validator(Path(d))
        verdict = run("validator", validator, bundle)
        check_validator(verdict)
        validator_hash = digest(validator)
    need(digest(inner) == plugin_hash, "VST3 changed during validation")
    details = dict(version=version, commit=sha, run=os.environ["GITHUB_RUN_ID"],
                   sdk=SDK, modules=MODULES, validator_sha256=validator_hash,
                   validator_passed=47, vst3_sha256=plugin_hash, host_audio_cases=120)
    (LOG / "build.json").write_text(json.dumps(details, indent=2) + "\n", encoding="utf-8")
    deliver = BUILD / "delivery"
    shutil.copytree(bundle, deliver / bundle.name)
    shutil.copytree(LOG, deliver / "evidence")
    shutil.copytree(ROOT / "examples", deliver / "examples")
    shutil.copy2(ROOT / "START-HERE.txt", deliver)
    preview.generate(BUILD, deliver, version)
    shutil.copy2(ROOT / "README.md", deliver)
    need(digest(deliver / inner.relative_to(bundle.parent)) == plugin_hash, "Packaging mismatch")
    with (deliver / "SHA256SUMS.txt").open("w", encoding="utf-8", newline="\n") as f:
        for item in sorted(deliver.rglob("*")):
            if item.is_file() and item.name != "SHA256SUMS.txt":
                f.write(f"{digest(item)}  {item.relative_to(deliver).as_posix()}\n")
    print(json.dumps(details), flush=True)
    with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as f:
        f.write(f"version={version}\n")
    with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as f:
        f.write(f"## KASANE {version} · Windows x64\n\nHost 120/120 · Validator 47/47\n\n"
                f"VST3 SHA-256 `{plugin_hash}`\n\nUnsigned evaluation. Studio One testing pending.\n")


if __name__ == "__main__":
    main()
