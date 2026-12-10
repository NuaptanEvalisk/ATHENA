"""Package a cross-built Player and the Windows SDK's redistributables."""
import argparse
from functools import cache
from pathlib import Path
import re
import subprocess
import zipfile


def coff_records(file, option, kind):
    result = subprocess.check_output(["llvm-readobj", option, file], text=True)
    return re.findall(r"^" + kind + r" \{\n(.*?)^\}", result, re.M | re.S)


@cache
def exports(file):
    symbols = set()
    for record in coff_records(file, "--coff-exports", "Export"):
        symbols.update(re.findall(r"^  Name: (\S+)$", record, re.M))
        symbols.update("#" + n for n in re.findall(r"^  Ordinal: (\d+)$", record, re.M))
    return symbols


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("qt", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--runtime", type=Path, help="matching MinGW runtime DLL directory")
    args = parser.parse_args()
    qt = args.qt
    repo = Path(__file__).resolve().parents[1]
    files = {args.exe.name: args.exe, "platforms/qwindows.dll": qt / "plugins/platforms/qwindows.dll"}
    files["athena-presenter-tls.exe"] = args.exe.with_name("athena-presenter-tls.exe")
    if args.runtime:
        runtime = args.runtime
    else:
        implib = subprocess.check_output(
            ["x86_64-w64-mingw32-g++", "-print-file-name=libwinpthread.dll.a"], text=True).strip()
        runtime = Path(implib).resolve().parents[1] / "bin"
    dirs = [qt / "bin", qt]
    available = {p.name.lower(): p for d in dirs for p in d.glob("*.dll")}
    for name in ("libwinpthread-1.dll", "libgcc_s_seh-1.dll", "libstdc++-6.dll"):
        if (runtime / name).is_file():
            available[name] = runtime / name
    system = set(("advapi32 authz bcrypt comdlg32 crypt32 d3d9 d3d11 d3d12 dnsapi dwmapi dwrite dxgi "
                  "gdi32 imm32 iphlpapi kernel32 mpr mscms msvcrt netapi32 ntdll ole32 oleaut32 "
                  "secur32 setupapi shcore shell32 shlwapi user32 userenv uxtheme version winhttp winmm "
                  "ws2_32 wtsapi32").split())
    todo = list(files.values())
    while todo:
        source = todo.pop()
        for record in coff_records(source, "--coff-imports", "Import"):
            dll = re.search(r"^  Name: (\S+)$", record, re.M)[1]
            name = dll.lower()
            if name.startswith(("api-ms-", "ext-ms-")) or name.removesuffix(".dll") in system:
                continue
            dep = available.get(name)
            if not dep:
                raise SystemExit(f"{source.name}: required DLL {dll} not found in {dirs}")
            needed = {sym or "#" + ordinal for sym, ordinal in re.findall(
                r"^  Symbol: ([^\n]*?) \((\d+)\)$", record, re.M)}
            missing = needed - exports(dep)
            if missing:
                raise SystemExit(f"{source.name}: {dep} does not export {', '.join(sorted(missing))}")
            if dep.name not in files:
                files[dep.name] = dep
                todo.append(dep)
    for name in ("LICENSE", "COPYING", "player/vendor/cpp-httplib/LICENSE", "player/README.md"):
        files["licenses/" + ("httplib.txt" if "httplib" in name else Path(name).name)] = repo / name
    files["licenses/Qt-LGPL.txt"] = repo / "player/vendor/Qt-LGPL.txt"
    files["licenses/Go.txt"] = repo / "player/tls/GO-LICENSE.txt"
    files["register-player.cmd"] = repo / "player/register-player.cmd"
    for sbom in (qt / "sbom").glob("*.spdx.json"):
        files["licenses/" + sbom.name] = sbom
    files["licenses/zlib.txt"] = args.exe.parent / "_deps/player_zlib-src/LICENSE"
    with zipfile.ZipFile(args.destination, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, file in sorted(files.items()):
            archive.write(file, "ATHENA Player/" + name)
    print(f"{args.destination}: {len(files)} files")


if __name__ == "__main__":
    main()
