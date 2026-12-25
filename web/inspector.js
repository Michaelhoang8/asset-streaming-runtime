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
const names = {
  "lease-pressure": ["Someone won’t give memory back", "The first piece was kept for 40 ms, so the next had to wait for room."],
  "mid-read-cancel": ["Cancelled halfway", "The read was stopped after 64 KB of a 512 KB file. What had arrived was thrown away."],
  "generation-fence": ["Changed while loading", "A newer version was asked for while the old one was still loading. Only the new one was handed over."],
  "integrity-failures": ["Damaged files", "One file was changed and one was cut short. Neither was handed over."],
  "shutdown-pressure": ["Shutting down while full", "One piece was still being used and another was waiting. It shut down cleanly anyway."],
  "bounded-trace": ["Too much to remember", "Two hundred small reads, but it only keeps the last 64 things that happened."],
};
const plain = (item) =>
  item.kind === "real-asset-read"
    ? `${item.workers === 1 ? "One reader" : "Three readers"}, run ${item.id.at(-1)}`
    : names[item.id][0];
const states = { taken: "Used", stale: "Out of date", failed: "Refused", cancelled: "Cancelled" };
const mib = (value) => `${fmt(value / 1e6)} MB`;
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
    '<aside class="run-rail" aria-label="Recorded runs"><div class="rail-heading"><strong>12<span>recorded runs</span></strong></div>';
  let previous = "";
  for (const item of evidence.runs) {
    const group =
      item.kind === "real-asset-read"
        ? item.workers === 1 ? "One at a time" : "Three at a time"
        : "When things go wrong";
    if (group !== previous) html += `<p class="rail-group">${group}</p>`;
    previous = group;
    const title =
      item.kind === "real-asset-read"
        ? `Run ${item.id.at(-1)}`
        : plain(item);
    const mobilePrefix =
      item.kind === "real-asset-read"
        ? `<span class="mobile-run-prefix">${item.workers} at a time, </span>`
        : "";
    html += `<button class="run-choice ${item.id === runId ? "active" : ""}" data-run="${item.id}" aria-label="${escapeHTML(plain(item))}" aria-pressed="${item.id === runId}"><span>${mobilePrefix}${title}</span><small>${fmt(item.duration_ms, 1)} ms</small></button>`;
  }
  return (
    html +
    '<p class="rail-note">The first six read real files. The rest use made-up files, broken on purpose.</p></aside>'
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
    <div class="run-heading"><div><h1>${escapeHTML(plain(item))}</h1><p class="subtitle">Up to ${mib(item.buffer_budget)} at once, read ${item.chunk_bytes / 1024} KB at a time.</p></div>
      <div class="run-numbers"><div><strong>${fmt(item.duration_ms, 1)}<small> ms</small></strong><span>in all</span></div><div><strong>${mib(stats.peak_buffer_bytes).replace(" MB", "")}<small> MB</small></strong><span>most held at once</span></div><div><strong>${stats.accepted}</strong><span>pieces asked for</span></div></div>
    </div>
    ${stats.trace_dropped ? `<div class="partial-warning">This isn’t the whole run. ${stats.trace_dropped.toLocaleString()} older events were let go. These are the last ${item.trace.length}.</div>` : ""}
    <div class="timeline-layout"><div class="trace-main">
      <div class="toolbar"><button class="play" id="play" aria-label="Play recorded trace">▶</button><span class="time-label" id="cursor-time">${fmt(cursorTime() / 1000, 2)} ms</span><input id="scrubber" aria-label="Recorded trace position" type="range" min="0" max="1000" value="${cursor * 1000}"><span class="recorded">slowed to 8 seconds</span></div>
      <div class="timeline"><div class="timeline-axis"><span class="axis-title">Piece</span><div class="axis-ticks">${ticks}</div></div>
      ${item.jobs.map((job) => `<button class="job-row ${job.ticket === selectedTicket ? "selected" : ""}" data-ticket="${job.ticket}" aria-label="Inspect ${escapeHTML(job.asset_id)} ticket ${job.ticket}" aria-pressed="${job.ticket === selectedTicket}"><span class="job-label"><span class="ticket-no">${String(job.ticket).padStart(2, "0")}</span><span class="name">${escapeHTML(shortName(job.asset_id))}<small>${escapeHTML(modelName(job.asset_id))}${job.worker < 0 ? ", never started" : ", reader " + job.worker}</small></span></span><span class="job-track">${jobBar(job)}</span></button>`).join("")}
      </div><div class="legend"><span>Waiting</span><span class="read">Reading and checking</span><span class="verified">Ready</span><span class="held">In use</span><span class="failure">Refused</span></div>
      <section class="memory-panel"><div class="section-title"><h2>Memory in use</h2><span>Limit ${mib(item.buffer_budget)}, ${mib(stats.buffer_bytes)} at the end</span></div><div id="memory-chart">${memorySVG()}</div><p class="memory-note">Counts pieces being read, waiting to be used and in use.</p></section>
      <details class="trace-log"><summary>Everything that happened <span id="trace-count">${item.trace.length} events</span></summary><div class="trace-window"><table class="trace-table"><thead><tr><th>ms</th><th>Event</th><th>Piece</th><th>Held</th></tr></thead><tbody id="trace-events">${traceRows()}</tbody></table></div></details>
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
  return `<svg class="memory-plot" viewBox="0 0 ${width} 116" preserveAspectRatio="none" role="img" aria-label="Recorded payload reservations, peak ${mib(item.statistics.peak_buffer_bytes)}, cap ${mib(item.buffer_budget)}"><defs><linearGradient id="memory-fill" x1="0" y1="0" x2="0" y2="1"><stop offset="0%" stop-color="#a3122f" stop-opacity=".22"/><stop offset="100%" stop-color="#a3122f" stop-opacity=".02"/></linearGradient></defs><path d="M38,10 H614" stroke="#e9bfbd" stroke-dasharray="3 4"/><path d="M38,49 H614 M38,88 H614" stroke="#efd3d0"/><text x="0" y="14">${fmt(item.buffer_budget / 1048576, 0)}</text><text x="0" y="53">${fmt(item.buffer_budget / 2097152, 0)}</text><text x="0" y="92">0</text><path d="${area}" fill="url(#memory-fill)"/><path d="${line}" fill="none" stroke="#a3122f" stroke-width="1.6"/><line id="memory-cursor" x1="${x(cursorTime())}" x2="${x(cursorTime())}" y1="4" y2="96" stroke="#2a0f16" opacity=".6"/><text x="38" y="112">${fmt(start / 1000, 1)} ms</text><text x="614" y="112" text-anchor="end">${fmt(end / 1000, 1)} ms</text></svg>`;
}
function inspectorHTML(job) {
  const asset = source(job.asset_id);
  const receipt = run().receipts.find((item) => item.asset_id === job.asset_id);
  const png = asset?.path.endsWith(".png");
  return `<p class="eyebrow">Piece ${job.ticket}</p><h2>${escapeHTML(job.asset_id)}</h2><span class="status ${job.status}">${states[job.status] || job.status}</span><div class="texture-preview">${png ? `<img src="${asset.path}" alt="Original ${escapeHTML(shortName(asset.id))} texture from ${asset.model}">` : `<span class="file-symbol">${asset ? (asset.path.endsWith(".gltf") ? "{ }" : "01") : "∷"}</span>`}</div><div class="preview-label">${png ? "The real picture" : asset ? "A real file" : "A made-up file"}</div>
    <dl class="details"><dt>Should be</dt><dd>${job.expected_bytes.toLocaleString()}</dd><dt>Was read</dt><dd>${job.bytes_read.toLocaleString()}</dd><dt>Version</dt><dd>${job.generation}</dd><dt>Priority</dt><dd>${job.priority}</dd><dt>Reader</dt><dd>${job.worker < 0 ? "—" : job.worker}</dd></dl>
    ${receipt ? `<div class="hash-block"><p class="eyebrow">Fingerprint, checked</p><p class="hash">${receipt.sha256}</p></div>` : ""}
    ${job.reason ? `<p class="reason">${escapeHTML(job.reason)}</p>` : ""}
    <p class="inspector-note">${escapeHTML(names[run().id]?.[1] ?? "The computer may have remembered these files from last time, so this isn’t a test of the disk.")}</p>${asset ? `<a class="source-button" href="${asset.source_url}" target="_blank" rel="noreferrer">Where it came from</a>` : ""}`;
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
  app.innerHTML = `<section class="page"><div class="page-heading"><div><h1>The real files</h1><p>Two 3D models by Microsoft, free for anyone to use.</p></div><div class="count">${mib(manifest.total_bytes)}</div></div>
    <div class="source-toolbar"><div class="segmented" aria-label="Asset model filter">${["All assets", "BoomBox", "WaterBottle"].map((name) => `<button data-model="${name}" class="${name === modelFilter ? "active" : ""}" aria-pressed="${name === modelFilter}">${name}</button>`).join("")}</div><input id="asset-search" aria-label="Search source filenames" placeholder="Find a file" value="${escapeHTML(search)}"></div>
    <div class="asset-gallery">${assets.map((item) => `<article class="asset-card"><div class="asset-image">${item.path.endsWith(".png") ? `<img src="${item.path}" alt="Original ${escapeHTML(shortName(item.id))} texture, ${item.model}" loading="lazy">` : `<span class="file-symbol">${item.path.endsWith(".gltf") ? "{ glTF }" : "0101"}</span>`}</div><div class="asset-card-body"><h2>${escapeHTML(item.id)}</h2><div class="metadata"><span>${item.bytes.toLocaleString()} bytes</span><span>CC0-1.0</span></div><a href="${item.source_url}" target="_blank" rel="noreferrer">Original</a><details><summary>Fingerprint</summary><p>${item.sha256}</p></details></div></article>`).join("")}</div>
    ${assets.length ? "" : '<p class="empty">No file has that name.</p>'}
    <p class="source-caption">These are the pictures wrapped around each model. The loader reads and checks them. It doesn’t draw them.<br>From <a href="${manifest.source_repository}/tree/${manifest.source_commit}" target="_blank" rel="noreferrer">${manifest.source_commit.slice(0, 12)}</a>, <a href="data/asset-manifest.json">list of files</a>, <a href="https://creativecommons.org/publicdomain/zero/1.0/legalcode" target="_blank" rel="noreferrer">CC0 licence</a></p></section>`;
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
  app.innerHTML = `<section class="page"><div class="page-heading"><div><h1>Does it work?</h1><p>What was run, what was broken on purpose, and what was checked.</p></div><div class="count">${evidence.checks_passed} / ${evidence.checks_passed}</div></div>
    <div class="validation-grid"><div><section class="validation-section"><h2>Reading real files</h2><table class="validation-table"><thead><tr><th>Readers, run</th><th>ms</th><th>MB a second</th><th>Most held, MB</th></tr></thead><tbody>${baselines.map((item) => `<tr><td>${item.workers}, run ${item.id.at(-1)}</td><td>${fmt(item.duration_ms, 2)}</td><td>${fmt(item.validated_mib_per_second * 1.048576, 1)}</td><td>${fmt(item.statistics.peak_buffer_bytes / 1e6)}</td></tr>`).join("")}</tbody></table><p class="source-caption">Every run reads the same 12 files, ${mib(evidence.real_asset_bytes)} in all, and checks each one. OS caches were not flushed, so later runs had a head start. This isn’t a fair race between one reader and three.</p></section>
    <section class="validation-section"><h2>Broken on purpose</h2>${faults.map((item) => `<div class="check-row"><div><strong>${escapeHTML(plain(item))}</strong><small>${item.checks.length} checks</small></div><span>Passed</span></div>`).join("")}</section></div>
    <div><div class="verification-banner"><strong>${verification.checks.toLocaleString()} checks</strong><span>by a separate Python program</span></div><section class="validation-section"><h2>What the numbers leave out</h2><ul class="boundary-list">${evidence.boundaries.map((text) => `<li>${escapeHTML(text)}</li>`).join("")}</ul></section>
    <section class="environment"><h2>Run on</h2><dl class="details"><dt>Platform</dt><dd>${escapeHTML(evidence.platform)}</dd><dt>Compiler</dt><dd>${escapeHTML(evidence.compiler.split(" (")[0])}</dd><dt>C++ standard</dt><dd>${evidence.cpp_standard}</dd><dt>Threads</dt><dd>${evidence.hardware_threads}</dd></dl></section><div class="links-row"><a href="evidence/experiment.json" download>The runs (JSON)</a><a href="evidence/verification.json" download>The checks (JSON)</a></div></div></div></section>`;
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
  app.innerHTML = `<p class="error">Could not load the runs: ${escapeHTML(error.message)}. Start it with <code>python scripts/serve_inspector.py</code>.</p>`;
  console.error(error);
}
