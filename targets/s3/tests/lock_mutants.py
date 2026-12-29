"""Breaks the PIN on purpose and expects test_lock.c to fail for each. The
sources are copied to a temporary folder, so the working tree is never changed.

    python3 targets/s3/tests/lock_mutants.py [words of the ones to run]
"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]

MUTANTS = [
    ("compare says yes", "    return !differ;", "    return !differ || size;"),
    ("compare looks at the last byte only", "differ |= *p++ ^ *q++;", "differ = *p++ ^ *q++;"),
    ("compare looks at half", "same(lock.job.key, r.hash, sizeof r.hash)", "same(lock.job.key, r.hash, sizeof r.hash / 2)"),
    ("try not counted", "(uint8_t)(r.wrong + (r.wrong < UINT8_MAX))", "r.wrong"),
    ("count goes round", "(r.wrong < UINT8_MAX)", "1"),
    ("count saved after the answer", "        save(&r);\n        if (!vault_kdf_start", "        if (!vault_kdf_start"),
    ("wait not begun after a start", "        waits(now);\n        s3_lock_now(now);", "        s3_lock_now(now);"),
    ("wait not begun after a check broken off", "waits(now); /* Its try is counted, though nobody hears the answer. */", ";"),
    ("no wait after a failed engine", "        waits(now); /* The try counts, or a failure would give one for nothing. */\n", ""),
    ("keys count during the wait", "if (lock.broken || (now < lock.until && lock.wants <= S3_LOCK_PRESENT))", "if (lock.broken)"),
    ("waits stop growing", "{30, 60, 120, 300, 900}", "{30, 60, 120, 300, 300}"),
    ("four tries", "lock.wrong < S3_LOCK_TRIES ? 0", "lock.wrong < S3_LOCK_TRIES - 1 ? 0"),
    ("count kept after the right PIN", "lock.wrong = r->wrong = 0;", "lock.wrong = 0;"),
    ("damaged record opens", "    lock.set = load(&r, &sound);", "    lock.set = load(&r, &sound) && sound;"),
    ("newer format taken", "r->format == FORMAT && ", ""),
    ("few rounds taken", "rounds >= ROUNDS_LEAST && ", ""),
    ("unsaved PIN stays", "s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, &old, had ? sizeof old : 0);", "(void)had;"),
    ("does not lock at a start", "        waits(now);\n        s3_lock_now(now);", "        waits(now);"),
    ("locks beside work", "return lock.owed && !busy && s3_lock_now(now);", "return lock.owed && (busy || true) && s3_lock_now(now);"),
    ("forgets what it owes", "            lock.owed = true;\n", "            return !busy && s3_lock_now(now);\n"),
    ("dark too short", "dark >= (int64_t)seconds[lock.when] * SECOND", "dark + 1 >= (int64_t)seconds[lock.when] * SECOND"),
    ("check speaks at once", "now - lock.key >= UNSAID", "now >= lock.key"),
    ("PIN screen stays", "now - lock.key < IDLE", "now - lock.key < 2 * IDLE"),
    ("digits stay after the clock", "    vault_wipe(lock.typed, sizeof lock.typed);\n    vault_wipe(lock.first, sizeof lock.first);\n    vault_wipe(lock.salt, sizeof lock.salt);\n    lock.count = lock.first_count = 0;", "    lock.first_count = 0;"),
    ("repeats get through", "return event->kind != OS_PRESS && held ? S3_LOCK_KEPT : S3_LOCK_PASS;", "return S3_LOCK_PASS;"),
    ("other keys open the PIN", "if (event->kind != OS_PRESS || (!digit && event->code != S3_KEY_ENTER))", "if (event->kind != OS_PRESS)"),
    ("erases at once", "lock.choice && !again", "false"),
    ("held Enter erases", "    if (event->kind != OS_PRESS)\n        return S3_LOCK_KEPT;\n    lock.twice = 0;", "    lock.twice = 0;"),
    ("erasing offered from the start", "(lock.broken || lock.wrong >= S3_LOCK_TRIES)", "true"),
]


def passes(tree):
    return subprocess.run([tree / "build/host/test_s3_lock"], cwd=tree, capture_output=True, text=True,
                          errors="replace", timeout=600)


def main():
    survivors = 0
    chosen = [m for m in MUTANTS if not sys.argv[1:] or any(a in m[0] for a in sys.argv[1:])]
    with tempfile.TemporaryDirectory() as folder:
        tree = Path(folder)
        shutil.copytree(ROOT / "targets", tree / "targets")
        shutil.copy(ROOT / "Makefile", tree)
        for name in ("apps", "components", "sdk", "tests", "tools", "examples", "store", "updates", "version.txt"):
            (tree / name).symlink_to(ROOT / name)
        path = tree / "targets/s3/lock.c"
        text = path.read_text()
        for what, old, new in [("unmutated", "", "")] + chosen:
            if old:
                assert text.count(old) == 1, (what, text.count(old))
                path.write_text(text.replace(old, new))
            made = subprocess.run(["make", "-C", str(tree), "build/host/test_s3_lock"], capture_output=True, text=True)
            if made.returncode:
                sys.exit(f"{what}: does not build\n{made.stderr[-2000:]}")
            result = passes(tree)
            if old:
                failed = [line for line in (result.stdout + result.stderr).splitlines() if "test_lock.c:" in line]
                caught = failed[0].split("test_lock.c:")[1] if failed else "a crash" if result.returncode else None
                print(f"{what}: {'caught at ' + caught if caught else 'NOT CAUGHT'}", flush=True)
                survivors += not caught
            else:
                assert result.returncode == 0, result.stdout[-2000:]
                print("unmutated: passes", flush=True)
    sys.exit(1 if survivors else 0)


if __name__ == "__main__":
    main()
