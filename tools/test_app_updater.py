#!/usr/bin/env python3
"""Mise à jour intégrée de MAPA Master (AppUpdater) contre un faux GitHub servi en local.

Construit un faux « MAPA Master.app » installé (version N) et un zip de version N+1 comme celui du CI
(ditto -c -k --keepParent, LICENSE à côté), un faux /releases et latest-macos.json, puis pilote la sonde
MapaInteractionProbe --updater : vérification, téléchargement, remplacement du bundle dans un dossier
temporaire. Usage : test_app_updater.py <MapaInteractionProbe>."""
import http.server
import json
import os
import pathlib
import plistlib
import stat
import subprocess
import sys
import tempfile
import threading


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


def make_bundle(parent: pathlib.Path, marker: str) -> pathlib.Path:
    app = parent / "MAPA Master.app"
    macos = app / "Contents" / "MacOS"
    macos.mkdir(parents=True)
    with open(app / "Contents" / "Info.plist", "wb") as f:
        plistlib.dump({"CFBundleShortVersionString": marker, "CFBundleExecutable": "MAPA Master"}, f)
    exe = macos / "MAPA Master"
    exe.write_text("#!/bin/sh\necho " + marker + "\n")
    exe.chmod(0o755)
    return app


def marker(app: pathlib.Path) -> str:
    with open(app / "Contents" / "Info.plist", "rb") as f:
        return plistlib.load(f)["CFBundleShortVersionString"]


def main():
    probe = sys.argv[1]
    with tempfile.TemporaryDirectory(prefix="mapa-updater-") as tmp:
        root = pathlib.Path(tmp)
        www = root / "www"
        www.mkdir()
        installed = make_bundle(root / "Applications", "0.3.5")
        work = root / "work"

        # zip de la version suivante, exactement comme l'étape « Publier » du CI
        staging = root / "staging" / "MAPA-0.3.0-beta-macOS-arm64"
        make_bundle(staging, "0.3.6")
        (staging / "LICENSE").write_text("GPL")
        zip_name = "MAPA-0.3.0-beta-macOS-arm64.zip"
        subprocess.run(["ditto", "-c", "-k", "--keepParent", str(staging), str(www / zip_name)], check=True)

        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), lambda *a, **k: Quiet(*a, directory=str(www), **k))
        port = server.server_address[1]
        threading.Thread(target=server.serve_forever, daemon=True).start()
        base = f"http://127.0.0.1:{port}"
        (www / "latest-macos.json").write_text(json.dumps({"version": "0.3.6", "standalone": zip_name}))
        (www / "missing.json").write_text(json.dumps({"version": "0.3.6", "standalone": "absent.zip"}))
        asset = lambda name, path=None: {"name": name, "browser_download_url": f"{base}/{path or name}"}
        (www / "releases.json").write_text(json.dumps([
            {"tag_name": "v0.2.0-beta.1", "assets": [asset("latest-macos.json", "ancien.json")]},
            {"tag_name": "v0.3.0-beta.1", "assets": [asset(zip_name), asset("latest-macos.json")]},
        ]))
        (www / "releases-missing.json").write_text(json.dumps([
            {"tag_name": "v0.3.0-beta.1", "assets": [asset(zip_name), asset("latest-macos.json", "missing.json")]},
        ]))

        def run(api, current, expect, *extra):
            env = dict(os.environ, MAPA_UPDATE_API_URL=f"{base}/{api}")
            r = subprocess.run([probe, "--updater", current, str(installed), str(work), expect, *extra],
                               env=env, capture_output=True, text=True, timeout=120)
            if r.returncode != 0:
                sys.stdout.write(r.stdout + r.stderr)
                raise SystemExit(f"ÉCHEC : mise à jour {current} attendu {expect} {' '.join(extra)}")
            return r.stdout

        try:
            run("releases.json", "0.3.6", "uptodate")                 # même version publiée : rien à faire
            run("releases.json", "0.3.7", "uptodate")                 # build locale plus récente : rien à faire
            run("releases-missing.json", "0.3.5", "failed")           # manifeste qui vise un zip absent
            run("introuvable.json", "0.3.5", "failed")                # API injoignable (404)
            if marker(installed) != "0.3.5":
                raise SystemExit("ÉCHEC : l'app installée a changé sans installation")
            out = run("releases.json", "0.3.5", "available", "install")
        finally:
            server.shutdown()

        if marker(installed) != "0.3.6":
            raise SystemExit("ÉCHEC : le bundle installé n'a pas été remplacé")
        exe = installed / "Contents" / "MacOS" / "MAPA Master"
        if not exe.stat().st_mode & stat.S_IXUSR:
            raise SystemExit("ÉCHEC : bit d'exécution perdu à la décompression")
        previous = work / "MAPA Master (précédente).app"
        if not previous.is_dir() or marker(previous) != "0.3.5":
            raise SystemExit("ÉCHEC : l'ancienne version n'a pas été mise de côté")
        if any(work.glob("*.zip")):
            raise SystemExit("ÉCHEC : zip temporaire non supprimé")
        print("OK mise à jour intégrée : à jour ×2, échecs ×2, 0.3.5 → 0.3.6 installée,",
              out.strip().splitlines()[-1].split(" ", 2)[-1].strip() or "")


if __name__ == "__main__":
    main()
