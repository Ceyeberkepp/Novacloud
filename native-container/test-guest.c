#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>
int main(void){
    if(getpid()!=1||getuid()!=0||getgid()!=0)return 11;
    int fd=open("/.nova-rootfs",O_RDONLY);if(fd<0)return 12;close(fd);
    if(open("/proc/self/status",O_RDONLY)>=0)return 13;
    if(open("/host-write",O_CREAT|O_WRONLY,0600)>=0||errno!=EROFS)return 14;
    if(socket(AF_INET,SOCK_STREAM,0)>=0||errno!=EPERM)return 15;
    if(syscall(SYS_unshare,0)>=0||errno!=EPERM)return 16;
    if(syscall(SYS_clone,0,0,0,0,0)>=0||errno!=EPERM)return 17;
    char b;if(read(9,&b,1)>=0||errno!=EBADF)return 18;
    const char ok[]="PASS: isolated PID/user namespace, private rootfs, read-only mounts, no sockets, no new namespaces or processes.\n";
    return write(1,ok,sizeof(ok)-1)==sizeof(ok)-1?0:19;
}
