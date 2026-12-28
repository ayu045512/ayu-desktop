"""Independent read-only release archive/installer verification."""
import argparse
import hashlib
import re
import subprocess
import tempfile
import zipfile
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("folder", type=Path)
parser.add_argument("--private-marker", action="append", default=[])
args = parser.parse_args()
base = args.folder.resolve()
prefix = "Ayu-Desktop-1.0.2"
exe, source = (base / f"{prefix}{suffix}" for suffix in ("-x64-Setup.exe", "-source.zip"))
checksum = base / f"{prefix}-SHA256.txt"
sha = lambda data: hashlib.sha256(data).hexdigest()
expected = {}
for line in checksum.read_text(encoding="ascii").splitlines():
    digest, name = line.split("  ", 1)
    assert re.fullmatch(r"[a-f0-9]{64}", digest) and name not in expected
    expected[name] = digest
assert expected == {p.name: sha(p.read_bytes()) for p in (exe, source)}, "Delivery hash mismatch"
private = [x.encode(enc) for x in args.private_marker for enc in ("utf-8", "utf-16le")]
# Always check the checkout path that produced the package (both separator forms).
def local_build_markers():
    root=Path(__file__).resolve().parents[1]
    return [str(root),root.as_posix(),str(Path.home()),Path.home().as_posix()]
binary_private=[p.encode(enc).lower() for p in local_build_markers() for enc in ("utf-8","utf-16le")]
def inspect_owned_binary(name,data):
    if name.casefold() in {"ayushell.exe","ayulauncher.exe","ayuiconhost.exe","ayucanvasrenderer.exe","ayuglass.dll","uninstall.exe"}:
        assert not any(marker in data.lower() for marker in binary_private), "Build-machine path found in: "+name
forbidden = {"data", "user-data", "profiles", ".ayu-history", "ayudesktoparchive", "ayushortcutbackups",
             "webview2userdata", "browserdata"}
def private_path(name):
    parts = name.casefold().split("/")
    return bool(set(parts) & forbidden or any(p.startswith(("ayubackup-", "stage-")) for p in parts[:-1])
                or parts[-1].endswith((".lnk", ".url", ".pfx", ".p12", ".dmp", ".pem", ".key")))
def check_path(name, names):
    assert "\\" not in name and ":" not in name and not name.startswith("/")
    assert not {"", ".", ".."} & set(name.split("/"))
    assert name.casefold() not in names, "Case-insensitive duplicate"
    assert not private_path(name), "Private or excluded path: " + name
    names.add(name.casefold())
def inspect(name, data):
    assert not any(needle in data for needle in private), "Private marker found in: " + name

retired = ("assets/fonts/GeosansLight.ttf","assets/fonts/Ruthligos.ttf","assets/fonts/Anurati.otf",
            "assets/fonts/Futurist Fixed-width.ttf","assets/notifications/off-work-squidward.wav",
            "assets/notifications/off-work-squidward.png")
with tempfile.TemporaryDirectory(prefix="ayu-release-audit-") as path:
    out = Path(path)
    subprocess.run([str(exe), "--extract-only", str(out)], check=True, timeout=120,
                   creationflags=subprocess.CREATE_NO_WINDOW)
    names = set()
    for f in out.rglob("*"):
        if f.is_file():
            name = f.relative_to(out).as_posix()
            check_path(name, names)
            content=f.read_bytes(); inspect(name,content); inspect_owned_binary(name,content)
    for entry in retired:
        assert all((where + entry).casefold() not in names for where in ("ui/", "ui-recovery/"))
    # Retired Genie hooks and settings must never reappear in a production payload.
    assert not any(Path(name).name.casefold().startswith("lumeminimize") for name in names), "Retired Genie helper in installer"
    assert all((where+"minimize.js").casefold() not in names for where in ("ui/","ui-recovery/")), "Retired Genie page in installer"
    for needed in ("ayushell.exe", "ayucanvasrenderer.exe", "uninstall.exe", "license.txt", "third-party.md", "privacy.md",
                   "security.md", "user-guide.md"):
        assert needed in names, "Missing install document/component: " + needed
    print("PASS installer: extracted",len(names),"files; delivery hashes, absence of retired assets, private file checks")
with zipfile.ZipFile(source) as z:
    assert z.testzip() is None
    names = set()
    for member in z.infolist():
        if member.is_dir():
            continue
        check_path(member.filename, names)
        inspect(member.filename, z.read(member))
    for entry in retired:
        assert ("Ayu/native-rebuild/ui/"+entry).casefold() not in names
    for needed in ("README.md","BUILDING.md","RELEASING.md","CHANGELOG.md","LICENSE","THIRD-PARTY.md",
                   "PRIVACY.md","SECURITY.md","CONTRIBUTING.md",".github/workflows/windows.yml",
                   "docs/USER-GUIDE.md","docs/RELEASE-1.0.2.md","edition/package.py","edition/sign_release.ps1"):
        assert ("Ayu/"+needed).casefold() in names, "Missing source documentation: "+needed
    archives = {
        "TranslucentTB-2026.1-322e2b7395a5.zip":"2a3e6485f28468babe3bb3833c5e08f1f2287c265159cd6b5b14e0c2cea18c90",
        "TranslucentTB-2026.2-d4636e439865.zip":"c66c067e591589ad2eeb1dbffb8845c4da5ef060debb3ff9fbe5efd3f8298fd1",
    }
    for file,digest in archives.items():
        assert sha(z.read("Ayu/native-rebuild/vendor/translucenttb-source/"+file))==digest
    print("PASS source:",len(names),"entries; required public docs, GPL source archive hashes, private file checks")



