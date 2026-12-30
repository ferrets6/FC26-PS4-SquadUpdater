import { describeTeams, newTeams } from "./contents";
import { decompress } from "./refpack";
import { dbSchema, patch } from "./patcher";
import "./style.css";

// ─── DOM refs ────────────────────────────────────────────────────────────────

const dropZone     = document.getElementById("drop-zone")     as HTMLDivElement;
const dropDefault  = document.getElementById("drop-default")  as HTMLDivElement;
const dropLoaded   = document.getElementById("drop-loaded")   as HTMLDivElement;
const dropFilename = document.getElementById("drop-filename") as HTMLParagraphElement;
const gameSelect   = document.getElementById("game")          as HTMLSelectElement;
const squadsSelect = document.getElementById("squads")        as HTMLSelectElement;
const squadsNote   = document.getElementById("squads-note")   as HTMLParagraphElement;
const appLink      = document.getElementById("app-link")       as HTMLAnchorElement;
const statusEl     = document.getElementById("status")        as HTMLDivElement;
const downloadBtn  = document.getElementById("download-btn")  as HTMLButtonElement;

// ─── State ───────────────────────────────────────────────────────────────────

interface Squads {
  date: string;
  number: number;
  loc: string;
  schema: string;
  /** What these squads add to the previous release. Missing for the oldest one. */
  newTeams?: string[];
  newKits?: number;
}

interface Game {
  name: string;
  /** PS4 game versions, newest first. */
  patches: { version: string; date: string }[];
  /** Archived squad releases, newest first. */
  squads: Squads[];
}

let patchedBlob: Blob | null = null;
let currentFile: File | null = null;
let lastRun = 0;

// ─── Game and squads selection ───────────────────────────────────────────────

/** Filled by archive.py every day. Without it, only the latest squads are offered. */
let games: Record<string, Game> = {};

const gamesLoaded = fetch("/squads.json")
  .then(async (res) => {
    if (!res.ok) throw new Error(`HTTP ${res.status}`);
    games = await res.json() as Record<string, Game>;
    showSquads();
  })
  .catch((err) => console.error("Could not load the squads archive:", err));

/** List the squads of the selected game. */
function showSquads(): void {
  const game = games[gameSelect.value];
  squadsSelect.replaceChildren(new Option("Latest available", ""));
  for (const { date, loc, newTeams: teams } of game?.squads ?? []) {
    const version = game.patches.find(p => p.date <= date)?.version;
    const warning = teams?.length ? `⚠ ${teams.length} new team${teams.length === 1 ? "" : "s"} – ` : "";
    squadsSelect.add(new Option(warning + (version ? `${date} (game version ${version})` : date), loc));
  }
  showNote();
}

/** Say what the selected squads add to the previous release. */
function showNote(): void {
  const list  = games[gameSelect.value]?.squads ?? [];
  const index = squadsSelect.value ? list.findIndex(s => s.loc === squadsSelect.value) : 0;
  const squads = list[index], previous = list[index + 1];
  // The Windows app opens with the same choice
  appLink.href = `fcsquads://install?game=${gameSelect.value}` + (squadsSelect.value && squads ? `&squads=${squads.number}` : "");
  squadsNote.classList.toggle("is-warning", !!squads?.newTeams?.length);
  if (!squads?.newTeams || !previous) {
    squadsNote.textContent = squads ? "No older squads to compare these with." : "";
    return;
  }
  const kits = squads.newKits ? ` ${squads.newKits} new kits for existing teams.` : "";
  squadsNote.textContent = squads.newTeams.length
    ? `Compared with ${previous.date}: ${describeTeams(squads.newTeams)}.${kits} ` +
      "Update the game first, or they may have no name, crest or kits."
    : `Compared with ${previous.date}: no new teams.${kits}`;
}

gameSelect.addEventListener("change", () => {
  showSquads();
  if (currentFile) void run(currentFile);
});

squadsSelect.addEventListener("change", () => {
  showNote();
  if (currentFile) void run(currentFile);
});

/** Switch to the game the save belongs to, when it is recognised. */
function selectGameOf(userData: Uint8Array): void {
  const pos = findT3db(userData);
  if (pos < 0) return;
  const schema = dbSchema(userData.subarray(pos));
  const id = Object.keys(games).find(g => games[g].squads.some(s => s.schema === schema));
  if (id && id !== gameSelect.value) {
    gameSelect.value = id;
    showSquads();
  }
}

// ─── Helpers ─────────────────────────────────────────────────────────────────

const T3DB_MARKER = new Uint8Array([0x44, 0x42, 0x00, 0x08]);

/** Find the T3DB marker in a DATA file, skipping the first 1000 bytes. */
function findT3db(data: Uint8Array): number {
  outer: for (let i = 1000; i <= data.length - 4; i++) {
    for (let j = 0; j < 4; j++) {
      if (data[i + j] !== T3DB_MARKER[j]) continue outer;
    }
    return i;
  }
  return -1;
}

/** Compute SHA-256 of a byte array and return it as a lowercase hex string. */
async function sha256hex(data: Uint8Array): Promise<string> {
  // Copy into a fresh ArrayBuffer — crypto.subtle.digest requires ArrayBuffer, not ArrayBufferLike
  const copy = new Uint8Array(data);
  const buf  = await crypto.subtle.digest("SHA-256", copy);
  return Array.from(new Uint8Array(buf))
    .map(b => b.toString(16).padStart(2, "0"))
    .join("");
}

// ─── Drop-zone state ─────────────────────────────────────────────────────────

function showFileInDropZone(name: string): void {
  dropDefault.hidden       = true;
  dropLoaded.hidden        = false;
  dropFilename.textContent = name;
}

// ─── Drag-and-drop ───────────────────────────────────────────────────────────

dropZone.addEventListener("dragenter", (e) => {
  e.preventDefault();
  dropZone.classList.add("is-dragging");
});

dropZone.addEventListener("dragover", (e) => {
  e.preventDefault(); // required to allow drop
});

dropZone.addEventListener("dragleave", (e) => {
  // Only remove class when leaving the drop zone itself, not a child element
  if (!dropZone.contains(e.relatedTarget as Node)) {
    dropZone.classList.remove("is-dragging");
  }
});

dropZone.addEventListener("drop", (e) => {
  e.preventDefault();
  dropZone.classList.remove("is-dragging");
  const file = e.dataTransfer?.files[0];
  if (file) void open(file);
});

// Click-to-browse
dropZone.addEventListener("click", openFilePicker);
dropZone.addEventListener("keydown", (e) => {
  if (e.key === "Enter" || e.key === " ") openFilePicker();
});

function openFilePicker() {
  const input    = document.createElement("input");
  input.type     = "file";
  input.onchange = () => {
    if (input.files?.[0]) void open(input.files[0]);
  };
  input.click();
}

// ─── Download ────────────────────────────────────────────────────────────────

/** Enable or disable the download button, with an optional tooltip reason. */
function setDownloadReady(ready: boolean, reason = ""): void {
  downloadBtn.disabled = !ready;
  downloadBtn.title    = reason;
}

downloadBtn.addEventListener("click", () => {
  if (!patchedBlob) return;
  const url = URL.createObjectURL(patchedBlob);
  const a   = document.createElement("a");
  a.href     = url;
  a.download = "DATA";
  a.click();
  // Revoke after a delay to ensure the browser has started the download
  setTimeout(() => URL.revokeObjectURL(url), 60_000);
});

// ─── Main pipeline ───────────────────────────────────────────────────────────

/** Load a new save, selecting its game automatically. */
async function open(file: File): Promise<void> {
  currentFile = file;
  await gamesLoaded;
  selectGameOf(new Uint8Array(await file.arrayBuffer()));
  await run(file);
}

async function run(file: File): Promise<void> {
  // Changing the selection restarts the work: only the last run may show its result
  const thisRun = ++lastRun;
  // Reset state
  patchedBlob = null;
  setDownloadReady(false, "Processing…");
  showFileInDropZone(file.name);
  setStatus("loading", "Reading file…");

  try {
    // 1. Read the user's DATA file
    const userData = new Uint8Array(await file.arrayBuffer());

    const query = new URLSearchParams({ game: gameSelect.value });
    if (squadsSelect.value) query.set("loc", squadsSelect.value);

    // 2. Fetch the compressed squad .bin from the EA CDN (via the Netlify proxy)
    setStatus("loading", "Downloading squad update from EA servers…");
    const proxyRes = await fetch(`/api/squad-proxy?${query}`);
    if (!proxyRes.ok) {
      let msg = `Proxy error ${proxyRes.status}`;
      try {
        const body = await proxyRes.json() as { error?: string };
        if (body.error) msg = body.error;
      } catch { /* ignore */ }
      throw new Error(msg);
    }
    const binBytes = new Uint8Array(await proxyRes.arrayBuffer());
    if (thisRun !== lastRun) return;

    // 3. Decompress (EA RefPack)
    setStatus("loading", "Decompressing…");
    const dbContent = decompress(binBytes);

    // 4. Check if the squads are already up to date
    setStatus("loading", "Checking for updates…");
    const t3dbPos = findT3db(userData);
    if (t3dbPos >= 0) {
      // Compare the DB portion only (same length as dbContent), ignoring the BNRY tail
      const [newHash, curHash] = await Promise.all([
        sha256hex(dbContent),
        sha256hex(userData.slice(t3dbPos, t3dbPos + dbContent.length)),
      ]);
      if (thisRun !== lastRun) return;
      if (newHash === curHash) {
        setDownloadReady(false, "These squads are already in your save");
        setStatus("warning", "These squads are already in your save — no patch needed.");
        return;
      }
    }

    // 5. Patch the DATA file
    setStatus("loading", "Patching…");
    const result = patch(userData, dbContent);

    // 6. Done — prepare the download
    patchedBlob = new Blob([result.data], { type: "application/octet-stream" });
    setDownloadReady(true);
    const added = newTeams(userData.subarray(t3dbPos), dbContent);
    if (added.length) {
      setStatus("warning",
        `Ready to download, but these squads add ${describeTeams(added)} to your save. ` +
        "If your game is not up to date, they may have no name, crest or kits.");
    } else {
      setStatus("success", "Done! Your updated DATA file is ready to download. No new teams compared with your save.");
    }

  } catch (err) {
    if (thisRun !== lastRun) return;
    const msg = err instanceof Error ? err.message : String(err);
    setDownloadReady(false, `Error: ${msg}`);
    setStatus("error", msg);
  }
}

// ─── UI helpers ──────────────────────────────────────────────────────────────

function setStatus(type: "loading" | "success" | "warning" | "error", message: string): void {
  statusEl.className = `status is-${type}`;

  if (type === "loading") {
    // Spinner + text
    const spinner = document.createElement("span");
    spinner.className = "spinner";
    const text = document.createTextNode(message);
    statusEl.replaceChildren(spinner, text);
  } else {
    statusEl.textContent = message;
  }
}
