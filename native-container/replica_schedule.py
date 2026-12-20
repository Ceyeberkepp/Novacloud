"""One scheduled fanout attempt, serialized by a persistent local advisory lock."""
import argparse
from contextlib import contextmanager
import fcntl
import json
import os
from pathlib import Path
import stat
import sys

from replica_cli import private_path
from replica_fanout import main as fanout_main


class AlreadyRunning(RuntimeError):
    pass


@contextmanager
def state_lock(state):
    path=Path(state)
    private_path(path.parent,directory=True)
    if not path.is_absolute() or path.name in ("",".",".."):
        raise ValueError("invalid state path")
    lock=path.with_name(path.name+".schedule.lock")
    fd=os.open(lock,os.O_CREAT|os.O_RDWR|os.O_NOFOLLOW|os.O_NONBLOCK,0o600)
    try:
        info=os.fstat(fd)
        if (not stat.S_ISREG(info.st_mode) or info.st_uid!=os.getuid()
            or info.st_nlink!=1 or info.st_mode&0o077):
            raise ValueError("private schedule lock required")
        try:
            fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
        except BlockingIOError as exc:
            raise AlreadyRunning() from exc
        yield
    finally:
        os.close(fd)


def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("config","state","source","tenant","volume"):
        parser.add_argument("--"+key,required=True)
    parser.add_argument("--max-bytes",type=int,default=16*1024*1024)
    parser.add_argument("--timeout",type=float,default=15)
    args=parser.parse_args(argv)
    try:
        if os.getuid()==0:
            raise ValueError("dedicated non-root operator required")
        with state_lock(args.state):
            forwarded=[]
            for key in ("config","state","source","tenant","volume","max_bytes","timeout"):
                forwarded.extend(["--"+key.replace("_","-"),str(getattr(args,key))])
            return fanout_main(forwarded)
    except AlreadyRunning:
        print(json.dumps({"complete":False,"status":"already_running","remote_health":"unknown"}))
        return 3
    except (OSError,ValueError):
        print("Schedule lock rejected.",file=sys.stderr)
        return 2


if __name__=="__main__":
    sys.exit(main())
