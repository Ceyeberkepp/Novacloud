#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/resource.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>
int main(int argc,char **argv){
    if(getpid()!=1||getuid()!=0||getgid()!=0)return 11;
    int fd=open("/.nova-rootfs",O_RDONLY);if(fd<0)return 12;close(fd);
    if(open("/proc/self/status",O_RDONLY)>=0)return 13;
    if(open("/host-write",O_CREAT|O_WRONLY,0600)>=0||errno!=EROFS)return 14;
    if(socket(AF_INET,SOCK_STREAM,0)>=0||errno!=EPERM)return 15;
    if(syscall(SYS_unshare,0)>=0||errno!=EPERM)return 16;
    if(syscall(SYS_clone,0,0,0,0,0)>=0||errno!=EPERM)return 17;
    char b;if(read(9,&b,1)>=0||errno!=EBADF)return 18;
    if(argc>1&&!strcmp(argv[1],"custom")){
        struct rlimit lim;
        if(getrlimit(RLIMIT_AS,&lim)<0||lim.rlim_cur!=64u*1024u*1024u||lim.rlim_max!=lim.rlim_cur)return 20;
        if(getrlimit(RLIMIT_CPU,&lim)<0||lim.rlim_cur!=2||lim.rlim_max!=2)return 21;
        if(getrlimit(RLIMIT_FSIZE,&lim)<0||lim.rlim_cur!=2u*1024u*1024u)return 22;
        if(getrlimit(RLIMIT_NOFILE,&lim)<0||lim.rlim_cur!=16)return 23;
    }
    const char ok[]="PASS: isolated PID/user namespace, private rootfs, read-only mounts, no sockets, no new namespaces or processes.\n";
    return write(1,ok,sizeof(ok)-1)==sizeof(ok)-1?0:19;
}
