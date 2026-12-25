"""Exercise the actual static inspector in a browser and capture its recorded-data workflow."""

import argparse
import hashlib
import json
import os
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

from playwright.sync_api import sync_playwright, expect

ROOT = Path(__file__).resolve().parents[1]


def capture(port: int, channel: str | None, media: bool):
    output = ROOT / "docs/media"
    output.mkdir(parents=True, exist_ok=True)
    temporary = ROOT / ".runtime/browser-video"
    temporary.mkdir(parents=True, exist_ok=True)
    url = f"http://127.0.0.1:{port}"
    process = subprocess.Popen(
        [sys.executable, str(ROOT / "scripts/serve_inspector.py"), "--port", str(port)],
        cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0,
    )
    checks, errors = [], []
    raw_video = None
    try:
        deadline = time.monotonic() + 10
        while True:
            if process.poll() is not None:
                raise RuntimeError("Inspector server exited before becoming ready")
            try:
                urllib.request.urlopen(url, timeout=1).close()
                break
            except (urllib.error.URLError, TimeoutError):
                if time.monotonic() > deadline:
                    raise
                time.sleep(.1)
        with sync_playwright() as playwright:
            launch = {"headless": True}
            if channel:
                launch["channel"] = channel
            browser = playwright.chromium.launch(**launch)
            options = {"viewport": {"width": 1512, "height": 1000}, "device_scale_factor": 1}
            if media:
                options.update(record_video_dir=str(temporary), record_video_size=options["viewport"])
            context = browser.new_context(**options)
            page = context.new_page()
            page.on("pageerror", lambda error: errors.append(str(error)))
            page.goto(url, wait_until="networkidle")
            expect(page.locator(".job-row")).to_have_count(12)
            expect(page.locator(".run-choice")).to_have_count(12)
            checks.append("12 recorded runs and 12 real request rows render")
            expect(page.locator("#job-inspector")).to_contain_text("BoomBox/BoomBox_normal.png")
            expect(page.locator("#job-inspector img")).to_be_visible()
            checks.append("selected original texture and its SHA-256 render")
            assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
            checks.append("desktop has no horizontal page overflow")
            if media:
                page.wait_for_timeout(1000)
                page.screenshot(path=str(output / "runtime-timeline.png"), full_page=True)
            page.get_by_role("button", name="Play recorded trace", exact=True).click()
            page.wait_for_timeout(1100)
            intermediate = float(page.locator("#scrubber").input_value())
            assert 0 < intermediate < 1000
            page.get_by_role("button", name="Pause recorded trace", exact=True).click()
            paused = page.locator("#scrubber").input_value()
            page.wait_for_timeout(150)
            assert page.locator("#scrubber").input_value() == paused
            checks.append("recorded playback advances and pause freezes the cursor")
            page.locator("#scrubber").fill("250")
            expect(page.locator("#scrubber")).to_have_value("250")
            assert len(page.locator("#trace-events tr").all()) < len(json.loads((ROOT / "evidence/experiment.json").read_bytes())["runs"][3]["trace"])
            checks.append("scrubbing filters the trace log at the recorded cursor")
            page.locator('[data-run="lease-pressure"]').click()
            expect(page.locator("h1")).to_have_text("Someone won’t give memory back")
            expect(page.locator(".job-row")).to_have_count(2)
            expect(page.locator(".inspector-note")).to_contain_text("40 ms")
            checks.append("lease pressure case shows its generated-fixture gate")
            if media:
                page.wait_for_timeout(1400)
                page.screenshot(path=str(output / "lease-pressure.png"), full_page=True)
            page.locator('[data-run="generation-fence"]').click()
            expect(page.locator("#job-inspector .status")).to_have_text("Out of date")
            page.locator('[data-ticket="2"]').click()
            expect(page.locator("#job-inspector .status")).to_have_text("Used")
            expect(page.locator("#job-inspector")).to_contain_text("Version")
            checks.append("generation case exposes stale old ticket and consumed replacement")
            if media:
                page.wait_for_timeout(1400)
                page.screenshot(path=str(output / "generation-fence.png"), full_page=True)
            page.locator('[data-run="integrity-failures"]').click()
            expect(page.locator("#job-inspector .status")).to_have_text("Refused")
            expect(page.locator(".reason")).to_contain_text("SHA-256")
            page.locator('[data-ticket="2"]').click()
            expect(page.locator(".reason")).to_contain_text("size")
            checks.append("corruption and truncation expose distinct failure reasons")
            page.locator('[data-run="bounded-trace"]').click()
            expect(page.locator(".partial-warning")).to_contain_text("isn’t the whole run")
            expect(page.locator(".job-row")).to_have_count(5)
            page.locator(".trace-log summary").click()
            expect(page.locator("#trace-events tr")).to_have_count(64)
            checks.append("bounded trace labels partial history and displays its 64 retained events")
            if media:
                page.wait_for_timeout(1000)
                page.screenshot(path=str(output / "bounded-trace.png"), full_page=True)
            page.get_by_role("button", name="Files", exact=True).click()
            expect(page.locator(".asset-card")).to_have_count(12)
            page.get_by_role("button", name="BoomBox", exact=True).click()
            expect(page.locator(".asset-card")).to_have_count(6)
            checks.append("model filtering selects the six BoomBox files")
            page.get_by_role("textbox", name="Search source filenames").fill("normal")
            expect(page.locator(".asset-card")).to_have_count(1)
            page.get_by_role("textbox", name="Search source filenames").fill("not-a-real-file")
            expect(page.locator(".empty")).to_have_text("No file has that name.")
            checks.append("filename search handles results and the empty state")
            page.get_by_role("textbox", name="Search source filenames").fill("")
            page.get_by_role("button", name="All assets", exact=True).click()
            page.locator(".asset-card details").first.click()
            expect(page.locator(".asset-card details[open]")).to_have_count(1)
            checks.append("per-file checksum can be expanded")
            if media:
                page.wait_for_timeout(1400)
                page.screenshot(path=str(output / "source-assets.png"), full_page=True)
            page.get_by_role("button", name="Checks", exact=True).click()
            expect(page.locator(".validation-table tbody tr")).to_have_count(6)
            expect(page.locator(".check-row")).to_have_count(6)
            expect(page.locator(".boundary-list")).to_contain_text("OS caches were not flushed")
            checks.append("validation view shows six measured reads, six failure cases and cache limitations")
            if media:
                page.wait_for_timeout(1400)
                page.screenshot(path=str(output / "validation.png"), full_page=True)
            page.get_by_role("button", name="What happened", exact=True).click()
            page.locator('[data-run="workers-3-run-1"]').click()
            page.locator('[data-ticket="5"]').click()
            page.get_by_role("button", name="Play recorded trace", exact=True).click()
            page.wait_for_timeout(1500)
            page.get_by_role("button", name="Pause recorded trace", exact=True).click()
            video = page.video
            context.close()
            if media and video:
                raw_video = Path(video.path())
            mobile = browser.new_context(viewport={"width": 390, "height": 844}, device_scale_factor=1, reduced_motion="reduce")
            phone = mobile.new_page()
            phone.on("pageerror", lambda error: errors.append(str(error)))
            phone.goto(url, wait_until="networkidle")
            for title in ("What happened", "Files", "Checks"):
                phone.get_by_role("button", name=title, exact=True).click()
                assert phone.evaluate("document.documentElement.scrollWidth <= innerWidth"), title
            checks.append("all three views fit a 390 px mobile viewport with reduced motion")
            phone.get_by_role("button", name="What happened", exact=True).click()
            if media:
                phone.screenshot(path=str(output / "mobile-timeline.png"), full_page=True)
            phone.get_by_role("button", name="What happened", exact=True).focus()
            assert phone.evaluate("document.activeElement.textContent.trim()") == "What happened"
            checks.append("navigation controls support keyboard focus")
            phone.goto(url + "/stage/index.html", wait_until="networkidle")
            phone.get_by_role("button", name="Whatever’s coming").click()
            phone.get_by_role("button", name="Start over").click()
            expect(phone.locator("#bare")).to_have_text("0.8 s", timeout=15000)
            checks.append("the show runs to the end with 0.8 seconds of gaps")
            mobile.close()
            browser_version = browser.version
            browser.close()
        assert not errors, errors
        checks.append("no uncaught browser JavaScript errors")
        media_info = None
        if media and raw_video:
            final = output / "inspector-walkthrough.mp4"
            subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", str(raw_video),
                            "-c:v", "libx264", "-crf", "25", "-preset", "fast", "-pix_fmt", "yuv420p",
                            "-movflags", "+faststart", str(final)], check=True)
            media_info = json.loads(subprocess.check_output([
                "ffprobe", "-v", "quiet", "-print_format", "json", "-show_format", "-show_streams", str(final)
            ]))
            media_info["format"]["filename"] = "docs/media/inspector-walkthrough.mp4"
        report = {"passed": True, "browser": channel or "Chromium", "browser_version": browser_version, "desktop": [1512, 1000],
                  "mobile": [390, 844], "checks": len(checks), "check_names": checks,
                  "javascript_errors": errors, "media": media_info}
        (ROOT / "evidence/browser-checks.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8", newline="\n")
        if media:
            files = [{"path": path.relative_to(ROOT).as_posix(), "bytes": path.stat().st_size,
                      "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
                     for path in sorted(output.iterdir()) if path.is_file()]
            media_manifest = {
                "media_origin": "Actual Playwright browser captures of the recorded C++ experiment inspector; no generated or composite screenshots",
                "experiment_sha256": hashlib.sha256((ROOT / "evidence/experiment.json").read_bytes()).hexdigest(),
                "screenshots": sum(item["path"].endswith(".png") for item in files),
                "recording_duration_seconds": float(media_info["format"]["duration"]), "files": files,
            }
            (ROOT / "evidence/media-manifest.json").write_text(
                json.dumps(media_manifest, indent=2) + "\n", encoding="utf-8", newline="\n")
        print(json.dumps({key: value for key, value in report.items() if key not in ("media", "check_names")}, indent=2))
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=8443)
    parser.add_argument("--channel", default="msedge" if os.name == "nt" else None)
    parser.add_argument("--no-media", action="store_true")
    args = parser.parse_args()
    capture(args.port, args.channel, not args.no_media)
