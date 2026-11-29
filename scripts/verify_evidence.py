"""Independent standard-library verification of source bytes and recorded runtime traces."""

import argparse
import hashlib
import json
import math
from pathlib import Path


def verify(root: Path, evidence: Path) -> dict:
    checks = []

    def check(condition, label):
        if not condition:
            raise AssertionError(label)
        checks.append(label)

    manifest_path = root / "data/asset-manifest.json"
    manifest = json.loads(manifest_path.read_bytes())
    recorded = json.loads(evidence.read_bytes())
    assets = {row["id"]: row for row in manifest["assets"]}
    check(len(assets) == len(manifest["assets"]) == 12, "12 distinct public source files")
    for item in assets.values():
        payload = (root / item["path"]).read_bytes()
        check(len(payload) == item["bytes"], f"source size: {item['id']}")
        check(hashlib.sha256(payload).hexdigest() == item["sha256"], f"source SHA-256: {item['id']}")
        check(manifest["source_commit"] in item["source_url"], f"pinned source: {item['id']}")
    for item in json.loads((root / "third_party/manifest.json").read_bytes()):
        check(hashlib.sha256((root / item["path"]).read_bytes()).hexdigest() == item["sha256"],
              f"vendored integrity: {item['path']}")
    for item in json.loads((root / "data/provenance/manifest.json").read_bytes()):
        check(hashlib.sha256((root / item["path"]).read_bytes()).hexdigest() == item["sha256"],
              f"original licence metadata: {item['path']}")
    total_bytes = sum(item["bytes"] for item in assets.values())
    check(total_bytes == manifest["total_bytes"] == recorded["real_asset_bytes"], "public byte total")
    check(recorded["source_manifest_sha256"] == hashlib.sha256(manifest_path.read_bytes()).hexdigest(),
          "recorded manifest fingerprint matches checkout")
    check(recorded["source_commit"] == manifest["source_commit"], "recorded source commit")
    check(recorded["cpp_standard"] >= 202002, "compiled as C++20 or newer")
    runs = {run["id"]: run for run in recorded["runs"]}
    check(len(runs) == len(recorded["runs"]) == 12, "12 distinct experiment runs")
    check(sum(len(run["checks"]) for run in runs.values()) == recorded["checks_passed"] == 42,
          "42 experiment checks accounted for")
    for run in runs.values():
        stats, trace = run["statistics"], run["trace"]
        prefix = run["id"]
        check(all(item["passed"] is True for item in run["checks"]), f"{prefix}: all declared checks passed")
        check(0 <= stats["peak_buffer_bytes"] <= run["buffer_budget"], f"{prefix}: peak reservation bound")
        check(stats["buffer_bytes"] == stats["outstanding"] == 0, f"{prefix}: drained shutdown")
        check(len(trace) <= run["trace_capacity"], f"{prefix}: trace capacity")
        check(all(a["sequence"] + 1 == b["sequence"] and a["at_us"] <= b["at_us"]
                  for a, b in zip(trace, trace[1:])), f"{prefix}: ordered trace clock/sequence")
        check(all(0 <= event["buffer_bytes"] <= run["buffer_budget"] for event in trace),
              f"{prefix}: every recorded reservation within budget")
        if stats["trace_dropped"] == 0:
            jobs = {job["ticket"]: job for job in run["jobs"]}
            reserved, peak = 0, 0
            active = set()
            for event in trace:
                ticket = event["ticket"]
                if event["event"] == "read_start":
                    check(ticket not in active, f"{prefix}: ticket {ticket} reserves once")
                    reserved += jobs[ticket]["expected_bytes"]
                    active.add(ticket)
                elif event["event"] == "buffer_released":
                    check(ticket in active, f"{prefix}: ticket {ticket} releases a live reservation")
                    reserved -= jobs[ticket]["expected_bytes"]
                    active.remove(ticket)
                check(reserved == event["buffer_bytes"], f"{prefix}: ledger at trace {event['sequence']}")
                peak = max(peak, reserved)
            check(not active and reserved == 0, f"{prefix}: all reservations paired with release")
            check(peak == stats["peak_buffer_bytes"], f"{prefix}: independently reconstructed peak")
        if run["kind"] == "real-asset-read":
            receipts = {receipt["asset_id"]: receipt for receipt in run["receipts"]}
            check(len(receipts) == len(run["receipts"]) == 12 and receipts.keys() == assets.keys(),
                  f"{prefix}: exactly one receipt per real file")
            for key, receipt in receipts.items():
                check(all(receipt[field] == assets[key][field] for field in ("bytes", "sha256", "origin")),
                      f"{prefix}: independently hashed receipt {key}")
            check(stats["actual_bytes_read"] == total_bytes, f"{prefix}: real disk-read byte total")
            check(all(job["status"] == "taken" for job in run["jobs"]), f"{prefix}: all completions consumed")
            expected = total_bytes / (1024**2) / (run["duration_ms"] / 1000)
            check(math.isclose(run["validated_mib_per_second"], expected), f"{prefix}: throughput arithmetic")
    cancelled = runs["mid-read-cancel"]
    check(cancelled["statistics"]["actual_bytes_read"] == 65536, "cancellation read one actual 64 KiB chunk")
    check(cancelled["jobs"][0]["status"] == "cancelled", "cancelled partial payload has no completion")
    fenced = runs["generation-fence"]["jobs"]
    check([(job["generation"], job["status"]) for job in fenced] == [(1, "stale"), (2, "taken")],
          "only new generation was consumed")
    check(all(job["status"] == "failed" for job in runs["integrity-failures"]["jobs"]),
          "both changed fixture files failed integrity")
    pressure = runs["lease-pressure"]
    releases = [event["at_us"] for event in pressure["trace"] if event["event"] == "buffer_released"]
    starts = [event["at_us"] for event in pressure["trace"] if event["event"] == "read_start"]
    check(len(starts) == len(releases) == 2 and starts[1] >= releases[0],
          "second full-budget read starts after first caller lease release")
    bounded = runs["bounded-trace"]
    check(len(bounded["trace"]) == 64 and bounded["statistics"]["trace_dropped"] > 0,
          "bounded trace intentionally retains a partial tail")
    check(bounded["statistics"]["history_dropped"] == 184, "16 of 200 completion snapshots retained")
    return {"passed": True, "checks": len(checks), "real_asset_files": len(assets),
            "real_asset_bytes": total_bytes, "runs": len(runs),
            "evidence_sha256": hashlib.sha256(evidence.read_bytes()).hexdigest(),
            "method": "Python hashlib over source bytes; independent reservation-ledger replay from C++ trace",
            "limitations": "Checks trace consistency, not absence of all races. Truncated trace tail cannot reconstruct full history.",
            "check_names": checks}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--evidence", type=Path, default=None)
    parser.add_argument("--out", type=Path, default=None)
    args = parser.parse_args()
    report = verify(args.root.resolve(), args.evidence or args.root / "evidence/experiment.json")
    output = args.out or args.root / "evidence/verification.json"
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(json.dumps({key: value for key, value in report.items() if key != "check_names"}, indent=2))
