#!/usr/bin/env python3
"""Compiles one shard of the recompiled game code (gen/*.c) through ccache, with
the exact command lines CMake will use, so the final APK build finds every object
in the cache. Usage: compile_shard.py compile_commands.json SHARD COUNT [JOBS]"""
import json, os, shlex, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

db, shard, count = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
jobs = int(sys.argv[4]) if len(sys.argv) > 4 else 2
entries = [e for e in json.load(open(db)) if "/gen/" in e["file"].replace("\\", "/")]
# Balance the shards by source size (biggest first, into the lightest shard).
entries.sort(key=lambda e: -os.path.getsize(e["file"]))
bins = [[0, []] for _ in range(count)]
for e in entries:
    b = min(bins, key=lambda x: x[0])
    b[0] += os.path.getsize(e["file"])
    b[1].append(e)
mine = bins[shard][1]
print("%d gen files in all, %d in shard %d (%.1f MB)" % (len(entries), len(mine), shard, bins[shard][0] / 1e6), flush=True)


def build(e):
    args = e.get("arguments") or shlex.split(e["command"])
    out = None
    if "-o" in args:
        out = args[args.index("-o") + 1]
        out = os.path.join(e["directory"], out)
        os.makedirs(os.path.dirname(out), exist_ok=True)
    t = time.time()
    r = subprocess.run(["ccache"] + args, cwd=e["directory"], capture_output=True, text=True)
    return e["file"], r.returncode, r.stderr[-2000:], time.time() - t


fails = 0
done = 0
with ThreadPoolExecutor(jobs) as ex:
    for f, rc, err, dt in ex.map(build, mine):
        done += 1
        print("[%d/%d] %s %.0fs%s" % (done, len(mine), os.path.basename(f), dt, "" if rc == 0 else " FAILED"), flush=True)
        if rc:
            fails += 1
            # Only the error lines: the recompiled code itself must not end up in public logs.
            print("\n".join([l for l in err.splitlines() if "error" in l][:20]), flush=True)
sys.exit(1 if fails else 0)
