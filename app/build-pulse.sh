#!/bin/sh
# Put PulseAudio (prebuilt Termux packages, aarch64) where the APK expects it:
#   app/src/main/jniLibs/arm64-v8a/libpulseaudio_server.so   the server (executable)
#   app/src/main/assets/pulse.zip                            its libraries (lib/) and modules (modules/)
# Variables: TERMUX_REPO (mirror). Needs python3 and dpkg-deb. Not pinned: takes the repository's current versions.
set -e
cd "$(dirname "$0")/.."
exec python3 - <<'PY'
import hashlib, io, os, re, shutil, subprocess, tempfile, urllib.request, zipfile
repo = os.environ.get("TERMUX_REPO", "https://packages.termux.dev/apt/termux-main")
def get(path):
    return urllib.request.urlopen(repo + "/" + path, timeout=120).read()
pk = {}
for block in get("dists/stable/main/binary-aarch64/Packages").decode().split("\n\n"):
    f = dict(l.split(": ", 1) for l in block.splitlines() if ": " in l and not l.startswith(" "))
    if "Package" in f: pk[f["Package"]] = f
todo, done = ["pulseaudio"], set()
w = tempfile.mkdtemp()
while todo:
    name = todo.pop()
    if name in done: continue
    done.add(name)
    if name not in pk: raise SystemExit("package not in repository: " + name)
    p = pk[name]
    data = get(p["Filename"])
    if hashlib.sha256(data).hexdigest() != p["SHA256"]: raise SystemExit("bad checksum: " + name)
    deb = os.path.join(w, name + ".deb")
    with open(deb, "wb") as o: o.write(data)
    subprocess.check_call(["dpkg-deb", "-x", deb, os.path.join(w, "root")])
    for d in p.get("Depends", "").split(","):
        d = re.split(r"[ (|:]", d.strip())[0]
        if d: todo.append(d)
    print(name, p["Version"])
usr = os.path.join(w, "root/data/data/com.termux/files/usr")
server = os.path.join(usr, "bin/pulseaudio")
with open(server, "rb") as f:
    if f.read(4) != b"\x7fELF": raise SystemExit("bin/pulseaudio is not an ELF binary")
files = {}
for d, _, names in os.walk(os.path.join(usr, "lib")):
    for n in names:
        path = os.path.join(d, n)
        if ".so" not in n or not os.path.isfile(path): continue
        kind = "modules/" if os.path.basename(d) == "modules" else "lib/"
        files[kind + n] = path                      # symlinks are stored as copies, under each name
for need in ("modules/module-native-protocol-unix.so", "modules/module-sles-sink.so"):
    if need not in files: raise SystemExit("missing " + need)
os.makedirs("app/src/main/jniLibs/arm64-v8a", exist_ok=True)
os.makedirs("app/src/main/assets", exist_ok=True)
shutil.copyfile(server, "app/src/main/jniLibs/arm64-v8a/libpulseaudio_server.so")
with zipfile.ZipFile("app/src/main/assets/pulse.zip", "w", zipfile.ZIP_DEFLATED) as z:
    for arc in sorted(files): z.write(files[arc], arc)
shutil.rmtree(w)
print("ok:", len(files), "libraries and modules")
PY
