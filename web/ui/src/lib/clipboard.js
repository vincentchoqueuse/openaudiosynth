// clipboard.js — the system clipboard as the page uses it: text written (the async API, else a selected text area and
// the copy command, which more browsers allow on a click) and read (the async API; null when refused or empty). What
// the page copies is JSON (a sound, a clip, notes), and what it pastes is JSON it then applies.
export async function writeText(text) {
  try { await navigator.clipboard.writeText(text); return true; } catch { /* refused: the older way */ }
  const ta = Object.assign(document.createElement('textarea'), { value: text });
  ta.style.cssText = 'position:fixed;left:-9999px;top:0';
  document.body.appendChild(ta);
  ta.select();
  let ok = false;
  try { ok = document.execCommand('copy'); } catch { ok = false; }
  ta.remove();
  return ok;
}
export async function readText() {
  try { return (await navigator.clipboard.readText()) || null; } catch { return null; }
}
// notes from clipboard text: a clip ({notes: [...]}) or a list of notes, each {pitch, start, length, velocity?}; null
// when it is not that
export function notesOf(text) {
  try {
    const j = JSON.parse(text), list = Array.isArray(j) ? j : j?.notes;
    if (!Array.isArray(list)) return null;
    const ok = list.filter((n) => [n?.pitch, n?.start, n?.length].every((x) => typeof x === 'number' && isFinite(x)) && n.length > 0);
    return ok.length ? ok.map((n) => ({ pitch: Math.round(n.pitch), start: n.start, length: n.length, velocity: n.velocity ?? 100 })) : null;
  } catch { return null; }
}
