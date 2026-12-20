"""Makes the players' zip: py -3 tools/make_release_zip.py <version> <out.zip> [<ReShade dinput8.dll>]

Takes the RELEASE add-on (build/Release/EasyPit.addon64, never the dev one) and the headset panel DLL of the same build
(build/Release/EasyPitVR.dll, v0.38.0: Experimental in the release), ReShade's dinput8.dll from the game folder
(it must say ReShade 6.6.2), the files in release/ (bat and ini with Windows line ends) and ReShade's licence from the
fetched v6.6.2 source. Then it looks through everything in the zip for personal names and paths: any hit and the zip is deleted.
The names to look for are your own: one per line in tools/personal_words.txt (not in git, see personal_words.txt.example).
"""
import pathlib, re, subprocess, sys, zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
GAME = pathlib.Path(r"C:\Program Files (x86)\Steam\steamapps\common\Automobilista 2")
PATHS = [b"Users\\", b"Users/", b"\\Users", b"/Users"]
WORDS_FILE = ROOT / "tools" / "personal_words.txt"
# Not personal: Dear ImGui's licence inside ReShade names its author ("Copyright (c) 2014-2025 Omar Cornut"): a word followed
# by " Cornut" is not counted.


def personal_words():
    """(word, whole_word) from tools/personal_words.txt: one per line, '#' starts a comment, '=word' counts only as a whole word."""
    if not WORDS_FILE.exists():
        print(f"NOTE: {WORDS_FILE.name} is missing: only user paths are looked for (copy personal_words.txt.example)")
        return []
    out = []
    for line in WORDS_FILE.read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            out.append((line[1:].encode(), True) if line.startswith("=") else (line.encode(), False))
    return out


PERSONAL = [(p, False) for p in PATHS] + personal_words()


def product(path):
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          f"$v=(Get-Item -LiteralPath '{path}').VersionInfo; $v.ProductName + '|' + $v.ProductVersion + '|' + $v.FileVersion"],
                         capture_output=True, text=True, check=True).stdout.strip()
    return out.split("|")


def crlf(data):
    return re.sub(rb"\r?\n", b"\r\n", data)


def personal_hits(name, data):
    hits = []
    for word, whole in PERSONAL:
        for w in (word, word.decode().encode("utf-16le")):
            step = 2 if w is not word else 1
            pat = re.escape(w)
            if whole:
                letter = rb"[A-Za-z]\x00" if step == 2 else rb"[A-Za-z]"
                pat = rb"(?<!" + letter + rb")" + pat + rb"(?!" + letter + rb")"
            pat += rb"(?! Cornut)" if step == 1 else rb"(?! \x00C\x00o\x00r\x00n\x00u\x00t\x00)"
            for m in re.finditer(pat, data, re.IGNORECASE):
                hits.append(f"{name}: {word.decode()} at {m.start()}")
    return hits


def main():
    version, out = sys.argv[1], pathlib.Path(sys.argv[2])
    addon = ROOT / "build" / "Release" / "EasyPit.addon64"
    name, pver, fver = product(addon)
    assert name == "EasyPit" and pver == version, f"release add-on is {name} {pver}, wanted {version} (not -dev)"
    vr = ROOT / "build" / "Release" / "EasyPitVR.dll"
    assert vr.stat().st_mtime >= addon.stat().st_mtime - 600, "EasyPitVR.dll is older than the add-on: build the release preset again"
    assert b"pitmod_vr_frame" in vr.read_bytes(), "EasyPitVR.dll does not export pitmod_vr_frame"
    reshade = pathlib.Path(sys.argv[3]) if len(sys.argv) > 3 else GAME / "dinput8.dll"
    name, pver, fver = product(reshade)
    assert name == "ReShade" and pver == "6.6.2", f"{reshade} is {name} {pver}"
    assert b"AddonPath" in reshade.read_bytes(), "dinput8.dll is not the ReShade build with add-on support"
    print(f"dinput8.dll: {name} {pver} ({fver}), add-on build")

    files = {
        "dinput8.dll": reshade.read_bytes(),
        "EasyPit.addon64": addon.read_bytes(),
        "EasyPitVR.dll": vr.read_bytes(),
        "ReShade.ini.default": crlf((ROOT / "release" / "ReShade.ini.default").read_bytes()),
        "EasyPit_setup.bat": crlf((ROOT / "release" / "EasyPit_setup.bat").read_bytes()),
        "README.md": (ROOT / "release" / "README.md").read_bytes(),
        "ReShade-LICENSE.txt": crlf((ROOT / "build" / "_deps" / "reshade-src" / "LICENSE.md").read_bytes()),
    }
    hits = [h for n, d in files.items() for h in personal_hits(n, d)]
    hits += [f"name: {n}" for n in files if any(w.decode().lower() in n.lower() for w, _ in PERSONAL)]
    if hits:
        print("PERSONAL TEXT FOUND, no zip made:\n  " + "\n  ".join(hits[:50]))
        sys.exit(1)
    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for n, d in files.items():
            info = zipfile.ZipInfo(n, date_time=(2026, 12, 19, 12, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            z.writestr(info, d)
    # Read it back: the same check on what is really in the zip.
    with zipfile.ZipFile(out) as z:
        back = [h for i in z.infolist() for h in personal_hits(i.filename, z.read(i))]
        for i in z.infolist():
            print(f"  {i.filename:24} {i.file_size:>9} bytes")
    if back:
        out.unlink()
        print("PERSONAL TEXT FOUND in the zip, deleted:\n  " + "\n  ".join(back))
        sys.exit(1)
    print(f"{out}: {out.stat().st_size} bytes, 0 personal hits")


if __name__ == "__main__":
    main()
