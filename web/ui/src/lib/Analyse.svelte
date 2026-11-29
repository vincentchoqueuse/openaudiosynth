<!-- Analyse.svelte — the Analyse view, kept to three things: the RMS level of what comes out (about 300 ms), the
     waveform (time: triggered on a rising zero crossing, its gain automatic) and the spectrum (frequency: 20 Hz ..
     20 kHz on a log axis, averaged over about a quarter of a second). A reference recording can be loaded here to
     compare: its spectrum is drawn over the synth's and its RMS shown beside; it loops with the clip, and Hearing or
     the ` key switches which one is heard. Both are tapped before that switch (synth.js synthTap, refTap), so the
     synth is measured while the reference is heard. -->
<script>
  import Section from './Section.svelte';
  import { session as s } from './session.svelte.js';
  import Menu from './Menu.svelte';
  let refInput;
  const refItems = $derived(s.ref ? [
    { heading: s.ref.name },
    { label: `Louder (+3 dB, now ${s.refGain.toFixed(1)})`, run: () => s.setRefGain(s.refGain + 3) },
    { label: 'Softer (−3 dB)', run: () => s.setRefGain(s.refGain - 3) },
    '-',
    { label: 'Load another…', run: () => refInput.click() },
    { label: 'Remove the reference', run: s.clearRef },
  ] : []);

  const FLOOR = -110, TOP = -10, LO = 20, HI = 20000;
  let spec, wave;
  // the RMS of each (dBFS), refreshed a few times a second; null: silent
  let read = $state({ synth: null, ref: null });
  let playing = $state(false); // the reference sounds now (with the clip, or heard)

  $effect(() => {
    const A = s.synth.synthTap, B = s.synth.refTap;
    if (!A || !B) return;
    const sr = A.context.sampleRate, N = A.fftSize;
    const fa = new Float32Array(A.frequencyBinCount), fb = new Float32Array(B.frequencyBinCount);
    const ta = new Float32Array(N), tb = new Float32Array(N);
    const meas = () => ({ ms: 0 });
    const ma = meas(), mb = meas();
    let raf, frame = 0, gain = 4, ca = null, cb = null; // ca, cb: the curves, per pixel (dB)

    const size = (c) => {
      const dpr = devicePixelRatio, W = Math.round(c.clientWidth * dpr), H = Math.round(c.clientHeight * dpr);
      if (c.width !== W || c.height !== H) (c.width = W), (c.height = H);
      return [c.getContext('2d'), W, H, dpr];
    };
    // the mean square of the frame, smoothed over ~300 ms
    function level(t, m) {
      let sq = 0;
      for (const v of t) sq += v * v;
      m.ms += (sq / t.length - m.ms) * 0.1;
    }
    // the dB of a pixel's span of frequencies: its loudest bin, or between the two nearest when narrower than a bin
    function at(freq, f0, f1) {
      const b0 = Math.floor((f0 / sr) * N), b1 = Math.max(b0 + 1, Math.floor((f1 / sr) * N));
      if (b1 > b0 + 1) { let v = -Infinity; for (let b = b0; b < b1 && b < freq.length; b++) v = Math.max(v, freq[b]); return v; }
      const fx = (0.5 * (f0 + f1) * N) / sr, k = Math.floor(fx), t = fx - k;
      return (freq[k] ?? FLOOR) * (1 - t) + (freq[k + 1] ?? FLOOR) * t;
    }
    function curve(c, freq, W) {
      const ls = Math.log(HI / LO);
      if (!c || c.length !== W) c = new Float32Array(W).fill(FLOOR);
      for (let x = 0; x < W; x++) {
        const v = Math.max(FLOOR, Math.min(TOP, at(freq, LO * Math.exp((ls * x) / W), LO * Math.exp((ls * (x + 1)) / W))));
        c[x] += (v - c[x]) * 0.06;
      }
      return c;
    }

    const draw = () => {
      const css = getComputedStyle(spec);
      const accent = css.getPropertyValue('--accent'), soft = css.getPropertyValue('--accent-soft'), refc = css.getPropertyValue('--warn');
      const grid = css.getPropertyValue('--line'), dim = css.getPropertyValue('--muted');
      const refOn = s.synth.refPlaying;
      A.getFloatFrequencyData(fa); A.getFloatTimeDomainData(ta); level(ta, ma);
      if (refOn) { B.getFloatFrequencyData(fb); B.getFloatTimeDomainData(tb); level(tb, mb); }

      // the spectrum: grid, the synth filled, the reference over it
      {
        const [ctx, W, H, dpr] = size(spec);
        ctx.clearRect(0, 0, W, H);
        const ls = Math.log(HI / LO), y = (db) => (H * (TOP - db)) / (TOP - FLOOR);
        ctx.lineWidth = dpr; ctx.strokeStyle = grid; ctx.fillStyle = dim; ctx.font = `${10 * dpr}px ui-monospace, monospace`;
        for (const [f, t] of [[50, '50'], [100, '100'], [200, '200'], [500, '500'], [1000, '1k'], [2000, '2k'], [5000, '5k'], [10000, '10k']]) {
          const x = (W * Math.log(f / LO)) / ls;
          ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, H); ctx.stroke(); ctx.fillText(t, x + 4 * dpr, H - 4 * dpr);
        }
        for (let db = -20; db > FLOOR; db -= 20) { ctx.beginPath(); ctx.moveTo(0, y(db)); ctx.lineTo(W, y(db)); ctx.stroke(); ctx.fillText(`${db}`, 4 * dpr, y(db) - 3 * dpr); }
        ca = curve(ca, fa, W);
        ctx.beginPath(); ctx.moveTo(0, H);
        for (let x = 0; x < W; x++) ctx.lineTo(x, y(ca[x]));
        ctx.lineTo(W, H); ctx.closePath(); ctx.fillStyle = soft; ctx.fill();
        ctx.strokeStyle = accent; ctx.lineWidth = 1.4 * dpr; ctx.stroke();
        if (refOn) {
          cb = curve(cb, fb, W);
          ctx.beginPath();
          for (let x = 0; x < W; x++) x ? ctx.lineTo(x, y(cb[x])) : ctx.moveTo(x, y(cb[x]));
          ctx.strokeStyle = refc; ctx.lineWidth = 1.6 * dpr; ctx.stroke();
        } else cb = null;
      }

      // the waveform: 20 ms after the last rising zero crossing that leaves room
      {
        const [ctx, W, H, dpr] = size(wave);
        ctx.clearRect(0, 0, W, H);
        const span = 960;
        let t0 = ta.length - span - 1;
        for (let i = ta.length - span - 1; i > ta.length / 2; i--) if (ta[i - 1] < 0 && ta[i] >= 0) { t0 = i; break; }
        let m = 1e-6;
        for (let i = 0; i < span; i++) m = Math.max(m, Math.abs(ta[t0 + i]));
        const target = Math.min(32, Math.max(1, 0.8 / m));
        gain += (target - gain) * (target < gain ? 0.5 : 0.1);
        ctx.strokeStyle = grid; ctx.lineWidth = dpr;
        ctx.beginPath(); ctx.moveTo(0, H / 2); ctx.lineTo(W, H / 2); ctx.stroke();
        ctx.strokeStyle = accent; ctx.lineWidth = 1.5 * dpr; ctx.lineJoin = 'round';
        ctx.beginPath();
        for (let i = 0; i < span; i++) { const x = (i / (span - 1)) * W, yy = H / 2 - ta[t0 + i] * gain * H * 0.45; i ? ctx.lineTo(x, yy) : ctx.moveTo(x, yy); }
        ctx.stroke();
      }

      // the figures, five times a second
      if (++frame % 12 === 0) {
        const rms = (m) => { const v = 10 * Math.log10(m.ms + 1e-12); return v > -90 ? v : null; };
        playing = refOn;
        read = { synth: rms(ma), ref: refOn ? rms(mb) : null };
      }
      raf = requestAnimationFrame(draw);
    };
    draw();
    return () => cancelAnimationFrame(raf);
  });

  const db = (v) => (v === null || v === undefined || !isFinite(v) ? '—' : `${v.toFixed(1)}`);
</script>

<div class="atools">
  <span class="rms" title="RMS level of the synth (dBFS, over about 300 ms)"><i class="sw syn"></i>Synth <b class="mono">{db(read.synth)}</b> <span class="muted">dBFS RMS</span></span>
  {#if s.ref}
    <span class="rms" title="RMS level of the reference (dBFS)"><i class="sw ref"></i>{s.ref.name} <b class="mono">{db(read.ref)}</b>{#if !playing}<span class="muted"> · not playing: play the clip, or hear it</span>{/if}</span>
    <span class="spacer"></span>
    <button class="tool" onclick={s.toggleRef} aria-pressed={s.refListen} title="Which one is heard (the ` key too); both are measured">Hearing: {s.refListen ? 'reference' : 'synth'}</button>
    <button class="tool" onclick={s.matchRef} title="Bring the reference to the synth's level (play the synth meanwhile)">Match level</button>
    <Menu label="Reference" icon="down" compact align="right" items={refItems} title="The reference: level, another file, remove" />
  {:else}<span class="spacer"></span><button class="tool" onclick={() => refInput.click()} title="A recording to compare with: it loops with the clip, and the ` key switches between it and the synth">Load a reference…</button>{/if}
  <input bind:this={refInput} type="file" accept="audio/*,.wav,.aif,.aiff,.mp3,.flac,.ogg" hidden
         onchange={(e) => { const f = e.target.files?.[0]; if (f) s.loadRef(f); e.target.value = ''; }} />
</div>

<Section icon="shape" title="Waveform" note="time · automatic gain"><div class="panel"><canvas bind:this={wave}></canvas></div></Section>
<Section icon="analyse" title="Spectrum" note="frequency · 20 Hz – 20 kHz · dBFS"><div class="panel big"><canvas bind:this={spec}></canvas></div></Section>

<style>
  .atools { display: flex; flex-wrap: wrap; align-items: center; gap: 16px; margin: 4px 0 14px; font-size: 12px; }
  .rms { display: inline-flex; align-items: baseline; gap: 6px; }
  .rms b { font-size: 20px; font-weight: 600; color: var(--text); }
  .rms .sw { align-self: center; }
  .sw { display: inline-block; width: 14px; height: 3px; border-radius: 2px; }
  .sw.syn { background: var(--accent); }
  .sw.ref { background: var(--warn); }
  .spacer { flex: 1; }
  .panel { height: 160px; border: 1px solid var(--line); border-radius: 8px; background: var(--surface); overflow: hidden; }
  .panel.big { height: 280px; }
  .panel canvas { display: block; width: 100%; height: 100%; }
</style>
