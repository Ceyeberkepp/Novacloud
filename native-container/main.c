#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <unistd.h>
#include <time.h>

#if !defined(__linux__) || !defined(__x86_64__)
#error This initial runtime requires Linux x86-64.
#endif
static void die(const char *s){perror(s);exit(125);}
static void map_file(const char *path,const char *data){
    int fd=open(path,O_WRONLY|O_CLOEXEC);if(fd<0)die(path);
    size_t len=strlen(data);ssize_t n=write(fd,data,len);
    if(n<0||(size_t)n!=len){if(n>=0)errno=EIO;die(path);}
    if(close(fd)<0)die("close mapping");
}
// Keep internal lifetime pipes out of descriptors 0..2 even when the
// launcher closes a standard stream. Missing streams use /dev/null.
static void reserve_standard_streams(void){
    for(int fd=0;fd<3;fd++){
        if(fcntl(fd,F_GETFD)>=0)continue;
        if(errno!=EBADF)die("inspect standard descriptor");
        int replacement=open("/dev/null",fd==0?O_RDONLY:O_WRONLY);
        if(replacement<0)die("open missing standard stream");
        if(replacement!=fd){
            if(dup2(replacement,fd)<0)die("restore standard stream");
            if(close(replacement)<0)die("close replacement stream");
        }
    }
}
static void root_check(const char *root,uid_t uid){
    struct stat st;
    if(!strcmp(root,"/")){errno=EINVAL;die("dedicated rootfs required");}
    int fd=open(root,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)die("open rootfs");
    if(fstat(fd,&st)<0)die("stat rootfs");
    if(st.st_uid!=uid||(st.st_mode&0022)){errno=EPERM;die("rootfs must be owned by caller and not group/world writable");}
    int marker=openat(fd,".nova-rootfs",O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(marker<0)die("rootfs marker .nova-rootfs");
    if(fstat(marker,&st)<0)die("stat rootfs marker");
    if(!S_ISREG(st.st_mode)||st.st_uid!=uid||(st.st_mode&0022)){errno=EPERM;die("invalid rootfs marker");}
    if(close(marker)<0||close(fd)<0)die("close rootfs");
}
typedef struct {
    unsigned memory_mib,cpu_seconds,wall_seconds,file_mib,fds,tmp_mib,tmp_inodes;
    const char *hostname;
} run_config;
static const run_config default_config={128,3,10,1,32,0,4096,"novacloud-guest"};
static void limits(const run_config *cfg){
    const struct {int kind;rlim_t val;} cap[]={
        {RLIMIT_AS,(rlim_t)cfg->memory_mib*1024u*1024u},
        {RLIMIT_CPU,cfg->cpu_seconds},{RLIMIT_NOFILE,cfg->fds},
        {RLIMIT_CORE,0},{RLIMIT_FSIZE,(rlim_t)cfg->file_mib*1024u*1024u}
    };
    for(size_t i=0;i<sizeof(cap)/sizeof(cap[0]);i++){
        struct rlimit old;if(getrlimit(cap[i].kind,&old)<0)die("getrlimit");
        rlim_t v=old.rlim_max<cap[i].val?old.rlim_max:cap[i].val;
        // Never relax a tighter limit inherited from the launcher.
        if(old.rlim_cur<v)v=old.rlim_cur;
        struct rlimit lim={v,v};if(setrlimit(cap[i].kind,&lim)<0)die("setrlimit");
    }
}
static void drop_privileges(void){
    for(int i=0;i<64;i++)if(prctl(PR_CAPBSET_DROP,i,0,0,0)<0&&errno!=EINVAL)die("drop capability bounding set");
    if(prctl(PR_CAP_AMBIENT,PR_CAP_AMBIENT_CLEAR_ALL,0,0,0)<0)die("clear ambient capabilities");
    struct __user_cap_header_struct hdr={.version=_LINUX_CAPABILITY_VERSION_3,.pid=0};
    struct __user_cap_data_struct data[2]={{0}};
    if(syscall(SYS_capset,&hdr,data)<0)die("drop capabilities");
    if(prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)<0)die("no_new_privs");
}
#define ALLOW(n) BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_##n,0,1),BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW)
static void seccomp_policy(void){
    // Minimal, explicit allowlist. No process creation, networks or privileged syscalls.
    struct sock_filter code[]={
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,arch)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,AUDIT_ARCH_X86_64,1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,nr)),
        ALLOW(read),ALLOW(write),ALLOW(close),ALLOW(fstat),ALLOW(newfstatat),
        ALLOW(lseek),ALLOW(openat),ALLOW(mmap),ALLOW(mprotect),ALLOW(munmap),
        ALLOW(brk),ALLOW(arch_prctl),ALLOW(set_tid_address),ALLOW(set_robust_list),
        ALLOW(rseq),ALLOW(rt_sigaction),ALLOW(rt_sigprocmask),ALLOW(rt_sigreturn),
        // Restrict prlimit64 to the calling process; do not allow a guest to
        // inspect or alter another process even if namespace policy changes.
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_prlimit64,0,6),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,args[0])),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,0,0,3),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,args[0])+4),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,0,0,1),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|(EPERM&SECCOMP_RET_DATA)),
        ALLOW(getrandom),ALLOW(futex),ALLOW(getpid),ALLOW(getppid),
        ALLOW(getuid),ALLOW(geteuid),ALLOW(getgid),ALLOW(getegid),ALLOW(uname),
        ALLOW(clock_gettime),ALLOW(clock_nanosleep),ALLOW(nanosleep),ALLOW(getcwd),
        ALLOW(readlink),ALLOW(readlinkat),ALLOW(access),ALLOW(faccessat2),
        // Ordinary file operations for private bounded /tmp; root remains read-only.
        ALLOW(unlinkat),ALLOW(unlink),ALLOW(mkdirat),ALLOW(mkdir),ALLOW(rmdir),
        ALLOW(renameat),ALLOW(renameat2),ALLOW(rename),ALLOW(getdents64),
        ALLOW(ftruncate),ALLOW(fsync),ALLOW(fdatasync),ALLOW(umask),
        // Report filesystem capacity for bounded scratch storage.
        ALLOW(statfs),ALLOW(fstatfs),
        ALLOW(execve),ALLOW(exit),ALLOW(exit_group),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|(EPERM&SECCOMP_RET_DATA))
    };
    struct sock_fprog p={.len=(unsigned short)(sizeof(code)/sizeof(code[0])),.filter=code};
    if(prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&p)<0)die("seccomp");
}
#undef ALLOW

static volatile sig_atomic_t child_pidfd = -1;
static volatile sig_atomic_t timed_out;
static void stop_child(int sig){
    if(sig==SIGALRM)timed_out=1;
    int saved_errno=errno;
    if(child_pidfd>=0)syscall(SYS_pidfd_send_signal,(int)child_pidfd,SIGKILL,NULL,0);
    errno=saved_errno;
}
static void supervise(pid_t child,unsigned wall_seconds,int lifetime_fd){
    int pidfd=(int)syscall(SYS_pidfd_open,child,0);
    if(pidfd<0){kill(child,SIGKILL);die("open guest pidfd");}
    child_pidfd=(sig_atomic_t)pidfd;
    struct sigaction sa={.sa_handler=stop_child};
    sigemptyset(&sa.sa_mask);
    if(sigaction(SIGALRM,&sa,NULL)<0||sigaction(SIGTERM,&sa,NULL)<0||sigaction(SIGINT,&sa,NULL)<0){
        kill(child,SIGKILL);die("supervision");
    }
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals,SIGALRM);
    sigaddset(&signals,SIGTERM);
    sigaddset(&signals,SIGINT);
    struct timespec started,finished;
    if(clock_gettime(CLOCK_MONOTONIC,&started)<0){kill(child,SIGKILL);die("start guest clock");}
    alarm(wall_seconds);
    if(sigprocmask(SIG_UNBLOCK,&signals,NULL)<0){
        kill(child,SIGKILL);die("unblock supervisor signals");
    }
    int status;struct rusage usage={0};
    while(wait4(child,&status,0,&usage)<0){if(errno==EINTR)continue;die("wait4");}
    // The pidfd cannot target a recycled PID after wait4 reaps the guest.
    alarm(0);
    if(sigprocmask(SIG_BLOCK,&signals,NULL)<0)die("block completed supervisor signals");
    child_pidfd=-1;close(pidfd);close(lifetime_fd);
    if(clock_gettime(CLOCK_MONOTONIC,&finished)<0)die("finish guest clock");
    uint64_t elapsed_us=(uint64_t)(finished.tv_sec-started.tv_sec)*1000000ull;
    if(finished.tv_nsec>=started.tv_nsec)elapsed_us+=(uint64_t)(finished.tv_nsec-started.tv_nsec)/1000u;
    else elapsed_us-=(uint64_t)(started.tv_nsec-finished.tv_nsec)/1000u;
    // Linux reports ru_maxrss in KiB; CPU usage is measured, not estimated.
    fprintf(stderr,"nova-usage user_us=%llu system_us=%llu peak_rss_kib=%ld timed_out=%d elapsed_us=%llu\n",
        (unsigned long long)usage.ru_utime.tv_sec*1000000ull+(unsigned long long)usage.ru_utime.tv_usec,
        (unsigned long long)usage.ru_stime.tv_sec*1000000ull+(unsigned long long)usage.ru_stime.tv_usec,
        usage.ru_maxrss,(int)timed_out,(unsigned long long)elapsed_us);
    if(timed_out)exit(124);
    if(WIFEXITED(status))exit(WEXITSTATUS(status));
    if(WIFSIGNALED(status))exit(128+WTERMSIG(status));
    exit(125);
}
static void guest(const char *root,char **argv,const run_config *cfg,int lifetime_read,int lifetime_write){
    if(prctl(PR_SET_PDEATHSIG,SIGKILL,0,0,0)<0)die("parent death signal");
    // Parent may have died before PR_SET_PDEATHSIG. The pipe is held open
    // by the supervisor for its lifetime, and is never inherited by guest code.
    close(lifetime_write);
    char byte;
    if(read(lifetime_read,&byte,1)!=-1||errno!=EAGAIN){errno=ECHILD;die("supervisor disappeared");}
    close(lifetime_read);
    // All mounts are confined to a private mount namespace. Nonrecursive bind excludes submounts.
    if(mount(NULL,"/",NULL,MS_REC|MS_PRIVATE,NULL)<0)die("private mount tree");
    if(mount(root,root,NULL,MS_BIND,NULL)<0)die("bind rootfs");
    if(mount(NULL,root,NULL,MS_BIND|MS_REMOUNT|MS_RDONLY|MS_NODEV|MS_NOSUID,NULL)<0)die("read-only rootfs");
    if(chdir(root)<0)die("chdir rootfs");
    if(syscall(SYS_pivot_root,".",".")<0)die("pivot_root");
    if(umount2(".",MNT_DETACH)<0)die("detach old root");
    if(chdir("/")<0)die("chdir /");
    if(cfg->tmp_mib){
        struct stat st;
        if(lstat("/tmp",&st)<0)die("guest /tmp mountpoint");
        if(!S_ISDIR(st.st_mode)){errno=ENOTDIR;die("guest /tmp must be a directory");}
        char options[100];
        snprintf(options,sizeof(options),"size=%um,nr_inodes=%u,mode=1777",cfg->tmp_mib,cfg->tmp_inodes);
        if(mount("tmpfs","/tmp","tmpfs",MS_NODEV|MS_NOSUID|MS_NOEXEC,options)<0)die("private tmpfs");
    }
    // Reject inherited sockets and directory handles on standard streams:
    // otherwise guest read/write/openat could bypass network/rootfs isolation.
    // Raw block devices also bypass the read-only root mount.
    for(int fd=0;fd<3;fd++){
        struct stat st;
        if(fstat(fd,&st)<0){if(errno==EBADF)continue;die("inspect standard stream");}
        // Only null and zero character devices are safe inherited streams.
        // A host TTY, raw memory or other device is not a guest resource.
        bool safe_char=S_ISCHR(st.st_mode)&&major(st.st_rdev)==1u&&
            (minor(st.st_rdev)==3u||minor(st.st_rdev)==5u);
        if(!S_ISREG(st.st_mode)&&!S_ISFIFO(st.st_mode)&&!safe_char){
            errno=EPERM;die("unsafe inherited standard stream");
        }
    }
    if(syscall(SYS_close_range,3u,~0u,0u)<0)die("close inherited descriptors");
    // Guest programs start with a clean signal mask, independent of the launcher.
    sigset_t empty;
    sigemptyset(&empty);
    if(sigprocmask(SIG_SETMASK,&empty,NULL)<0)die("reset guest signal mask");
    // execve preserves ignored dispositions; do not inherit launcher policy.
    struct sigaction guest_action={.sa_handler=SIG_DFL};
    sigemptyset(&guest_action.sa_mask);
    for(int sig=1;sig<NSIG;sig++){
        if(sig==SIGKILL||sig==SIGSTOP)continue;
        if(sigaction(sig,&guest_action,NULL)<0&&errno!=EINVAL)die("reset guest signal disposition");
    }
    // Do not inherit an arbitrary launcher file-creation mask.
    umask(0077);
    limits(cfg);drop_privileges();seccomp_policy();
    char *const env[]={"PATH=/bin:/usr/bin","HOME=/","LANG=C",NULL};
    execve(argv[0],argv,env);die("guest exec");
}
static void usage(const char *name){
    fprintf(stderr,"Usage: %s [--memory-mib N] [--cpu-seconds N] [--wall-seconds N] "
        "[--file-mib N] [--fds N] [--tmp-mib 0..64] [--tmp-inodes 16..4096] [--hostname NAME] /dedicated/rootfs /absolute/guest-program [args...]\n",name);
}
static bool valid_hostname(const char *s){
    size_t n=strlen(s);
    if(!n||n>63||s[0]=='-'||s[n-1]=='-')return false;
    for(size_t i=0;i<n;i++){
        char ch=s[i];
        if(!((ch>='a'&&ch<='z')||(ch>='0'&&ch<='9')||ch=='-'))return false;
    }
    return true;
}
static bool parse_uint(const char *s,unsigned min,unsigned max,unsigned *out){
    if(!*s)return false;
    unsigned val=0;
    for(;*s;s++){
        if(*s<'0'||*s>'9')return false;
        unsigned digit=(unsigned)(*s-'0');
        if(val>max/10u||(val==max/10u&&digit>max%10u))return false;
        val=val*10u+digit;
    }
    if(val<min)return false;
    *out=val;return true;
}
int main(int argc,char **argv){
    run_config cfg=default_config;
    int arg=1;
    while(arg<argc&&!strncmp(argv[arg],"--",2)){
        const char *option=argv[arg++];
        if(!strcmp(option,"--"))break;
        if(!strcmp(option,"--help")){usage(argv[0]);return 0;}
        if(!strcmp(option,"--hostname")){
            if(arg>=argc||!valid_hostname(argv[arg])){
                fputs("Invalid guest hostname\n",stderr);return 2;
            }
            cfg.hostname=argv[arg++];continue;
        }
        unsigned *field=NULL,min=1,max=0;
        if(!strcmp(option,"--memory-mib")){field=&cfg.memory_mib;min=16;max=4096;}
        else if(!strcmp(option,"--cpu-seconds")){field=&cfg.cpu_seconds;max=3600;}
        else if(!strcmp(option,"--wall-seconds")){field=&cfg.wall_seconds;max=86400;}
        else if(!strcmp(option,"--file-mib")){field=&cfg.file_mib;max=1024;}
        else if(!strcmp(option,"--fds")){field=&cfg.fds;min=3;max=1024;}
        else if(!strcmp(option,"--tmp-mib")){field=&cfg.tmp_mib;min=0;max=64;}
        else if(!strcmp(option,"--tmp-inodes")){field=&cfg.tmp_inodes;min=16;max=4096;}
        if(!field||arg>=argc||!parse_uint(argv[arg],min,max,field)){
            fprintf(stderr,"Invalid resource option: %s\n",option);usage(argv[0]);return 2;
        }
        arg++;
    }
    if(argc-arg<2||argv[arg+1][0]!='/'){usage(argv[0]);return 2;}
    uid_t uid=getuid();gid_t gid=getgid();
    if(!uid||!gid||uid!=geteuid()||gid!=getegid()){fputs("Run as an unprivileged user, not root or setuid/setgid.\n",stderr);return 125;}
    // A blocked or ignored inherited signal must not disable the wall timeout.
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals,SIGALRM);
    sigaddset(&signals,SIGTERM);
    sigaddset(&signals,SIGINT);
    // Explicitly retain child exit status even if the launcher ignored SIGCHLD.
    struct sigaction child_action={.sa_handler=SIG_DFL};
    sigemptyset(&child_action.sa_mask);
    if(sigaction(SIGCHLD,&child_action,NULL)<0)die("reset SIGCHLD");
    if(sigprocmask(SIG_BLOCK,&signals,NULL)<0)die("block supervisor signals during setup");
    reserve_standard_streams();
    char *root=realpath(argv[arg],NULL);if(!root)die("resolve rootfs");
    root_check(root,uid);
    if(unshare(CLONE_NEWUSER)<0)die("user namespace");
    char map[80];snprintf(map,sizeof(map),"0 %lu 1\n",(unsigned long)uid);map_file("/proc/self/uid_map",map);
    map_file("/proc/self/setgroups","deny");snprintf(map,sizeof(map),"0 %lu 1\n",(unsigned long)gid);map_file("/proc/self/gid_map",map);
    if(unshare(CLONE_NEWNS|CLONE_NEWPID|CLONE_NEWNET|CLONE_NEWUTS|CLONE_NEWIPC)<0)die("guest namespaces");
    if(sethostname(cfg.hostname,strlen(cfg.hostname))<0)die("guest hostname");
    if(setdomainname("novacloud",sizeof("novacloud")-1)<0)die("guest domain name");
    int lifetime[2];
    if(pipe2(lifetime,O_CLOEXEC|O_NONBLOCK)<0)die("supervisor pipe");
    pid_t child=fork();if(child<0)die("fork guest");
    if(child==0)guest(root,&argv[arg+1],&cfg,lifetime[0],lifetime[1]);
    close(lifetime[0]);
    free(root);supervise(child,cfg.wall_seconds,lifetime[1]);
    return 125;
}
