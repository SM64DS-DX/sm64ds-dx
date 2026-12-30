"""How many test games run at once, shared by every test script of one run (port/tests/full_test.py).

SM64DS_GAME_SLOTS=DIR:N caps the games started by golden.py, golden_extra.py and sweep.py (one process or several)
at N together: each game holds one of DIR/slot0..slotN-1 (flock) while it runs. Unset: no cap here (each script's
own --jobs is the cap, as before).

SM64DS_GAME_FAMILY=PID marks the games started under that process as this run's own: foreign_games() lists the
other test games on the machine (another session's run beside this one).
"""
import contextlib, fcntl, os, subprocess, time

ENV = 'SM64DS_GAME_SLOTS'


def slots():
    """(dir, n) from SM64DS_GAME_SLOTS, or None"""
    spec = os.environ.get(ENV, '')
    if ':' not in spec:
        return None
    d, n = spec.rsplit(':', 1)
    if not n.isdigit() or int(n) < 1:
        return None
    return d, int(n)


@contextlib.contextmanager
def slot():
    """hold one game slot while the block runs (no-op without SM64DS_GAME_SLOTS)"""
    s = slots()
    if s is None:
        yield None
        return
    d, n = s
    os.makedirs(d, exist_ok=True)
    while True:
        for i in range(n):
            f = open(os.path.join(d, 'slot%d' % i), 'a')
            try:
                fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                f.close()
                continue
            try:
                yield i
            finally:
                fcntl.flock(f, fcntl.LOCK_UN)
                f.close()
            return
        time.sleep(0.2)


def foreign_games():
    """test games running now that this run did not start (pids): an sm64ds app process that is not a descendant of
    this process or of SM64DS_GAME_FAMILY. (A process name or command line that merely mentions 'golden' is not a
    game: the old check counted any shell whose command held the word, and so ran one game at a time.)"""
    out = subprocess.run(['ps', '-axo', 'pid=,ppid=,command='], capture_output=True, text=True).stdout
    parent, games = {}, []
    for ln in out.splitlines():
        p = ln.split(None, 2)
        if len(p) < 3 or not p[0].isdigit() or not p[1].isdigit():
            continue
        pid, ppid = int(p[0]), int(p[1])
        parent[pid] = ppid
        exe = p[2].split(' --', 1)[0]
        if exe.endswith('/MacOS/sm64ds') or exe == 'sm64ds' or exe.endswith('/sm64ds'):
            games.append(pid)
    mine = {os.getpid()}
    fam = os.environ.get('SM64DS_GAME_FAMILY', '')
    if fam.isdigit():
        mine.add(int(fam))

    def ours(pid):
        for _ in range(64):
            if pid in mine:
                return True
            if pid <= 1:
                return False
            pid = parent.get(pid, 0)
        return False
    return [g for g in games if not ours(g)]


def auto_jobs():
    """games at a time for this Mac: its performance cores (Apple silicon's perflevel0; else half the logical CPUs),
    at most one per 3 GB of memory, at least 2"""
    def sysctl(k):
        try:
            return int(subprocess.run(['sysctl', '-n', k], capture_output=True, text=True).stdout.strip())
        except (OSError, ValueError):
            return 0
    perf = sysctl('hw.perflevel0.physicalcpu') or max(1, (os.cpu_count() or 2) // 2)
    mem_gb = sysctl('hw.memsize') / 2 ** 30 or 8
    return max(2, min(perf, int(mem_gb // 3)))
