"""Read-only process ownership; a PID alone never establishes identity."""
import ntpath
import threading
import time


class StartupConsoleMonitor:
    """Sample a read-only window query; retain counts only, not captions or paths."""
    def __init__(self, query, baseline, interval=.01, timeout=60):
        if not callable(query) or not 0 < interval <= 1 or not 0 < timeout <= 120:
            raise ValueError('Invalid startup monitor policy')
        self.query, self.baseline = query, set(baseline)
        self.interval, self.timeout = interval, timeout
        self.stop_event = threading.Event()
        self.thread = None
        self.samples, self.unexpected = 0, set()
        self.failed = False
        self.max_gap = 0

    def start(self):
        if self.thread is not None:
            raise RuntimeError('Startup monitor already started')
        self.started = time.monotonic()
        self.thread = threading.Thread(target=self._sample, daemon=True)
        self.thread.start()
        return self

    def _sample(self):
        previous = self.started
        try:
            while not self.stop_event.is_set():
                now = time.monotonic()
                if now - self.started > self.timeout:
                    self.failed = True
                    return
                self.max_gap = max(self.max_gap, now - previous)
                previous = now
                self.unexpected.update(set(self.query()) - self.baseline)
                self.samples += 1
                self.stop_event.wait(self.interval)
        except Exception:
            self.failed = True  # Never log a query exception containing private window data.

    def finish(self):
        if self.thread is None:
            raise RuntimeError('Startup monitor not started')
        self.stop_event.set()
        self.thread.join(timeout=2)
        return dict(samples=self.samples, newWebViewConsoleWindows=len(self.unexpected),
                    maxSampleGapMs=round(self.max_gap * 1000, 3),
                    requestedIntervalMs=self.interval * 1000,
                    verified=not self.failed and not self.thread.is_alive() and self.samples >= 2,
                    scope='sampled WebView diagnostic window visibility during native startup; '
                          'not frame-perfect capture or DPI-warning resolution')


def identity(process):
    pid = process.get("ProcessId")
    created = process.get("CreationTime")
    path = process.get("ExecutablePath")
    if (type(pid) is not int or pid <= 0 or type(created) is not int or created <= 0
            or not isinstance(path, str) or not ntpath.isabs(path)):
        return None
    # CIM creation timestamps have microsecond precision; Win32 FILETIME also
    # contains a sub-microsecond digit. Compare at the shared precision.
    return pid, created // 10, ntpath.normcase(ntpath.normpath(path))


def observe(snapshot, known):
    """Retain proven identities and discover children of currently proven parents.

    An exited parent's numeric ID is not sufficient. In particular, a child
    older than the current parent was spawned by a previous holder of that PID.
    Missing timestamps/paths fail closed. This function never kills processes.
    """
    live = {}
    for process in snapshot:
        key = identity(process)
        if key is not None:
            if key[0] in live:
                raise ValueError("Ambiguous process snapshot")
            live[key[0]] = (key, process)
    owned = set(known)
    while True:
        added = set()
        for key, process in live.values():
            parent = live.get(process.get("ParentProcessId"))
            if parent and parent[0] in owned and key[1] >= parent[0][1]:
                added.add(key)
        if added <= owned:
            return owned
        owned.update(added)


def surviving(snapshot, known):
    known_pids = {key[0] for key in known}
    remaining = []
    for process in snapshot:
        key = identity(process)
        if process.get('ProcessId') in known_pids and key is None:
            raise RuntimeError('Cannot verify whether an observed process survived')
        if key in known:
            remaining.append(key[0])
    return sorted(remaining)


def require_same_identity(expected, actual):
    if expected is None or identity(actual) != expected:
        raise RuntimeError('Refusing termination: process identity changed or is incomplete')
