#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#include <sys/resource.h>
#include <sys/vfs.h>
#include <sys/stat.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>
int main(int argc,char **argv){
    if(getpid()!=1||getuid()!=0||getgid()!=0)return 11;
    struct utsname identity;
    if(uname(&identity)<0||strcmp(identity.nodename,(argc>1&&!strcmp(argv[1],"named"))?"nova-worker-01":"novacloud-guest")||strcmp(identity.domainname,"novacloud"))return 37;
    if(sethostname("changed",7)>=0||errno!=EPERM)return 38;
    int fd=open("/.nova-rootfs",O_RDONLY);if(fd<0)return 12;close(fd);
    if(open("/proc/self/status",O_RDONLY)>=0)return 13;
    if(open("/host-write",O_CREAT|O_WRONLY,0600)>=0||errno!=EROFS)return 14;
    if(socket(AF_INET,SOCK_STREAM,0)>=0||errno!=EPERM)return 15;
    if(syscall(SYS_unshare,0)>=0||errno!=EPERM)return 16;
    if(syscall(SYS_clone,0,0,0,0,0)>=0||errno!=EPERM)return 17;
    struct rlimit self_limit;
    if(syscall(SYS_prlimit64,0,RLIMIT_NOFILE,NULL,&self_limit)<0)return 39;
    if(syscall(SYS_prlimit64,2,RLIMIT_NOFILE,NULL,&self_limit)>=0||errno!=EPERM)return 40;
    char b;if(read(9,&b,1)>=0||errno!=EBADF)return 18;
    if(argc>1&&!strcmp(argv[1],"custom")){
        struct rlimit lim;
        if(getrlimit(RLIMIT_AS,&lim)<0||lim.rlim_cur!=64u*1024u*1024u||lim.rlim_max!=lim.rlim_cur)return 20;
        if(getrlimit(RLIMIT_CPU,&lim)<0||lim.rlim_cur!=2||lim.rlim_max!=2)return 21;
        if(getrlimit(RLIMIT_FSIZE,&lim)<0||lim.rlim_cur!=2u*1024u*1024u)return 22;
        if(getrlimit(RLIMIT_NOFILE,&lim)<0||lim.rlim_cur!=16)return 23;
    }
    if(argc>1&&!strcmp(argv[1],"timeout")){sleep(5);return 23;}
    if(argc>1&&!strcmp(argv[1],"inodes")){
        struct statfs fs;
        if(statfs("/tmp",&fs)<0||fs.f_files!=32)return 45;
    }
    if(argc>1&&!strcmp(argv[1],"scratch")){
        struct rlimit lim;
        if(getrlimit(RLIMIT_AS,&lim)<0||lim.rlim_cur!=64u*1024u*1024u)return 24;
        if(getrlimit(RLIMIT_CPU,&lim)<0||lim.rlim_cur!=2)return 25;
        struct statfs capacity;
        if(statfs("/tmp",&capacity)<0||capacity.f_bsize<=0)return 41;
        if((unsigned long long)capacity.f_blocks*(unsigned long long)capacity.f_bsize!=1048576ull)return 42;
        fd=open("/tmp/guest-data",O_CREAT|O_EXCL|O_WRONLY,0600);
        if(fd<0)return 26;
        if(write(fd,"nova",4)!=4||close(fd)<0)return 27;
        int private_fd=open("/tmp/private-mode",O_CREAT|O_EXCL|O_WRONLY,0666);
        struct stat mode;
        if(private_fd<0||fstat(private_fd,&mode)<0||(mode.st_mode&0777)!=0600)return 43;
        if(close(private_fd)<0||unlink("/tmp/private-mode")<0)return 44;
        if(rename("/tmp/guest-data","/tmp/moved")<0)return 28;
        fd=open("/tmp/moved",O_RDONLY);if(fd<0)return 29;
        char data[4];if(read(fd,data,sizeof(data))!=4||memcmp(data,"nova",4)||close(fd)<0)return 30;
        if(unlink("/tmp/moved")<0)return 31;
        // Fill the 1 MiB scratch filesystem; the next allocation must fail.
        fd=open("/tmp/full",O_CREAT|O_WRONLY,0600);if(fd<0)return 32;
        char page[4096]={0};
        for(unsigned i=0;i<256;i++)if(write(fd,page,sizeof(page))!=sizeof(page))return 33;
        if(close(fd)<0)return 34;
        fd=open("/tmp/overflow",O_CREAT|O_WRONLY,0600);if(fd<0)return 35;
        if(write(fd,page,sizeof(page))>=0||errno!=ENOSPC)return 36;
        close(fd);
    }
    const char ok[]="PASS: isolated PID/user namespace, private rootfs, read-only mounts, no sockets, no new namespaces or processes.\n";
    return write(1,ok,sizeof(ok)-1)==sizeof(ok)-1?0:19;
}
