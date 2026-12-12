#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/wait.h>
#include <sys/uio.h>
#include <sys/time.h>
static int sendfd(int s, int fd) { char b = 'x'; struct iovec io = { &b, 1 }; char cb[CMSG_SPACE(sizeof(int))]; memset(cb, 0, sizeof cb);
  struct msghdr m = { 0 }; m.msg_iov = &io; m.msg_iovlen = 1; m.msg_control = cb; m.msg_controllen = sizeof cb; struct cmsghdr *c = CMSG_FIRSTHDR(&m);
  c->cmsg_level = SOL_SOCKET; c->cmsg_type = SCM_RIGHTS; c->cmsg_len = CMSG_LEN(sizeof(int)); memcpy(CMSG_DATA(c), &fd, sizeof(int)); return sendmsg(s, &m, 0); }
static int recvfd(int s) { char b; struct iovec io = { &b, 1 }; char cb[CMSG_SPACE(sizeof(int))]; struct msghdr m = { 0 }; m.msg_iov = &io; m.msg_iovlen = 1; m.msg_control = cb; m.msg_controllen = sizeof cb;
  if (recvmsg(s, &m, 0) < 0) return -1; struct cmsghdr *c = CMSG_FIRSTHDR(&m); int fd = -1; if (c && c->cmsg_type == SCM_RIGHTS) memcpy(&fd, CMSG_DATA(c), sizeof fd); return fd; }
int main() {
    int sv[2]; printf("socketpair %d\n", socketpair(AF_UNIX, SOCK_STREAM, 0, sv));
    write(sv[0], "hello", 5); char b[16] = { 0 }; printf("read %zd %s\n", read(sv[1], b, 16), b);
    int ls = socket(AF_INET, SOCK_STREAM, 0); int one = 1; printf("setsockopt %d\n", setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one));
    struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = 0;
    printf("bind %d listen %d\n", bind(ls, (void*)&a, sizeof a), listen(ls, 4)); socklen_t l = sizeof a; getsockname(ls, (void*)&a, &l); printf("port ok %d len %u\n", a.sin_port != 0, l);
    pid_t p = fork();
    if (!p) { int c = socket(AF_INET, SOCK_STREAM, 0); if (connect(c, (void*)&a, sizeof a)) _exit(2); send(c, "ping", 4, 0); char r[8] = { 0 }; recv(c, r, 8, 0); _exit(r[0] == 'p' ? 0 : 3); }
    struct sockaddr_in pe; l = sizeof pe; int s = accept(ls, (void*)&pe, &l); printf("accept %d fam %d\n", s >= 0, pe.sin_family);
    char r[8] = { 0 }; int n = recv(s, r, 8, 0); printf("recv %d %s\n", n, r); send(s, "pong", 4, 0); int st; waitpid(p, &st, 0); printf("child %d\n", WEXITSTATUS(st));
    struct timeval tv = { 1, 500000 }, g; socklen_t gl = sizeof g; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); getsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &g, &gl); printf("rcvtimeo %ld.%ld len %u\n", (long)g.tv_sec, (long)g.tv_usec, gl);
    int e = 0; gl = sizeof e; getsockopt(s, SOL_SOCKET, SO_ERROR, &e, &gl); printf("so_error %d\n", e);
    char tmp[] = "/tmp/i386sockXXXXXX"; int fd = mkstemp(tmp); write(fd, "fdpass", 6); lseek(fd, 0, 0);
    printf("sendfd %zd\n", sendfd(sv[0], fd)); int nf = recvfd(sv[1]); char fb[8] = { 0 }; printf("recvfd %d read %zd %s\n", nf > 0, read(nf, fb, 8), fb); unlink(tmp);
    int u1 = socket(AF_INET, SOCK_DGRAM, 0), u2 = socket(AF_INET, SOCK_DGRAM, 0); struct sockaddr_in ua = a; ua.sin_port = 0; bind(u2, (void*)&ua, sizeof ua); l = sizeof ua; getsockname(u2, (void*)&ua, &l);
    struct mmsghdr mm[2]; struct iovec io[2] = { { "one", 3 }, { "three", 5 } }; memset(mm, 0, sizeof mm);
    for (int i = 0; i < 2; i++) { mm[i].msg_hdr.msg_name = &ua; mm[i].msg_hdr.msg_namelen = sizeof ua; mm[i].msg_hdr.msg_iov = &io[i]; mm[i].msg_hdr.msg_iovlen = 1; }
    printf("sendmmsg %d lens %u %u\n", sendmmsg(u1, mm, 2, 0), mm[0].msg_len, mm[1].msg_len);
    char rb[2][16] = { { 0 }, { 0 } }; struct iovec ri[2] = { { rb[0], 16 }, { rb[1], 16 } }; struct mmsghdr rm[2]; memset(rm, 0, sizeof rm);
    for (int i = 0; i < 2; i++) { rm[i].msg_hdr.msg_iov = &ri[i]; rm[i].msg_hdr.msg_iovlen = 1; }
    printf("recvmmsg %d %s %s\n", recvmmsg(u2, rm, 2, 0, 0), rb[0], rb[1]);
    struct sockaddr_in fr; l = sizeof fr; sendto(u1, "dg", 2, 0, (void*)&ua, sizeof ua); n = recvfrom(u2, rb[0], 16, 0, (void*)&fr, &l); printf("recvfrom %d fam %d len %u\n", n, fr.sin_family, l);
    struct sockaddr_un un = { AF_UNIX }; strcpy(un.sun_path, "/tmp/i386.sock"); unlink(un.sun_path); int us = socket(AF_UNIX, SOCK_STREAM, 0); printf("unix bind %d\n", bind(us, (void*)&un, sizeof un)); unlink(un.sun_path);
    fcntl(s, F_SETFL, O_NONBLOCK); printf("nonblock recv %zd %s\n", recv(s, r, 8, 0), strerror(errno)); shutdown(s, SHUT_RDWR); printf("shutdown ok\n");
    return 0;
}
