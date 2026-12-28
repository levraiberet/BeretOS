#!/usr/bin/env python3
"""Compare deux résultats de run.py et signale les régressions au-delà du bruit de mesure.

usage : compare.py avant.json apres.json [--min-rel 0.05] [--force] | compare.py --selftest
Code de retour : 0 rien à signaler, 1 régression, 2 résultats non comparables.
"""
import argparse
import itertools
import json
import sys


def mann_whitney_p(a, b):
    """p bilatéral exact par permutations (petits échantillons), sans dépendance."""
    def u(x, y):
        return sum((i > j) + 0.5 * (i == j) for i in x for j in y)

    pool = a + b
    mean = len(a) * len(b) / 2
    observed = abs(u(a, b) - mean)
    combos = itertools.combinations(range(len(pool)), len(a))
    total = extreme = 0
    for idx in itertools.islice(combos, 200000):
        chosen = set(idx)
        x = [pool[i] for i in idx]
        y = [pool[i] for i in range(len(pool)) if i not in chosen]
        total += 1
        extreme += abs(u(x, y) - mean) >= observed - 1e-9
    return extreme / total


def judge(old, new, min_rel):
    a, b = old["samples"], new["samples"]
    if not old["median"]:
        return "non jugeable", 0.0, ""
    delta = (new["median"] - old["median"]) / abs(old["median"])
    noise = 3 * 1.4826 * max(old["mad"], new["mad"]) / abs(old["median"])
    threshold = max(min_rel, noise)
    if min(len(a), len(b)) >= 4:
        p = mann_whitney_p(a, b)
        significant = p < 0.05
        why = f"seuil {threshold:.0%}, p={p:.3f}"
    else:  # trop peu de mesures pour un test : exiger des plages disjointes
        significant = max(a) < min(b) or max(b) < min(a)
        why = f"seuil {threshold:.0%}, n={len(a)}/{len(b)}"
    if not significant or abs(delta) <= threshold:
        return "dans le bruit", delta, why
    worse = delta > 0 if old["better"] == "lower" else delta < 0
    return ("REGRESSION" if worse else "amélioration"), delta, why


def compare(old, new, min_rel=0.05, force=False):
    om, nm = old["meta"], new["meta"]
    diff = [k for k in ("target", "accel", "cpu", "smp", "mem") if om.get(k) != nm.get(k)]
    if diff and not force:
        print("Non comparables (--force pour passer outre) :", {k: (om.get(k), nm.get(k)) for k in diff})
        return 2
    if om.get("accel") == "tcg":
        print("ATTENTION : QEMU sans KVM, ces chiffres ne valent que pour comparer deux versions entre elles.")
        min_rel = max(min_rel, 0.10)
    print(f"avant : {om.get('image')} {om.get('version')}   après : {nm.get('image')} {nm.get('version')}")
    bad = 0
    previous = {r["name"]: r["status"] for r in old.get("func", [])}
    for r in new.get("func", []):
        was = previous.get(r["name"])
        if was == "pass" and r["status"] in ("fail", "error", "skip"):
            print(f"  REGRESSION  test {r['name']} : réussi -> {r['status']}")
            bad += 1
        elif was in ("fail", "error") and r["status"] == "pass":
            print(f"  corrigé     test {r['name']}")
    for name in previous:
        if new.get("func") and name not in {r["name"] for r in new["func"]}:
            print(f"  REGRESSION  test {name} disparu")
            bad += 1
    for name, o in sorted(old.get("bench", {}).items()):
        n = new.get("bench", {}).get(name)
        if not n or "error" in n or "error" in o:
            print(f"  ?           {name} : mesure manquante ou en erreur")
            continue
        verdict, delta, why = judge(o, n, min_rel)
        print(f"  {verdict:<13} {name:<36} {o['median']:>10} -> {n['median']:>10} {o['unit']:<5} {delta:+.1%} ({why})")
        bad += verdict == "REGRESSION"
    print(f"{bad} régression(s)")
    return 1 if bad else 0


def selftest():
    def r(samples, status="pass"):
        import bench
        return {"meta": {"target": "qemu", "accel": "kvm"}, "func": [{"name": "t", "status": status}],
                "bench": {"x": bench.stat(samples, "ms", "lower")}}

    base = [100, 102, 99, 101, 100, 103, 98, 100]
    assert compare(r(base), r([101, 99, 100, 102, 103, 100, 98, 101])) == 0, "le bruit ne doit pas alerter"
    assert compare(r(base), r([x * 1.3 for x in base])) == 1, "+30 % doit alerter"
    assert compare(r(base), r([x * 0.7 for x in base])) == 0, "une amélioration n'alerte pas"
    assert compare(r(base), r(base, "fail")) == 1, "un test qui casse doit alerter"
    assert compare(r([50, 150, 60, 140, 100]), r([60, 160, 70, 150, 110])) == 0, "mesure très bruitée"
    print("auto-test de compare.py : OK")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("files", nargs="*")
    ap.add_argument("--min-rel", type=float, default=0.05)
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()
    if args.selftest:
        selftest()
    elif len(args.files) == 2:
        data = [json.load(open(f, encoding="utf-8")) for f in args.files]
        sys.exit(compare(*data, min_rel=args.min_rel, force=args.force))
    else:
        ap.error("deux fichiers de résultats attendus")
