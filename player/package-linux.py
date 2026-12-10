"""Bundle the Player and its Qt runtime for a compatible x86-64 Linux host."""
import argparse
import io
from pathlib import Path
import re
import subprocess
import tarfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    plugins = Path(subprocess.check_output(
        ["qtpaths6", "--query", "QT_INSTALL_PLUGINS"], text=True).strip())
    files = {"bin/athena-player": args.executable}
    for name in ("platforms/libqxcb.so", "platforms/libqwayland.so",
                 "wayland-shell-integration/libxdg-shell.so"):
        files["plugins/" + name] = plugins / name
    for file in list(files.values()):
        deps = subprocess.check_output(["ldd", file], text=True)
        if "not found" in deps:
            raise SystemExit(f"Unresolved dependency of {file}:\n{deps}")
        for name, path in re.findall(r"(libQt6\S+) => (\S+)", deps):
            files["lib/" + name] = Path(path).resolve()
    repo = Path(__file__).resolve().parents[1]
    files["bin/athena-presenter-tls"] = args.executable.with_name("athena-presenter-tls")
    files["licenses/Go.txt"] = repo / "player/tls/GO-LICENSE.txt"
    misc = repo / "ATHENA/misc"
    files.update({
        "share/applications/org.athena.Player.desktop": misc / "mime/org.athena.Player.desktop",
        "share/mime/packages/athena-player.xml": misc / "mime/athena-player.xml",
        "share/icons/hicolor/scalable/mimetypes/org.athena.atp.svg": misc / "images/application-x-athena-atp.svg",
    })
    files.update({"README.md": repo / "player/README.md", "licenses/COPYING": repo / "COPYING",
                  "licenses/GPL.txt": repo / "LICENSE",
                  "licenses/httplib.txt": repo / "player/vendor/cpp-httplib/LICENSE",
                  "licenses/Qt-LGPL.txt": repo / "player/vendor/Qt-LGPL.txt"})
    with tarfile.open(args.archive, "w:gz", dereference=True) as archive:
        for name, path in sorted(files.items()):
            archive.add(path, "ATHENA-Player/" + name, recursive=False)
        def put(name, data, mode):
            info = tarfile.TarInfo("ATHENA-Player/" + name)
            info.mode, info.size = mode, len(data)
            archive.addfile(info, io.BytesIO(data))
        put("bin/qt.conf", b"[Paths]\nPrefix=..\nPlugins=plugins\n", 0o644)
        put("athena-player", b'#!/bin/sh\nroot=$(dirname "$(readlink -f "$0")")\n'
            b'export LD_LIBRARY_PATH="$root/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"\n'
            b'exec "$root/bin/athena-player" "$@"\n', 0o755)
    print(args.archive)


if __name__ == "__main__":
    main()
