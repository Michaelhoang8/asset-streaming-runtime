"""Record the local toolchain's verified release digests without machine identifiers."""

import hashlib
import json
import platform
import subprocess
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
release_file = ROOT / ".runtime/toolchain-releases.json"
toolchains = []
for release in json.loads(release_file.read_bytes()):
    for asset in release["assets"]:
        archive = ROOT / ".runtime" / asset["name"]
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        assert f"sha256:{digest}" == asset["digest"]
        assert archive.stat().st_size == asset["size"]
        toolchains.append({
            "repository": release["repo"], "release": release["tag"],
            "archive": asset["name"], "bytes": asset["size"], "sha256": digest,
            "official_release_asset_api": asset["url"], "download_url": asset["browser_download_url"],
            "verification": "Downloaded archive matched the SHA-256 digest in the official GitHub release asset metadata before extraction; rechecked for this record.",
        })
machine = {"os": platform.system(), "release": platform.release(), "machine": platform.machine()}
if platform.system() == "Windows":
    result = subprocess.check_output([
        "powershell", "-NoProfile", "-Command",
        "Get-CimInstance Win32_Processor | Select-Object Name,NumberOfCores,NumberOfLogicalProcessors | ConvertTo-Json -Compress",
    ], text=True)
    machine["cpu"] = json.loads(result)
report = {
    "recorded_at_utc": datetime.now(timezone.utc).isoformat(), "environment": machine,
    "toolchain_archives": toolchains,
    "scope": "Native Windows execution. OS caches were not flushed; local file reads plus SHA-256 are not raw disk throughput. No controlled hardware comparison or total-RSS memory limit is claimed.",
}
(ROOT / "evidence/environment.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8", newline="\n")
print(json.dumps(report, indent=2))
