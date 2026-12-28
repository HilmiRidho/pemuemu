#!/bin/sh
# pemu install (list) / pemu install NAME [--release R] (download into NAME.img) / pemu remove, against a fake HTTPS proxy that serves a local image list and rootfs.tar.xz:
# no network needed.  Checks: only amd64 + the default variant are listed, no cloud / desktop / BSD, a distro with several releases needs --release when
# stdin is not a terminal, the URL is built from the index path, the rootfs unpacks into the image NAME.img (dev/ left out, no rootfs directory is made), a failed download leaves nothing behind, 'uninstall' is gone.
# The download is checked against the SHA256SUMS of its build directory: a match installs, a wrong hash is refused (nothing left behind), a missing list is refused unless PEMU_ALLOW_UNCHECKED=1.
# usage: tests/integration/install_remote.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
for t in tar xz sha256sum python3 openssl; do command -v $t >/dev/null 2>&1 || { echo "install_remote: $t missing, skipping"; exit 0; }; done
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
P="$(pwd)/$B/pemu"; [ -x "$P" ] || P="$B/pemu"
mkdir -p "$T/home" "$T/rf/usr/bin" "$T/rf/bin" "$T/rf/etc" "$T/rf/dev" "$T/srv/images/debian/trixie/amd64/default/20261118_05:24"
echo ok > "$T/rf/etc/os-release"; echo x > "$T/rf/dev/node"
tar -C "$T/rf" -cf - . | xz > "$T/srv/images/debian/trixie/amd64/default/20261118_05:24/rootfs.tar.xz"
D="$T/srv/images/debian/trixie/amd64/default/20261118_05:24"; ( cd "$D" && sha256sum rootfs.tar.xz > SHA256SUMS )
cat > "$T/srv/index" <<'IDX'
debian;bookworm;amd64;cloud;20261118_05:24;/images/debian/bookworm/amd64/cloud/20261118_05:24/
debian;bookworm;amd64;default;20261118_05:24;/images/debian/bookworm/amd64/default/20261118_05:24/
debian;bookworm;arm64;default;20261118_05:24;/images/debian/bookworm/arm64/default/20261118_05:24/
debian;trixie;amd64;default;20261118_05:24;/images/debian/trixie/amd64/default/20261118_05:24/
alpine;3.9;amd64;default;20261109_13:00;/images/alpine/3.9/amd64/default/20261109_13:00/
alpine;3.10;amd64;default;20261109_13:00;/images/alpine/3.10/amd64/default/20261109_13:00/
freebsd;15.1;amd64;default+ufs;20261117_10:35;/images/freebsd/15.1/amd64/default+ufs/20261117_10:35/
ubuntu;noble;amd64;desktop;20261118_07:42;/images/ubuntu/noble/amd64/desktop/20261118_07:42/
IDX
# pemu's downloader goes through https_proxy (CONNECT).  The fake proxy ends the TLS itself (the certificate is not checked) and serves $T/srv.
cat > "$T/proxy.py" <<'PY'
import os, socketserver, ssl, sys
T = sys.argv[1]
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(T + "/cert.pem", T + "/key.pem")
def headers(f, got=None):
    first = f.readline()
    while True:
        l = f.readline()
        if l in (b"\r\n", b""): break
        if got is not None: got.append(l.strip())
    return first.split()
class H(socketserver.BaseRequestHandler):
    def handle(self):
        f = self.request.makefile("rb", buffering=0)
        got = []
        req = headers(f, got)
        if not req or req[0] != b"CONNECT": return
        with open(T + "/auth", "ab") as log: log.write(b"".join(l + b"\n" for l in got if l.lower().startswith(b"proxy-authorization:")))
        self.request.sendall(b"HTTP/1.1 200 OK\r\n\r\n")
        s = ctx.wrap_socket(self.request, server_side=True)
        path = headers(s.makefile("rb"))[1].decode()
        with open(T + "/urls", "a") as log: log.write("https://" + req[1].decode().rsplit(":", 1)[0] + path + "\n")
        p = T + "/srv" + ("/index" if path == "/meta/1.0/index-system" else path)
        code, body = 404, b""
        if os.path.exists(T + "/empty"): code = 200
        elif os.path.isfile(p): code, body = 200, open(p, "rb").read()
        s.sendall(b"HTTP/1.1 %d X\r\nContent-Length: %d\r\nConnection: close\r\n\r\n" % (code, len(body)) + body)
        try: s.unwrap()
        except OSError: pass
srv = socketserver.ThreadingTCPServer(("127.0.0.1", 0), H); srv.daemon_threads = True
with open(T + "/port.tmp", "w") as f: f.write(str(srv.server_address[1]))
os.rename(T + "/port.tmp", T + "/port")
srv.serve_forever()
PY
openssl req -x509 -newkey rsa:2048 -nodes -subj /CN=test -days 1 -keyout "$T/key.pem" -out "$T/cert.pem" >/dev/null 2>&1 || { echo "install_remote: openssl req failed"; exit 1; }
python3 "$T/proxy.py" "$T" & PX=$!
trap 'kill $PX 2>/dev/null; rm -rf "$T"' EXIT
i=0; while [ ! -f "$T/port" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
[ -f "$T/port" ] || { echo "install_remote: the fake proxy did not start"; exit 1; }
chmod -R a+rX "$T"
export HOME="$T/home" https_proxy="http://127.0.0.1:$(cat "$T/port")" no_proxy=; rc=0
bad() { echo "install_remote: $*"; rc=1; }
out=$("$P" install </dev/null 2>/dev/null)
echo "$out" | grep -q '^  alpine .*3\.10 3\.9' || bad "list: alpine releases (3.10 before 3.9) missing: $out"
echo "$out" | grep -q '^  debian .*trixie bookworm' || bad "list: debian releases missing: $out"
echo "$out" | grep -qE 'freebsd|ubuntu|cloud' && bad "list: freebsd / desktop-only ubuntu / cloud must not be listed: $out"
"$P" install debian </dev/null >/dev/null 2>&1; [ $? = 2 ] || bad "several releases and no tty: want exit 2"
[ -e "$HOME/.pemu/rootfs/debian.img" ] && bad "nothing may be created before a release is chosen"
"$P" install debian --release nope </dev/null >/dev/null 2>&1; [ $? = 1 ] || bad "unknown release: want exit 1"
: > "$T/urls"
out=$("$P" install debian --release trixie </dev/null 2>&1) || bad "install debian --release trixie failed"
echo "$out" | grep -q 'SHA-256 ok' || bad "a matching SHA256SUMS must be reported: $out"
grep -qx 'https://images.linuxcontainers.org/images/debian/trixie/amd64/default/20261118_05:24/SHA256SUMS' "$T/urls" || bad "SHA256SUMS was not fetched: $(cat "$T/urls")"
[ -f "$HOME/.pemu/rootfs/debian.img" ] || bad "no debian.img after the install"
[ -e "$HOME/.pemu/rootfs/debian" ] && bad "a rootfs directory was made: the install must only write the image"
"$P" list 2>/dev/null | grep -q '^debian  *.*debian\.img$' || bad "list does not show debian: $("$P" list 2>&1)"
out=$("$P" login debian /bin/nothing 2>&1); echo "$out" | grep -q 'nothing' || bad "login debian did not run on the image: $out"
grep -qx 'https://images.linuxcontainers.org/images/debian/trixie/amd64/default/20261118_05:24/rootfs.tar.xz' "$T/urls" || bad "wrong download URL: $(cat "$T/urls")"
[ -e "$HOME/.pemu/rootfs/.debian.download" ] && bad "temporary download file left behind"
: > "$T/urls"; "$P" install debian --release trixie </dev/null >/dev/null 2>&1; [ $? = 1 ] || bad "second install: want exit 1"
[ -s "$T/urls" ] && bad "second install touched the network"
"$P" uninstall debian >/dev/null 2>&1; [ $? = 2 ] || bad "'uninstall' must be refused (renamed to remove)"
"$P" remove debian -y >/dev/null 2>&1 || bad "remove failed"
[ -e "$HOME/.pemu/rootfs/debian.img" ] && bad "remove left the image"
Z=0000000000000000000000000000000000000000000000000000000000000000
cp "$D/SHA256SUMS" "$T/sums.good"; echo "$Z  rootfs.tar.xz" > "$D/SHA256SUMS"
out=$("$P" install debian --release trixie </dev/null 2>&1); [ $? = 1 ] || bad "wrong SHA-256: want exit 1"
echo "$out" | grep -q 'SHA-256' || bad "wrong SHA-256: no message: $out"
[ -e "$HOME/.pemu/rootfs/debian.img" ] || [ -e "$HOME/.pemu/rootfs/.debian.download" ] && bad "wrong SHA-256 left files behind"
rm -f "$D/SHA256SUMS"
"$P" install debian --release trixie </dev/null >/dev/null 2>&1; [ $? = 1 ] || bad "no SHA256SUMS: want exit 1"
[ -e "$HOME/.pemu/rootfs/debian.img" ] || [ -e "$HOME/.pemu/rootfs/.debian.download" ] && bad "unchecked download left files behind"
out=$(PEMU_ALLOW_UNCHECKED=1 "$P" install debian --release trixie </dev/null 2>&1) || bad "PEMU_ALLOW_UNCHECKED=1: the install must work"
echo "$out" | grep -q 'warning.*not checked' || bad "no SHA256SUMS: a warning is expected: $out"
"$P" remove debian -y >/dev/null 2>&1 || bad "remove after the unchecked install failed"
cp "$T/sums.good" "$D/SHA256SUMS"
"$P" install alpine --release 3.9 </dev/null >/dev/null 2>&1; [ $? = 1 ] || bad "missing file on the server: want exit 1"
[ -e "$HOME/.pemu/rootfs/alpine.img" ] || [ -e "$HOME/.pemu/rootfs/.alpine.download" ] && bad "failed download left files behind"
# a server that answers 200 with an EMPTY body (captive portal, truncated reply) is a failed download, not an empty image list: it must be reported as such
: > "$T/empty"
out=$("$P" install </dev/null 2>&1); [ $? = 1 ] || bad "empty image list body: want exit 1"
echo "$out" | grep -q 'cannot download' || bad "empty image list body: want 'cannot download', got: $out"
rm -f "$T/empty"
# a proxy URL with user:password (percent-encoded), with and without the scheme: sent as Basic auth on CONNECT
PORT=$(cat "$T/port")
for px in "http://us%40er:p%3Ass@127.0.0.1:$PORT" "us%40er:p%3Ass@127.0.0.1:$PORT"; do
  : > "$T/auth"; https_proxy="$px" "$P" install </dev/null >/dev/null 2>&1 || bad "list through $px failed"
  grep -qx "Proxy-Authorization: Basic $(printf 'us@er:p:ss' | python3 -c 'import base64,sys; print(base64.b64encode(sys.stdin.buffer.read()).decode())')" "$T/auth" || bad "wrong proxy auth for $px: $(cat "$T/auth")"
done
: > "$T/auth"; "$P" install </dev/null >/dev/null 2>&1; [ -s "$T/auth" ] && bad "proxy auth sent without credentials"
[ $rc = 0 ] && echo "install_remote: ok"
exit $rc
