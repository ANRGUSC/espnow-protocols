"""Build and exercise the C cohort against fixtures pinned to PyWiSim."""

import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import subprocess
from time import monotonic


ROOT = Path(__file__).resolve().parents[1]
COMPONENT = Path("components/cohort")
FIXTURES = ROOT / "fixtures" / "cohort"


def timed(command, phase, subject, ledger):
    started = datetime.now(timezone.utc)
    tick = monotonic()
    result = subprocess.run(command, cwd=ROOT, check=False)
    receipt = {
        "language": "c",
        "protocol": subject,
        "phase": phase,
        "utc_start": started.isoformat(),
        "utc_end": datetime.now(timezone.utc).isoformat(),
        "elapsed_s": monotonic() - tick,
        "command": command,
        "status": result.returncode,
    }
    if ledger:
        with ledger.open("a", encoding="utf-8") as stream:
            stream.write(json.dumps(receipt) + "\n")
    result.check_returncode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", nargs="+", default=["cc"])
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--receipt", type=Path)
    parser.add_argument("--only", help="Compile only one protocol (plus the collection dependencies)")
    options = parser.parse_args()
    pins = json.loads((FIXTURES / "pins.json").read_text(encoding="utf-8"))
    subject = options.only or "all-15"
    slugs = [options.only] if options.only else sorted(pins["fixtures"])
    if len(pins["fixtures"]) != 15:
        raise SystemExit("expected 15 pinned fixtures")
    paths = []
    for slug in slugs:
        path = FIXTURES / f"{slug}.json"
        if hashlib.sha256(path.read_bytes()).hexdigest() != pins["fixtures"][slug]:
            raise SystemExit(f"fixture digest mismatch: {path}")
        paths.append(str(path))
    vendor = COMPONENT / "vendor" / "cjson"
    code = COMPONENT / "protocols"
    if options.only:
        symbol = options.only.replace("-", "_")
        sources = [code / f"{symbol}.c"]
        if symbol in ("bcp_collection", "ctp_collection"):
            sources.extend([code / "beacon_etx.c", code / "collection.c"])
        elif symbol == "beacon_etx":
            sources.append(code / "collection.c")
        select = [f"-DCOHORT_ONE=cohort_{symbol}"]
    else:
        sources = sorted(code.glob("*.c"))
        select = []
    executable = options.output.resolve()
    executable.parent.mkdir(parents=True, exist_ok=True)
    command = options.compiler + [
        "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
        f"-I{(COMPONENT / 'include').as_posix()}",
        f"-I{vendor.as_posix()}",
        *select, "host_sim/cohort_replay.c", (COMPONENT / "values.c").as_posix(),
        (vendor / "cJSON.c").as_posix(), *(source.as_posix() for source in sources),
        "-o", str(executable),
    ]
    timed(command, "host-compile", subject, options.receipt)
    timed([str(executable), *paths], "fixture-replay", subject, options.receipt)


if __name__ == "__main__":
    main()
