const app = document.querySelector("#app");
const escapeHTML = (value) =>
  String(value).replace(
    /[&<>"']/g,
    (char) =>
      ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[
        char
      ],
  );
const fmt = (value, digits = 2) =>
  Number(value).toLocaleString("en-CA", {
    maximumFractionDigits: digits,
    minimumFractionDigits: digits,
  });
const mib = (value) => `${fmt(value / 1048576)} MiB`;
const shortName = (id) =>
  id
    .split("/")
    .at(-1)
    .replace(/^(BoomBox|WaterBottle)_?/, "") || id.split("/").at(-1);
const modelName = (id) =>
  id.includes("/") ? id.split("/")[0] : "generated fixture";
let evidence, manifest, verification;
let view = "timeline",
  runId = "workers-3-run-1",
  selectedTicket = 5,
  cursor = 1,
  playing = false;
let modelFilter = "All assets",
  search = "",
  playbackFrame = 0;

async function loadJSON(path) {
  const response = await fetch(path);
  if (!response.ok) throw new Error(`${path}: HTTP ${response.status}`);
  return response.json();
}
function run() {
  return evidence.runs.find((item) => item.id === runId);
}
function source(id) {
  return manifest.assets.find((item) => item.id === id);
}
function bounds(item = run()) {
  return {
    start: item.statistics.trace_dropped ? item.trace[0].at_us : 0,
    end: Math.max(1, item.trace.at(-1).at_us),
  };
}
function position(at, item = run()) {
  const { start, end } = bounds(item);
  return Math.max(0, Math.min(100, ((at - start) / (end - start)) * 100));
}
function cursorTime() {
  const { start, end } = bounds();
  return start + cursor * (end - start);
}
function stopPlayback() {
  playing = false;
  cancelAnimationFrame(playbackFrame);
}
function selectRun(id) {
  stopPlayback();
  runId = id;
  selectedTicket = run().jobs[0].ticket;
  cursor = 1;
  render();
}
function render() {
  document
    .querySelectorAll("[data-view]")
    .forEach((button) =>
      button.classList.toggle("active", button.dataset.view === view),
    );
  if (view === "timeline") renderTimeline();
  else if (view === "assets") renderAssets();
  else renderValidation();
}
function renderRail() {
  let html =
    '<aside class="run-rail" aria-label="Recorded runs"><div class="rail-heading"><p class="eyebrow">Capture set</p><strong>12<span>recorded runs</span></strong></div>';
  let previous = "";
  for (const item of evidence.runs) {
    const group =
      item.kind === "real-asset-read"
        ? `${item.workers} worker${item.workers === 1 ? "" : "s"} · real assets`
        : "Controlled failures";
    if (group !== previous) html += `<p class="rail-group">${group}</p>`;
    previous = group;
    const title =
      item.kind === "real-asset-read"
        ? `Capture 0${item.id.at(-1)}`
        : item.title
            .replace("Retained lease pressure", "Lease pressure")
            .replace("Cancel after a disk chunk", "Mid-read cancellation")
            .replace("Invalidate before publication", "Generation fence")
            .replace("Corruption and truncation", "Integrity failures")
            .replace("Shutdown with pinned memory", "Shutdown pressure")
            .replace("Bounded diagnostic history", "Bounded trace");
    const mobilePrefix =
      item.kind === "real-asset-read"
        ? `<span class="mobile-run-prefix">${item.workers}W · </span>`
        : "";
    html += `<button class="run-choice ${item.id === runId ? "active" : ""}" data-run="${item.id}" aria-label="${escapeHTML(item.title)}" aria-pressed="${item.id === runId}"><span>${mobilePrefix}${title}</span><small>${fmt(item.duration_ms, 1)} ms</small></button>`;
  }
  return (
    html +
    '<p class="rail-note">Real asset runs read original Khronos files.<br><br>Fault runs use generated fixtures and explicit test gates.</p></aside>'
  );
}
function segment(from, to, cssClass) {
  const left = position(from),
    right = position(to);
  return `<span class="segment ${cssClass}" style="left:${left}%;width:${Math.max(0.12, right - left)}%"></span>`;
}
function jobBar(job) {
  const events = run().trace.filter((event) => event.ticket === job.ticket);
  const time = (name) => events.find((event) => event.event === name)?.at_us;
  const q = time("queued"),
    read = time("read_start"),
    ready = time("ready"),
    taken = time("taken"),
    released = time("buffer_released");
  const terminal = events.find((event) =>
    ["failed", "cancelled", "stale"].includes(event.event),
  );
  const end = terminal?.at_us ?? taken ?? bounds().end;
  let html = "";
  if (q !== undefined) html += segment(q, read ?? end, "queued");
  if (read !== undefined)
    html += segment(
      read,
      ready ?? terminal?.at_us ?? released ?? end,
      "reading",
    );
  if (ready !== undefined)
    html += segment(ready, taken ?? terminal?.at_us ?? end, "ready");
  if (taken !== undefined && released !== undefined)
    html += segment(taken, released, "held");
  if (terminal || taken !== undefined)
    html += `<span class="terminal ${terminal?.event ?? "taken"}" style="left:${position(end)}%"></span>`;
  return html + `<span class="cursor" style="left:${cursor * 100}%"></span>`;
}
function renderTimeline() {
  const item = run(),
    stats = item.statistics;
  const selected =
    item.jobs.find((job) => job.ticket === selectedTicket) || item.jobs[0];
  selectedTicket = selected.ticket;
  const ticks = [0, 0.25, 0.5, 0.75, 1]
    .map((fraction) => {
      const { start, end } = bounds();
      return `<span>${fmt((start + fraction * (end - start)) / 1000, 1)}</span>`;
    })
    .join("");
  app.innerHTML = `<div class="workspace">${renderRail()}<section class="content">
    <div class="run-heading"><div><p class="eyebrow">${item.kind === "real-asset-read" ? "Khronos / CC0 / original files" : "Generated fixture / controlled failure"}</p><h1>${escapeHTML(item.title)}</h1><p class="subtitle">${item.workers} worker threads · ${mib(item.buffer_budget)} payload budget · ${item.chunk_bytes / 1024} KiB chunks</p></div>
      <div class="run-numbers"><div><strong>${fmt(item.duration_ms, 1)}<small> ms</small></strong><span>WALL TIME</span></div><div><strong>${mib(stats.peak_buffer_bytes).replace(" MiB", "")}<small> MiB</small></strong><span>PEAK RESERVED</span></div><div><strong>${stats.accepted}</strong><span>ACCEPTED</span></div></div>
    </div>
    ${stats.trace_dropped ? `<div class="partial-warning">Partial trace · ${stats.trace_dropped.toLocaleString()} older events evicted. Showing ${item.trace.length} retained events and ${item.jobs.length} retained tickets; this is not the full execution.</div>` : ""}
    <div class="timeline-layout"><div class="trace-main">
      <div class="toolbar"><button class="play" id="play" aria-label="Play recorded trace">▶</button><span class="time-label" id="cursor-time">${fmt(cursorTime() / 1000, 2)} ms</span><input id="scrubber" aria-label="Recorded trace position" type="range" min="0" max="1000" value="${cursor * 1000}"><span class="recorded">REPLAY / 8 SEC</span></div>
      <div class="timeline"><div class="timeline-axis"><span class="axis-title">REQUEST / WORKER</span><div class="axis-ticks">${ticks}</div></div>
      ${item.jobs.map((job) => `<button class="job-row ${job.ticket === selectedTicket ? "selected" : ""}" data-ticket="${job.ticket}" aria-label="Inspect ${escapeHTML(job.asset_id)} ticket ${job.ticket}" aria-pressed="${job.ticket === selectedTicket}"><span class="job-label"><span class="ticket-no">${String(job.ticket).padStart(2, "0")}</span><span class="name">${escapeHTML(shortName(job.asset_id))}<small>${escapeHTML(modelName(job.asset_id))} / ${job.worker < 0 ? "not dispatched" : "W" + job.worker}</small></span></span><span class="job-track">${jobBar(job)}</span></button>`).join("")}
      </div><div class="legend"><span>Queued</span><span class="read">Read + hash</span><span class="verified">Ready</span><span class="held">Client lease</span><span class="failure">Rejected result</span></div>
      <section class="memory-panel"><div class="section-title"><h2>Payload reservations</h2><span>${mib(item.buffer_budget)} CAP / ${mib(stats.buffer_bytes)} AT END</span></div><div id="memory-chart">${memorySVG()}</div><p class="memory-note">Includes untaken completions and caller-held leases. Excludes OS cache and process overhead.</p></section>
      <details class="trace-log"><summary>Trace log <span id="trace-count">${item.trace.length} retained events</span></summary><div class="trace-window"><table class="trace-table"><thead><tr><th>Time / ms</th><th>Event</th><th>Ticket</th><th>Reserved</th></tr></thead><tbody id="trace-events">${traceRows()}</tbody></table></div></details>
    </div><aside class="inspector" id="job-inspector" aria-label="Selected request">${inspectorHTML(selected)}</aside></div>
  </section></div>`;
  if (matchMedia("(max-width: 950px)").matches) {
    const rail = app.querySelector(".run-rail");
    const selectedRun = rail.querySelector(".active");
    rail.scrollLeft =
      selectedRun.offsetLeft -
      rail.offsetLeft -
      rail.clientWidth / 2 +
      selectedRun.clientWidth / 2;
  }
  app
    .querySelectorAll("[data-run]")
    .forEach((button) =>
      button.addEventListener("click", () => selectRun(button.dataset.run)),
    );
  app.querySelectorAll("[data-ticket]").forEach((button) =>
    button.addEventListener("click", () => {
      selectedTicket = Number(button.dataset.ticket);
      app.querySelectorAll("[data-ticket]").forEach((row) => {
        row.classList.toggle(
          "selected",
          Number(row.dataset.ticket) === selectedTicket,
        );
        row.setAttribute(
          "aria-pressed",
          String(Number(row.dataset.ticket) === selectedTicket),
        );
      });
      document.querySelector("#job-inspector").innerHTML = inspectorHTML(
        run().jobs.find((job) => job.ticket === selectedTicket),
      );
    }),
  );
  document.querySelector("#scrubber").addEventListener("input", (event) => {
    stopPlayback();
    cursor = Number(event.target.value) / 1000;
    updateCursor();
  });
  document.querySelector("#play").addEventListener("click", togglePlayback);
}
function memorySVG() {
  const item = run(),
    { start, end } = bounds(),
    width = 620,
    height = 94;
  const x = (at) => 38 + ((at - start) / (end - start)) * (width - 44);
  const y = (bytes) => 10 + (1 - bytes / item.buffer_budget) * (height - 16);
  let line = `M38,${y(item.statistics.trace_dropped ? item.trace[0].buffer_bytes : 0)}`;
  for (const event of item.trace)
    line += ` H${x(event.at_us)} V${y(event.buffer_bytes)}`;
  line += ` H${width - 6}`;
  const area = `${line} L${width - 6},${height} L38,${height} Z`;
  return `<svg class="memory-plot" viewBox="0 0 ${width} 116" preserveAspectRatio="none" role="img" aria-label="Recorded payload reservations, peak ${mib(item.statistics.peak_buffer_bytes)}, cap ${mib(item.buffer_budget)}"><defs><linearGradient id="memory-fill" x1="0" y1="0" x2="0" y2="1"><stop offset="0%" stop-color="#bdd98b" stop-opacity=".22"/><stop offset="100%" stop-color="#bdd98b" stop-opacity=".02"/></linearGradient></defs><path d="M38,10 H614" stroke="#65734b" stroke-dasharray="3 4"/><path d="M38,49 H614 M38,88 H614" stroke="#2d3a35"/><text x="0" y="14">${fmt(item.buffer_budget / 1048576, 0)}</text><text x="0" y="53">${fmt(item.buffer_budget / 2097152, 0)}</text><text x="0" y="92">0</text><path d="${area}" fill="url(#memory-fill)"/><path d="${line}" fill="none" stroke="#c5dd98" stroke-width="1.6"/><line id="memory-cursor" x1="${x(cursorTime())}" x2="${x(cursorTime())}" y1="4" y2="96" stroke="#e6edb8" opacity=".6"/><text x="38" y="112">${fmt(start / 1000, 1)} ms</text><text x="614" y="112" text-anchor="end">${fmt(end / 1000, 1)} ms</text></svg>`;
}
function inspectorHTML(job) {
  const asset = source(job.asset_id);
  const receipt = run().receipts.find((item) => item.asset_id === job.asset_id);
  const png = asset?.path.endsWith(".png");
  return `<p class="eyebrow">Ticket ${String(job.ticket).padStart(2, "0")} / final state</p><h2>${escapeHTML(job.asset_id)}</h2><span class="status ${job.status}">${job.status}</span><div class="texture-preview">${png ? `<img src="${asset.path}" alt="Original ${escapeHTML(shortName(asset.id))} texture from ${asset.model}">` : `<span class="file-symbol">${asset ? (asset.path.endsWith(".gltf") ? "{ }" : "01") : "∷"}</span>`}</div><div class="preview-label">${png ? "ORIGINAL TEXTURE / UNMODIFIED" : asset ? "ORIGINAL ASSET BYTES" : "GENERATED FAULT FIXTURE"}</div>
    <dl class="details"><dt>Expected bytes</dt><dd>${job.expected_bytes.toLocaleString()}</dd><dt>Actual read</dt><dd>${job.bytes_read.toLocaleString()}</dd><dt>Generation</dt><dd>${job.generation}</dd><dt>Priority</dt><dd>${job.priority}</dd><dt>Worker</dt><dd>${job.worker < 0 ? "—" : "W" + job.worker}</dd></dl>
    ${receipt ? `<div class="hash-block"><p class="eyebrow">Verified SHA-256</p><p class="hash">${receipt.sha256}</p></div>` : ""}
    ${job.reason ? `<p class="reason">${escapeHTML(job.reason)}</p>` : ""}
    <p class="inspector-note">${escapeHTML(run().note)}</p>${asset ? `<a class="source-button" href="${asset.source_url}" target="_blank" rel="noreferrer">Pinned source file ↗</a>` : ""}`;
}
function traceRows() {
  return run()
    .trace.filter((event) => event.at_us <= cursorTime())
    .map(
      (event) =>
        `<tr><td>${fmt(event.at_us / 1000, 3)}</td><td>${escapeHTML(event.event)}</td><td>${event.ticket || "—"}</td><td>${mib(event.buffer_bytes)}</td></tr>`,
    )
    .join("");
}
function updateCursor() {
  const label = document.querySelector("#cursor-time");
  if (!label) return;
  label.textContent = `${fmt(cursorTime() / 1000, 2)} ms`;
  document.querySelector("#scrubber").value = cursor * 1000;
  document.querySelector("#play").textContent = playing ? "Ⅱ" : "▶";
  document
    .querySelector("#play")
    .setAttribute(
      "aria-label",
      playing ? "Pause recorded trace" : "Play recorded trace",
    );
  document
    .querySelectorAll(".cursor")
    .forEach((line) => (line.style.left = `${cursor * 100}%`));
  const x = 38 + cursor * 576;
  document.querySelector("#memory-cursor").setAttribute("x1", x);
  document.querySelector("#memory-cursor").setAttribute("x2", x);
  document.querySelector("#trace-events").innerHTML = traceRows();
}
function togglePlayback() {
  if (playing) {
    stopPlayback();
    updateCursor();
    return;
  }
  if (cursor >= 1) cursor = 0;
  playing = true;
  let previous = performance.now();
  function frame(now) {
    cursor = Math.min(1, cursor + (now - previous) / 8000);
    previous = now;
    if (cursor === 1) playing = false;
    updateCursor();
    if (playing) playbackFrame = requestAnimationFrame(frame);
  }
  playbackFrame = requestAnimationFrame(frame);
}
function renderAssets() {
  const assets = manifest.assets.filter(
    (item) =>
      (modelFilter === "All assets" || item.model === modelFilter) &&
      item.id.toLowerCase().includes(search.toLowerCase()),
  );
  app.innerHTML = `<section class="page"><div class="page-heading"><div><p class="eyebrow">Source manifest</p><h1>Original asset files</h1><p>Microsoft · 2017 · CC0 · Khronos glTF Sample Assets</p></div><div class="count">${mib(manifest.total_bytes)}</div></div>
    <div class="source-toolbar"><div class="segmented" aria-label="Asset model filter">${["All assets", "BoomBox", "WaterBottle"].map((name) => `<button data-model="${name}" class="${name === modelFilter ? "active" : ""}" aria-pressed="${name === modelFilter}">${name}</button>`).join("")}</div><input id="asset-search" aria-label="Search source filenames" placeholder="Filter by filename…" value="${escapeHTML(search)}"></div>
    <div class="asset-gallery">${assets.map((item) => `<article class="asset-card"><div class="asset-image">${item.path.endsWith(".png") ? `<img src="${item.path}" alt="Original ${escapeHTML(shortName(item.id))} texture, ${item.model}" loading="lazy">` : `<span class="file-symbol">${item.path.endsWith(".gltf") ? "{ glTF }" : "0101"}</span>`}</div><div class="asset-card-body"><h2>${escapeHTML(item.id)}</h2><div class="metadata"><span>${item.bytes.toLocaleString()} bytes</span><span>CC0-1.0</span></div><a href="${item.source_url}" target="_blank" rel="noreferrer">View pinned original ↗</a><details><summary>SHA-256</summary><p>${item.sha256}</p></details></div></article>`).join("")}</div>
    ${assets.length ? "" : '<p class="empty">No filenames match this filter.</p>'}
    <p class="source-caption">Textures shown here are original image files, not rendered scenes. The runtime reads and verifies bytes; it does not decode glTF or upload GPU resources.<br>Source commit <a href="${manifest.source_repository}/tree/${manifest.source_commit}" target="_blank" rel="noreferrer">${manifest.source_commit.slice(0, 12)}</a> · <a href="data/asset-manifest.json">Download manifest</a> · <a href="https://creativecommons.org/publicdomain/zero/1.0/legalcode" target="_blank" rel="noreferrer">CC0 licence</a></p></section>`;
  app.querySelectorAll("[data-model]").forEach((button) =>
    button.addEventListener("click", () => {
      modelFilter = button.dataset.model;
      renderAssets();
    }),
  );
  document.querySelector("#asset-search").addEventListener("input", (event) => {
    const start = event.target.selectionStart;
    search = event.target.value;
    renderAssets();
    const input = document.querySelector("#asset-search");
    input.focus();
    input.setSelectionRange(start, start);
  });
}
function renderValidation() {
  const baselines = evidence.runs.filter(
    (item) => item.kind === "real-asset-read",
  );
  const faults = evidence.runs.filter(
    (item) => item.kind === "controlled-fault",
  );
  app.innerHTML = `<section class="page"><div class="page-heading"><div><p class="eyebrow">Evidence review</p><h1>Checks and measured runs</h1><p>Source hashes, buffer accounting, cancellation and publication boundaries.</p></div><div class="count">${evidence.checks_passed} / ${evidence.checks_passed}</div></div>
    <div class="validation-grid"><div><section class="validation-section"><h2>Real asset reads</h2><table class="validation-table"><thead><tr><th>Workers / run</th><th>Wall ms</th><th>Validated MiB/s</th><th>Peak MiB</th></tr></thead><tbody>${baselines.map((item) => `<tr><td>${item.workers} / 0${item.id.at(-1)}</td><td>${fmt(item.duration_ms, 2)}</td><td>${fmt(item.validated_mib_per_second, 1)}</td><td>${fmt(item.statistics.peak_buffer_bytes / 1048576)}</td></tr>`).join("")}</tbody></table><p class="source-caption">Each run reads the same 12 original files (${mib(evidence.real_asset_bytes)}). Wall time includes hashing and completion draining. OS caches were not flushed. Fixed run order prevents an unbiased concurrency speedup claim; these figures are not disk bandwidth.</p></section>
    <section class="validation-section"><h2>Controlled failure cases</h2>${faults.map((item) => `<div class="check-row"><div><strong>${escapeHTML(item.title)}</strong><small>${item.checks.length} assertions · generated fixtures</small></div><span>PASS</span></div>`).join("")}</section></div>
    <div><div class="verification-banner"><strong>${verification.checks.toLocaleString()} checks</strong><span>Independent Python verification<br>Source hashes + trace ledger replay</span></div><section class="validation-section"><h2>Measurement boundaries</h2><ul class="boundary-list">${evidence.boundaries.map((text) => `<li>${escapeHTML(text)}</li>`).join("")}</ul></section>
    <section class="environment"><p class="eyebrow">Recorded environment</p><dl class="details"><dt>Platform</dt><dd>${escapeHTML(evidence.platform)}</dd><dt>Compiler</dt><dd>${escapeHTML(evidence.compiler.split(" (")[0])}</dd><dt>C++ standard</dt><dd>${evidence.cpp_standard}</dd><dt>Hardware threads</dt><dd>${evidence.hardware_threads}</dd><dt>Clock</dt><dd>steady_clock / μs</dd><dt>Source commit</dt><dd>${evidence.source_commit.slice(0, 12)}</dd></dl></section><div class="links-row"><a href="evidence/experiment.json" download>Experiment JSON ↗</a><a href="evidence/verification.json" download>Verification JSON ↗</a></div></div></div></section>`;
}
document.querySelectorAll("[data-view]").forEach((button) =>
  button.addEventListener("click", () => {
    stopPlayback();
    view = button.dataset.view;
    render();
  }),
);
try {
  [evidence, manifest, verification] = await Promise.all([
    loadJSON("evidence/experiment.json"),
    loadJSON("data/asset-manifest.json"),
    loadJSON("evidence/verification.json"),
  ]);
  render();
} catch (error) {
  app.innerHTML = `<p class="error">Could not load recorded evidence: ${escapeHTML(error.message)}. Serve the repository with <code>python scripts/serve_inspector.py</code>.</p>`;
  console.error(error);
}
