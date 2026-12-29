"""Déclaration et exécution des tests."""
import time
import traceback
from concurrent.futures import ThreadPoolExecutor

TESTS = []


class Fail(Exception):
    pass


class Skip(Exception):
    pass


OFFLINE = "ignoré (hors ligne)"


def test(name, phase="parallel", timeout=60, images=("beretos", "alpine"), targets=("qemu", "machine")):
    """phase : first (série, avant tout conteneur), parallel, last (série), destructive (série, QEMU)."""
    def deco(fn):
        TESTS.append(dict(name=name, phase=phase, timeout=timeout, images=images, targets=targets, fn=fn))
        return fn
    return deco


class Ctx:
    """Ce que voit un test : la machine, et des raccourcis qui échouent proprement."""

    def __init__(self, env, spec):
        self.env, self.spec = env, spec
        self.limit = spec["timeout"] * env.slow
        self.deadline = time.monotonic() + self.limit

    def left(self):
        return max(1, self.deadline - time.monotonic())

    def sh(self, script, timeout=None):
        r = self.env.guest.run(script, timeout=min(timeout or self.left(), self.left()))
        if r.timed_out or (r.rc == 255 and self.deadline - time.monotonic() < 2):
            raise Fail(f"délai dépassé ({self.limit}s)\n{r}")
        return r

    def ok(self, script, timeout=None):
        r = self.sh("set -ex\n" + script, timeout)  # -x : la trace dit quelle commande a échoué
        if r.rc:
            raise Fail(str(r))
        return r.out.strip()

    def check(self, cond, message):
        if not cond:
            raise Fail(message)


def run_one(env, spec):
    t0 = time.monotonic()
    res = {"name": spec["name"], "phase": spec["phase"], "status": "pass", "detail": ""}
    try:
        if env.image not in spec["images"]:
            raise Skip(f"sans objet pour l'image {env.image}")
        if env.target not in spec["targets"]:
            raise Skip(f"interdit ou sans objet sur la cible {env.target}")
        res["detail"] = spec["fn"](Ctx(env, spec)) or ""
    except Skip as e:
        res["status"], res["detail"] = "skip", str(e)
    except Fail as e:
        res["status"], res["detail"] = "fail", str(e)
    except Exception:
        res["status"], res["detail"] = "error", traceback.format_exc()[-1500:]
    res["seconds"] = round(time.monotonic() - t0, 1)
    mark = {"pass": "OK    ", "fail": "ECHEC ", "skip": "ignoré", "error": "ERREUR"}[res["status"]]
    first = res["detail"].strip().splitlines()[0][:110] if res["detail"].strip() else ""
    print(f"  {mark} {spec['name']:<24} {res['seconds']:>6.1f}s  {first}", flush=True)
    return res


def run_all(env, jobs, only=None):
    chosen = [t for t in TESTS if not only or t["name"] in only]
    results = []
    for phase in ("first", "parallel", "last", "destructive"):
        group = [t for t in chosen if t["phase"] == phase]
        if phase == "parallel":
            group.sort(key=lambda t: -t["timeout"])  # les plus longs d'abord
        if phase == "parallel" and jobs > 1:
            with ThreadPoolExecutor(jobs) as pool:
                results += list(pool.map(lambda t: run_one(env, t), group))
        else:
            results += [run_one(env, t) for t in group]
    return results
