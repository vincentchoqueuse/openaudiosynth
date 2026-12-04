# State of the art, and where this engine stands

What the signal-processing literature offers in 2026 for a synthesizer's oscillators, filters, envelopes,
nonlinearities, effects and physical models, what this engine does, the difference measured, and what to do about it,
ranked. Written on 2026-12-03 from four surveys run in parallel, each with its own measurements of the code as it
was at commit `2459daf`. Section 6 says what has been done since.

**How to read it.**

- Every measurement is at 48 kHz, on the host, on the library as built (`build-host/libsynth_dsp.a`), unless a line
  says "model" (a double-precision model that reproduces the engine within 0.1 dB, used to predict a change).
- "Alias" is every component that is not a harmonic of the note; levels are in dB against the strongest partial.
- Costs on the Cortex-M7 are estimates from operation counts and host timings, never measured on the board.
- A reference is listed only if its bibliographic record was checked (Crossref, the DAFx archive, the author's
  page). What could not be checked is listed apart, at the end. Equations are summaries, not quotations.
- Only papers, documentation and permissively licensed code were read. No GPL, LGPL or AGPL source.

## 1. Summary

**Already at the state of the art (no change advised):**

| Block | Evidence |
|---|---|
| SVF (TPT, trapezoidal) | resonance peak within +3.5 cents up to 20 kHz, peak gain exact, bounded under hostile modulation |
| Ladder tuning | self-oscillation within 0.1 cent from 100 Hz to 18 kHz, at 1x, 2x and 4x |
| Ladder's "linear solve, then tanh" | at most −44 dB from the implicit (Newton) solution, −99 dB under 2 kHz: no iterative solver needed |
| Half-band filter (47 taps) | flat to 18 kHz, −0.09 dB at 20 kHz, under −80 dB above 30 kHz |
| ADSR | RC charge towards an overshoot target, per sample, retrigger from the current level: no click (step 0.004 per sample) |
| Parameter smoothing | no zipper: a 127-step cutoff sweep leaves −76 dB off the carrier, a 14-bit bend −90 dB |
| Modal resonator (complex one-pole) | exact frequency and decay, stable under any modulation: the form the literature recommends |
| Sine table, `fm_exp2`, `fm_log2`, `fm_mtof` | sine SNR 121 dB; pitch error 0.001 cent |
| Noise, pink noise, unison laws, drift | xorshift32 flat and uncorrelated; pink within ±1.5 dB of 1/f; drift is an Ornstein-Uhlenbeck process |

**The gaps, by how much they are heard:**

| # | Gap | Measured | Section |
|---|---|---|---|
| 1 | Morph filter (`growl`, `classic` tables) can diverge under fast cutoff modulation | output 1e15 to 1e21, or NaN | 3.4 |
| 2 | `fm6` envelopes were not the documented DX7's | done on 2026-12-04; before: decays 2.6 to 5.7 times too fast at rates 0 to 50, the attack swelling late | 4.1 |
| 3 | `fm6` sidebands folded above ~1.2 kHz at high index | done on 2026-12-04 (operators at 2x for the notes that need it): C7 at level 99, −41 → −94 dB under 10 kHz | 2.3 |
| 4 | Oscillators near Nyquist: 2-point polyBLEP | −53 dB under 10 kHz at 1760 Hz; −31 dB over the whole band | 2.1 |
| 5 | Audio-rate PWM and triangle hard sync were not corrected | done on 2026-12-04: PWM −30 → −58 dB, synced triangle −28 → −53 dB, synced sine −37 → −62 dB at 1760 Hz | 2.1 |
| 6 | Master soft clipper runs at 1x | alias at −41 dB under the fundamental for a +6 dBFS mix | 4.2 |
| 7 | Morph drive (no oversampling), scream at 2x, distortion above 18 dB of drive | −45, −47 and −26 dB of aliasing | 3.3, 3.4, 4.2 |
| 8 | Piano: the soundboard's colour, the partials' evenness | done on 2026-12-03 (section 5) | 5 |
| 9 | Ladder character: one tanh at the input | self-oscillation is a nearly pure sine (harmonics at −64 dB) | 3.2 |
| 10 | Filters cannot be modulated faster than the control rate (1.5 kHz) | no filter FM | 3.1 |

## 2. Oscillators

### 2.1 Classical waveforms

**The methods.**

| Method | Principle | Aliasing | Cost | Under FM, PWM, sync |
|---|---|---|---|---|
| Trivial | `2φ − 1` | −27 dB under 10 kHz at 1760 Hz (measured) | minimal | any |
| BLIT, BLIT-SWS, DSF [O1] | a band-limited impulse train, integrated | none by construction; DC and transients of the integrator | a division or a table per sample | poor: the number of harmonics jumps |
| BLEP, minBLEP [O2] | the trivial wave plus a tabulated residual at each step, at its sub-sample time | set by the table: 16 to 32 zero crossings give −90 dB | a table of 2 to 8 k floats, overlap-add per event | the best: any step, any height |
| polyBLEP, 2 points [O6] | the residual is the integral of a triangular kernel | weak near Nyquist; harmonics droop as sinc² (−5.3 dB at 20 kHz) | 2 samples per step, no table | very good |
| polyBLEP, 4 points, cubic B-spline [O7] | the integral of a cubic kernel over ±2 samples | about 25 dB better under 10 kHz; droop sinc⁴ (−10.6 dB at 20 kHz) | 4 samples per step, no table | very good; one more sample of look-ahead |
| polyBLAMP [O12] | the integral of a BLEP, for slope breaks (triangle, clipping, sync on a continuous wave) | triangle under −85 dB at 1760 Hz | as polyBLEP | good |
| DPW, order N [O3, O5] | differentiate a polynomial of the trivial saw | order 2 between trivial and polyBLEP (−40 dB at 1760 Hz) | very cheap, no branch | its 1/dt scaling is awkward |
| PTR [O9] | DPW rewritten as the trivial wave plus a polynomial in the transition | as DPW | cheaper | better than DPW |

**What is heard.** Lehtonen, Pekonen and Välimäki [O8] measured that an alias above the fundamental needs 0 to 41 dB
of attenuation to be masked (f0 from 415 to 3951 Hz), and one below the fundamental 0 to 12 dB. By that measure a
fourth-order polyBLEP is free of audible aliasing up to 4 kHz, and the cubic B-spline correction up to 7.8 kHz [O7].
These thresholds hold for a linear path. A saturator after the oscillator brings the aliases near Nyquist down into
the midrange, so the engineering target must be stricter than the perceptual one (section 2.4).

**Ours** (`dsp/osc/polyblep.c`): 2-point polyBLEP for saw and pulse, 2-point polyBLAMP for the triangle, correctly
implemented. Worst alias, whole band / under 10 kHz / below the fundamental:

| Wave | 110 Hz | 440 Hz | 1760 Hz | 3520 Hz | 7040 Hz |
|---|---|---|---|---|---|
| Saw | −54 / −75 / −160 | −42 / −63 / −128 | −31 / −53 / −92 | −25 / −47 / −75 | −23 / −50 / −50 |
| Pulse 20 % | −51 / −71 / −154 | −39 / −59 / −132 | −31 / −49 / −88 | −21 / −47 / −71 | −23 / −47 / −50 |
| Triangle | −101 / −126 / −156 | −77 / −102 / −131 | −57 / −85 / −138 | −42 / −68 / −97 | −47 / −89 / −97 |
| Hard-sync saw (slave at 2.37) | −48 / −67 / −152 | −36 / −58 / −136 | −24 / −53 / −87 | −17 / −48 / −78 | −23 / −56 / −56 |
| Hard-sync triangle | −49 / −53 / −55 | −36 / −41 / −43 | −24 / −28 / −31 | −18 / −21 / −24 | −11 / −17 / −17 |
| Audio-rate PWM (depth 0.3) | −47 / −50 / −52 | −35 / −38 / −40 | −24 / −27 / −28 | −21 / −25 / −27 | −17 / −18 / −18 |

A saw by each method, under 10 kHz (the last column over the whole band):

| Method | 110 | 440 | 1760 | 3520 | 7040 | 0–24 kHz at 1760 |
|---|---|---|---|---|---|---|
| Trivial | −50 | −38 | −27 | −21 | −16 | −23 |
| DPW order 2 | −63 | −51 | −40 | −34 | −33 | −27 |
| 2-point polyBLEP (ours) | −75 | −63 | −53 | −47 | −50 | −31 |
| 4-point Lagrange | −85 | −74 | −64 | −58 | −66 | −31 |
| 4-point cubic B-spline | −100 | −88 | −79 | −73 | −85 | −40 |
| 2-point at 2x, half-band down | −95 | −84 | −72 | −70 | −65 | −34 |
| 4-point B-spline at 2x | −133 | −122 | −110 | −112 | −107 | −36 |

**Findings.**

1. The 4-point cubic B-spline residual gains about 25 dB under 10 kHz at no measurable cost on the host (1.60 to
   1.64 ns per sample, a float32 prototype). It is the best gain per cycle in the whole engine. Its extra droop
   (−2.5 dB at 10 kHz) can be kept as an analog roll-off or made up by a shelf.
   Its residual, with `a` the distance to the step in samples: `2a/3 − a³/3 + a⁴/8 − 1/2` for `a < 1`,
   `−(2 − a)⁴/24` for `1 ≤ a < 2`, odd.
2. **Audio-rate PWM is not corrected** (`polyblep.c`, `osc_process_pair`): the edge is found by comparing both
   phases with the current pulse width. When the width moves faster than the phase, edges are missed, mistimed or
   created by the threshold itself. Its numbers equal a trivial oscillator's to the decibel. Slow PWM is fine.
3. **Triangle and sine hard sync are not corrected**, as the header says: the reset is a jump, which needs a BLEP,
   and a BLAMP for the slope.

### 2.2 Wavetables

**The methods.** One band-limited table per octave (a mipmap), the level chosen so that the top harmonic stays under
Nyquist; two levels crossfaded when the missing octave of harmonics is heard. Linear interpolation leaves images that
fall 12 dB each time the table doubles; a 4-point Hermite or an optimal 4-point kernel [O19] gains 30 to 50 dB at the
same size. Morphing between band-limited frames adds no aliasing; phase warps (bend, sync, FM) do, and the level must
be chosen for the warped frequency. Integrated wavetables [O17, O18] are the wavetable's DPW. Antiderivative
antialiasing applies too, since reading a table is a memoryless function of the phase [N1, N2, O20].

**Ours** (`dsp/osc/wavetable.c`): mipmaps per octave, 2048 to 512 points, linear in phase and between frames. A saw
table without warp is clean (−77 to −102 dB). Two weaknesses:

- The level is chosen so that harmonics stay under 0.55 × SR. Just below each switch, real fold-over passes above
  21.6 kHz: −35 dB at 412 Hz, −23 dB at 1650 Hz, −12 dB at 6600 Hz. Unheard by itself, but exactly what a ladder's
  drive or a distortion folds down.
- The sync warp is 10 to 15 dB worse than the analog oscillators' sync (−40 dB under 10 kHz at 1760 Hz): the slope
  jump is not corrected.

### 2.3 Sine, FM and feedback

**The sine.** SNR against the exact sine, measured:

| Table | Truncated | Linear | 4-point Hermite |
|---|---|---|---|
| 512 | 43 dB | 97 dB | 151 dB |
| 2048 (ours) | 55 dB | 121 dB | 154 dB |
| 4096 | 61 dB | 133 dB | 154 dB |

An odd polynomial on a quarter wave gives 83 dB at degree 5, 125 dB at degree 7. Recursive oscillators (coupled
form, Vicanek's quadrature oscillator [O21]: 3 multiplies) are the cheapest for a fixed frequency, but have no phase
input: for additive partials, not for phase modulation. Our 2048-point table with linear interpolation is the right
choice; it is not the source of any FM aliasing (the engine and an exact-sine model agree within 0.1 dB).

**FM.** `sin(ωc t + I sin(ωm t))` has sidebands `J_k(I)` at `fc ± k fm`, significant up to `k ≈ I + 1` (Carson
[O23]) and falling faster than exponentially beyond. So twice the rate goes a long way.

`fm6` (phase modulation at the sample rate, 12.6 rad at level 99), one modulator on one carrier, under 10 kHz /
whole band:

| Modulator level | 440 Hz | 1760 Hz | 2093 Hz (C7) | 3520 Hz |
|---|---|---|---|---|
| 80 (2.4 rad) | clean | −125 | – | −113 / −46 |
| 90 (5.8 rad) | clean | −117 / −76 | – | −42 / −10 |
| 99 (12.6 rad) | −110 | −68 / −7 | −42 / 0 | +1 / +1 |

The same pair at twice the rate, then a half-band down (model): −150 dB at 1760 Hz, −140 dB at C7, −86 dB at
3520 Hz. Four times adds nothing. The free alternative is to limit the index with the pitch, as the original's key
level scaling did: 7.4 rad at 1760 Hz, 5.9 rad at C7, 2.0 rad at 3520 Hz keep the folded sidebands under −70 dB.

**Feedback.** `y[n] = sin(φ[n] + β (y[n−1] + y[n−2]) / 2)`: the average of two samples is the original chip's
"anti-hunting" filter [O27]. At feedback 7 (β = π) what we measure is **not aliasing**: the averaged loop is unstable
at a third of the sample rate, and oscillates there (a line at 16.6 kHz, −8.5 dB, present even at 110 Hz), with chaos
around it; that gives −28 dB under 10 kHz at C7. Because the line sits at SR / 3, it also explains why `fm6`'s
aliasing differs with the rate (`tests/rates_known.txt`). Twice the rate cures feedback up to 6 (−64 to −88 dB) and
moves the line out of the band, but feedback 7 on a full-level operator stays near −34 dB: only a limit on the loop
gain would bring it under −70 dB, and it would change the sound. Whether the original behaves so at 7 is not
verified; it is a decision, not a defect.

Alternatives with a bounded band: modified FM [O24], feedback AM [O25], vector phase shaping [O26].

### 2.4 An oscillator before a saturator: the `mono` case

`mono` shows −45.5 dB of aliasing at C7 with its ladder driven hard. The saturator at 2x is clean by itself: a
triangle through the same drive stays at −84 dB. The cause is the saw's own aliases near Nyquist (−30 to −40 dB
between 14 and 24 kHz, outside any "under 10 kHz" criterion), which the tanh mixes with the harmonics down to
difference frequencies. The worst line at C7 is at 139 Hz, far below the note, where nothing masks it.

Saws of several kinds through the real ladder (drive 1, C7), worst alias under 10 kHz:

| Saw | 1x | 2x | 4x |
|---|---|---|---|
| 2-point polyBLEP (ours) | −35 | −49 | −48 |
| 4-point Lagrange | −34 | −52 | −50 |
| 4-point B-spline | −38 | −60 | −59 |
| Ideal (additive) | −34 | −52 | −58 |

Even an ideal saw stops at −52 dB at 2x: a half-band filter is always −6 dB at the original Nyquist, so the
harmonics between 20 and 24 kHz come back as images at 24 to 28 kHz, and the tanh mixes them down. The B-spline saw
does better than the ideal one because its droop removes just that content. Going under −70 dB needs a source with
nothing above 20 kHz and aliases under −80 dB, the ladder at 4x, and a longer first-stage filter (about 95 taps).

### 2.5 Noise and samples

White noise by xorshift32 [O30] and pink by a three-pole filter are fine as they are. The sample player
(`dsp/osc/splay.c`: a Kaiser-windowed sinc whose cutoff follows the speed, after Smith and Gossett [O29]) leaves
−78 to −98 dB up to twice the speed, and −55 dB at 3.3 times.

## 3. Filters

### 3.1 Linear filters

- **Chamberlin's state-variable filter** [F3]: two Euler integrators with a delay in the loop; approximate tuning,
  unstable above about a sixth of the rate. Obsolete unless oversampled.
- **Bilinear biquads** [F4]: an exact frozen response, but direct forms make transients, or blow up, when their
  coefficients move [F18].
- **Topology-preserving transform, zero-delay feedback** (Zavalishin [F1]; Simper [F2]): each integrator becomes
  trapezoidal and the instantaneous loop is solved by algebra. For the state-variable filter, with
  `g = tan(π fc / fs)` and `k = 1/Q`: `a1 = 1/(1 + g(g + k))`, `a2 = g a1`, `a3 = g a2`;
  `v1 = a1 ic1 + a2 (x − ic2)`, `v2 = ic2 + a2 ic1 + a3 (x − ic2)`; `ic ← 2v − ic`. The states are the capacitors'
  voltages, so it behaves under modulation: stability with time-varying coefficients is proved [F17, F41], and
  criteria exist for other structures [F40].
- **Cramping.** The bilinear transform maps infinity to Nyquist: above the cutoff everything is squeezed, a
  low-pass falls too fast, resonances narrow. Remedies: designs with a prescribed gain at Nyquist [F6], matched
  magnitude [F8], closed-form matched biquads [F5], or twice the rate, the only one that keeps the structure.
  Matched designs are direct forms: for static filters (an equalizer), not for a swept one.

**Ours** (`dsp/filter/svf_tpt`): the method above, coefficients ramped per sample over each block.

| Measure | Result |
|---|---|
| Resonance peak against the analog one, Q 10 | −0.06 to +3.5 cents from 100 Hz to 20 kHz; gain 20.01 dB (analog 20.01) |
| Cramping, low-pass at 10 kHz, Q 0.707 | −27.5 dB at 20 kHz (analog −12.3) |
| Band-pass set to Q 4, the Q measured | 4.05 at 2 kHz, 4.9 at 8 kHz, 7.6 at 14 kHz, 13.4 at 18 kHz |
| Cutoff alternating every block, Q 50 | bounded |
| Cost | 3.3 ns per sample |

Two gaps: the top octave is squeezed (the resonance narrows as the cutoff rises), and the cutoff cannot move faster
than the control rate, so an oscillator cannot modulate a filter. A per-sample path costs one division per sample,
against the rule "no division in inner loops": a decision to take.

### 3.2 The transistor ladder

- **Stilson and Smith** [F9]: four one-poles and a delay in the feedback; tuning and resonance interact.
- **Huovilainen** [F10]: the circuit's equation with a tanh in each stage,
  `dV_i/dt = ω (tanh(V_{i−1} / 2Vt) − tanh(V_i / 2Vt))`, Euler, a compensated delay, twice the rate, correction
  tables. Five tanh per sample.
- **D'Angelo and Välimäki** [F12]: a better circuit model, bilinear, whose distortion matches a circuit simulation;
  then a generalization with exact poles and an explicit, non-iterative solution of the loop.
- **Zavalishin** [F1]: the linear zero-delay ladder, `u = (x − k S) / (1 + k G⁴)`, `G = g / (1 + g)`, which
  self-oscillates at exactly the cutoff for `k = 4`; nonlinear versions solve the loop by Newton (2 to 4 steps) or
  in one step.
- **The one-step method** [F16]: write `tanh(x) = x · (tanh(x) / x)`, take the gain from the last state, solve the
  now linear loop. One nonlinearity per stage, no iteration; its author advises four times the rate.
- **Port-Hamiltonian, non-iterative** [F37]: provably stable schemes for this ladder and the Sallen-Key.
- **Comparisons.** Five digital ladders against a circuit simulation [F42]: a close linear match can hide large
  nonlinear differences, and the nonlinearities of the first stages matter most. Measurements on a real unit [F13].

**Ours** (`dsp/filter/ladder`): Zavalishin's linear ladder, then one saturation `2 tanh(u / 2)` at the input, at
2x by default. (Its header cites Huovilainen; the code is not his per-stage model.)

| Measure | 1x | 2x | 4x |
|---|---|---|---|
| Self-oscillation, frequency error | ≤ 0.1 cent | ≤ 0.1 cent | ≤ 0.1 cent |
| Cramping at 20 kHz, cutoff 10 kHz (analog −28.0 dB) | −55.7 | −31.6 | −28.9 |
| Driven saw, alias (A4 / E6 / A7) | −36 / −30 / −28 | −69 / −63 / −57 | −96 / −85 / −115 |
| Driven 5 kHz sine, alias under 20 kHz | −48 | −126 | −139 |
| Cost, ns per sample | 14.9 | 33.7 | 65.7 |

The gap is character, not accuracy. One tanh at the input gives a nearly pure sine at self-oscillation (harmonics
at −64 dB) and none of the stage-by-stage compression of the per-stage models, which the comparison above holds to
be what tells ladders apart.

**A saturation in each stage, 2026-12-04** (`ladder_set_stages`, `mono`'s `stage_saturation`): the circuit's
equation, the loop solved in one step with each gain taken from its stage's state (five divisions per internal
sample). Measured at 2x against the default:

| Case | Default | Stages |
|---|---|---|
| Small signal (−40 dB sine at a resonant cutoff) | 3.9 dB | 3.9 dB (within 0.05) |
| Self-oscillation at 880 Hz: pitch, third harmonic | 0.0 cent, −64 dB | −17.7 cents, −57 dB |
| A 100 Hz sine at +12 dB, cutoff 1 kHz: level, third harmonic | −5.0 dB, −17 dB | −2.4 dB, −14 dB |
| A saw at 110 Hz, mixer drive 0: harmonics | – | within 0.4 to 2 dB rms |
| The same, mixer drive 0.5 to 1 | – | 3 to 7 dB rms apart, up to 16 dB at the cutoff |
| Cost, `mono`, ns per sample | 56.8 | 78.4 |

So the two models are one sound while the mixer is low and two once it is pushed: `mono_d_overload` comes out
4.4 dB louder with 6 to 7 dB more above 1 kHz, `mono_acid_classic` within 1 dB. Whether it is the better sound is
for the ear; no recording of the instrument was compared.

### 3.3 Other topologies

| Circuit | What is published | Ours |
|---|---|---|
| Sallen-Key (MS-20) | The early version uses transistors as resistors; the later one is two buffered one-poles with diodes clipping in the feedback [F20]. Linear form in [F2]. | `scream`: two one-poles, the feedback node solved without delay, a tanh at the node. Self-oscillation within 4 cents, harmonics −35 dB. A driven saw aliases at −53 / −48 / −47 dB at 2x (−93 at 4x). |
| Diode ladder (TB-303, EMS) | The stages are coupled, so the poles are real and spread [F22]; EMS models with a polynomial and Newton [F23]. No peer-reviewed model of the TB-303. | none (the acid sounds use the transistor ladder) |
| OTA cascades and state-variable (Roland, Oberheim, Curtis chips) | No dedicated paper; modelled as one-pole cascades or state-variable filters with a tanh at each amplifier's input [F1, F24]. A full model of one such filter with CMOS inverters [F25]. | the linear SVF |
| Low-pass gate (Buchla) | A zero-delay structure, the vactrol as a one-pole whose time depends on the slope's sign [F29, F30]. | none |
| Diode-bridge Sallen-Key (MS-50) | A wave-digital model needing a 6-dimensional Newton solve: 80 % of a laptop core [F31]. | – |

### 3.4 The morph filter: a defect

`dsp/filter/morph` realises its tables as direct-form biquads whose five coefficients are ramped per sample. Its
comment says that two stable biquads lie in a convex stability region, so the ramp is stable. That guarantees
stability only for frozen coefficients. With the cutoff alternating between two values every block:

| Table, setting | Output for an input of 0.1 |
|---|---|
| `growl`, resonance 0.8 to 1, 100 ↔ 10 000 Hz | 2e15 to 4.7e21, or NaN |
| `growl`, 500 ↔ 4000 Hz and 500 ↔ 2000 Hz | NaN at some table positions |
| `growl`, position 1, 500 ↔ 1000 Hz | NaN even at resonance 0 |
| `classic`, 100 ↔ 10 000 Hz | bounded, with transients 12 dB over the static peak |

It is the parametric instability of the direct form that Laroche [F18] and Wishnick [F17] describe. The cure is in
the same papers: each section as a state-variable filter with an output mix, which is stable under any modulation,
with the same frozen response. It was reproduced on the filter alone, not through `va`; the existing test ("bounded
under fast random morphing") does not catch it. The morph drive also runs with no oversampling: −45 dB of aliasing
on a driven saw, −24 dB on an 8 kHz sine.

### 3.5 Circuit-modelling frameworks, antialiasing, machine learning

- **Frameworks.** The nodal DK method [F43, F44], wave digital filters with R-type adaptors and several
  nonlinearities [F45, F46], port-Hamiltonian methods [F49, F51]. All end in a Newton solve of several dimensions
  per sample, or tables. Within 8 300 cycles per sample for everything, what fits a Cortex-M7 is a hand-derived
  zero-delay structure with 1 to 5 scalar nonlinearities solved in one step.
- **Oversampling.** 4 to 8 times is the common practice for hard nonlinearities; the choice of filter is studied in
  [N3]. A half-band made of two all-pass branches [N4] costs far fewer multiplies than a FIR, with a nonlinear
  phase that matters when a dry path is mixed in.
- **Antiderivative antialiasing** [N1, N2]: `y[n] = (F(x[n]) − F(x[n−1])) / (x[n] − x[n−1])`, with `F` the
  nonlinearity's antiderivative. Half a sample of delay, and a low-pass in the linear region (−3 dB at 12 kHz at
  48 kHz), which is why it is paired with twice the rate. In a feedback loop the delay changes the response; it is
  compensated in [N5, N6]. Simple for a feed-forward shaper, delicate inside a resonant loop.
- **Machine learning.** Differentiable filters [F69, F70, F71] are training tools: the model that runs stays a
  classical filter, so they suit an embedded target (fit our own tables against a recording, offline). Black-box
  networks do not: a state-trajectory network of the MS-20's filter [F33] costs about 10 500 operations per sample
  at 48 kHz, more than the board's whole budget for one voice.

## 4. Envelopes, nonlinearities, effects, numerics

### 4.1 Envelopes

- **An analog ADSR** charges an RC towards a target beyond the end point:
  `y[n] = c y[n−1] + (1 − c) T`. The attack aims above the peak and is cut by a comparator (a truncated, nearly
  linear exponential); decay and release are true exponentials. Ours does exactly that (`dsp/env/adsr.c`), per
  sample: nothing to change.
- **The DX7's envelope** (public documentation [E1]): levels in steps of about 0.0235 dB; a decay of
  `0.2819 · 2^(qrate / 4)` dB per second with `qrate = rate · 41 / 64`, linear in dB; an attack that is **not**
  linear in dB: the level jumps to about 40 dB above the floor, then rises by an increment that shrinks as it nears
  the top, nearly linear in amplitude.

**`fm6` differs on both** (`dsp/env/env_rl.c`: linear in dB both ways, a rate law "chosen by ear"):

| Rate | A 96 dB decay on the DX7 | Ours | |
|---|---|---|---|
| 99 | 6.2 ms | 5.0 ms | 0.8 times |
| 50 | 1.33 s | 0.52 s | 2.6 times too fast |
| 30 | 12.6 s | 3.5 s | 3.6 times too fast |
| 0 | 340 s | 60 s | 5.7 times too fast |

An imported patch decays several times too fast in the range (20 to 60) where electric pianos and bells live, and
every slow attack is a silence followed by a late swell.

The page was then read line by line. It gives the decay as `0.2819 · 2^(qrate/4) · (1 + 0.25 (qrate mod 4))` dB per
second, "a reasonably good approximation to" `0.28 · 2^(qrate · 0.25)`, with `qrate = rate · 41 / 64`; a floor 3824
steps (89.9 dB) under full scale; and for a rising segment a jump to 1700 steps (39.98 dB) above the floor, then the
decay's rate times `2 + floor((full scale − level) / 256)`. Solving that last law (our derivation, not the page's):
the distance to full scale `x` follows `x' = −r (2 + x / 256)`, so a full attack lasts
`(256 / r) ln((2124 + 512) / 512)`, the time the decay takes to fall 9.9 dB. An attack is therefore about ten times
faster than a full decay at the same rate, where ours takes the same time. The page gives neither the level table
nor the release, and states no licence.

**Done on 2026-12-04.** `env_rl_step_db` follows the documented law: the falling slope above (measured 72.7 dB/s at
rate 50 for 72.3), and a rising segment that starts 40 dB above the floor and climbs at the falling slope times
`2 + floor(distance to full scale / 6.02 dB)`, on the operator's whole level (envelope, output level, keyboard
scaling, velocity) as on the instrument, band by band so that the result does not depend on the block length. An
imported voice's rates now mean what they meant. The ten native patches were converted, operator by operator and
segment by segment: a falling segment keeps its duration (`rate' = 15.6 + 0.855 rate`), a rising one its 10 to 90 %
rise time. What cannot be kept is the old attack's silence before the swell: a converted attack is heard at once.
Not done: the level table under 20 (the page does not give it; ours stays 0.75 dB per step down to 1), and the pitch
envelope, whose law the page does not give either (it keeps the line chosen by ear).

### 4.2 Saturation, clipper, limiter

| Stage | How | Measured | 
|---|---|---|
| Master soft clipper (`dsp/synth.c`) | linear to 0.5, tanh above, at 1x | a 5 kHz sine at 0 / +6 / +12 dBFS: worst alias −56 / −41 / −23 dB. Through the half-band at 2x: −85 / −64 / −46 dB |
| Distortion (`dsp/fx/dist.c`) | 2x | soft at 12 dB of drive: −111 dB; at 24 dB: −38 dB; at 36 dB: −26 dB; fold at 24 dB: −26 dB |
| Tape (`dsp/fx/tape.c`) | tanh at 1x | drive 0.3: −109 dB; 0.7: −69 dB; 1.0: −45 dB |
| Limiter (`dsp/fx/limiter.c`) | sliding minimum, release, box average [X1] | transparent on a steady tone; sample peak only: a tone at a quarter of the rate comes out at +1.44 dB true peak |
| DC blocker | one pole and one zero, corner 10 Hz [N7] | −0.96 dB at 20 Hz |

The clipper matters: of 230 renders, 100 reach its knee and 9 spend more than 1 % of their time above it (the
drones up to 38 %). At +6 dBFS on bright material an inharmonic line 41 dB under the note, below it, is not masked.
Its knee at −6 dBFS also means a clean full-scale sine leaves with 4 % of distortion. The approximate `fm_tanh`
(2.35 % of error at most) is not the cause: an exact tanh aliases the same within 0.5 dB.

### 4.3 Modulation, voices

Smoothing, LFOs at the control rate, the modulation matrix in the destination's own unit, MPE per channel, voice
stealing with a 3 ms fade, unison laws [X2] and the drift are in line with practice. A 7-bit controller costs about
10 dB of zipper noise over a continuous source (still −72 dB); a longer smoothing for values that come from a CC
would recover it.

### 4.4 Effects

| Effect | State of the art | Ours | Gap |
|---|---|---|---|
| Chorus | a bucket-brigade model: the delay line at its own variable clock, its input and output filters, its compander [X3, X4] | linear-interpolated taps, a triangle LFO, a 9 kHz low-pass | of character: clean, not "Juno"; a dip of up to 1.6 dB at 9 kHz from the interpolation |
| Fractional delay | 4-point Lagrange or Hermite for modulated lines; all-pass for fixed ones; sinc for large ratios [X5] | Hermite in the delay and the flanger, linear in the chorus and the rotary | small |
| Reverb | Schroeder and Moorer; Dattorro's plate [X6]; feedback delay networks, lossless conditions and time-varying matrices [X7, X8]; velvet noise [X9]; survey [X10] | Dattorro's tank, early reflections, a spring, an 8-line Hadamard network, shimmer | 16 lines or a velvet-noise decorrelator would raise the echo density: a refinement |
| Rotary speaker | Doppler and directivity models [X11] | interpolated Doppler lines | none that matters |
| Tape | hysteresis by the Jiles-Atherton model, oversampled [X12] | wow, flutter, tanh | of character; the model is costly |
| Compressor | feed-forward, detection in the log domain, a smooth decoupled peak detector, a soft knee [X1] | none | a missing effect |

### 4.5 Modal synthesis and numerics

The complex one-pole resonator [M1] is the form to use. One trap: `reso_tune` takes its cosine and sine from the
interpolated table, whose point falls short of the unit circle by up to 1.2e-6. A decay set to 10 s rings 9.3 to
9.6 s, one set to 30 s rings 25 to 26 s. `modal.c` and `piano.c` already correct it with a Newton step;
`reso_tune` does not (its users have short decays today).

## 5. The piano

### 5.1 What open and published models do that ours did not

Twelve open or published piano models were read from their documentation and papers (two modal models close to
ours, three waveguide models and their forks, a commuted model, a finite-difference string, three small MIT
projects without documented algorithms, the finite-element reference of Chabassier et al. [P5], a learned additive
model). What they model and we do not, by expected gain:

| # | Phenomenon | How it is done | Cost | Status |
|---|---|---|---|---|
| 1 | The soundboard as one instrument: a measured colour, a dense response | one set of poles, output weights per microphone fitted on a measured response [P1, P2]; or a dense plate [P8] | none | **done** (5.2), with our own means |
| 2 | Each key's own partial levels | from the board's response at each partial | none | **done** (5.2) |
| 3 | The attack's knock and the action's noise | the felt force, low-passed, into the board; a small bank of keybed resonances struck at note-on and at key return. Touch noises are told apart at equal hammer speed [P12] | 4 to 6 rotations, shared | the board's own knock is now within a few dB of the recordings; the action's noise is left |
| 4 | Dampers | a pad of a given length at a given place: a loss per partial of the same form as the strike weight; a fall time; a half-pedal; a kick at landing [P13, P14] | none per sample | left: no recording of releases to set it on |
| 5 | The bass's top partials | 64 partials stop near 2.4 kHz at A0, 3.7 kHz at E1; a free mode decimated by 2 is the same mode squared, so the ringing can run at half the rate [P15] | −45 % of the free ringing, or 120 modes at today's cost | left |
| 6 | Stretched tuning | octaves tuned on the partials: 2:1 in the treble, 4:2 in the middle, 6:3 in the bass, from the strings' own stiffness [P16, P17] | none | measured (below), next |
| 7 | Unison strings coupled by the bridge | per partial, the strings' normal modes on the bridge's admittance [P4]; both polarizations; una corda as another excitation | none with a 2 × 2 closed form | left: the largest piece |
| 8 | The felt | a rate term (hysteresis) [P18, P19], a stiffer core, a strike point that moves along the keys [P20] | 10 operations per contact sample | left |
| 9 | The pedal's resonance | a noise when the dampers lift, held keys answering without the pedal, more partials in the bass [P21, P22] | 10 to 20 rotations, shared | left |
| 10 | Duplex segments | 2 or 3 undamped resonators per treble voice; damping the front duplex is clearly heard from D4 up [P23] | 2 or 3 rotations | left |
| 11 | The hammer's flexible shank | a spring between head and shank: 10 to 25 dB less force near 600 Hz on a bass note [P24] | 10 operations per contact sample | left: MIDI carries no touch |
| 12 | Longitudinal part, where it is heard | heard up to C5, faint from A3 [P10]: ours runs on all keys | saves about 20 % of a loud middle voice | left |

Not worth the cycles: the pitch glide from the tension (about 1 cent at ff on C4), a separate longitudinal
precursor (the contact already contains it).

**Questionable in our model**, from the same reading: the strike's spread (±4 % of the length is far wider than a
felt: a fit that hides the comb); the loss law `b2 f²` with one `b2` for all keys (the patches already need 0.15 of
it); the secondary bank's level, which depends on neither the partial, the blow nor the mistuning; the sympathetic
bank's resampling (a one-pole before a decimation by 4, a line between samples after: images 12 dB under a 4 kHz
resonator); the hammer's end of contact counted in samples (1 ms at 48 kHz, 0.5 ms at 96 kHz).

### 5.2 What was measured and changed on 2026-12-03

The piano was compared with two recorded grands (kept local), 11 notes and 3 velocity layers each.

**The board's colour.** The level of each recorded partial over its level in our bare bridge force, a level per
note taken out, gives the transfer the recordings ask of the board: a smooth curve, the lows about 10 dB over the
mids, little below 80 Hz. Our board made lumps of ±10 dB a third of an octave wide instead (random signs between
neighbouring resonances): the balance of whole groups of partials changed from key to key (A4's partials 3 to 5
came out 23 dB too loud against its first two, on both recordings), and its low resonances answered each blow of the
treble with a knock 15 dB too loud. The resonances now follow the measured curve with alternate signs, within 2 dB.

| Balance against the first recorded grand, rms | Partials 3–5 | 6–10 | 11–20 |
|---|---|---|---|
| Before | 12 dB | 10 dB | 12 dB |
| After | 5 dB | 7 dB | 6.5 dB |
| Between the two recorded grands | about 4 dB | | |

**Each partial's level.** A board has hundreds of modes; 48 resonances cannot give its fine structure. It is now
given per partial when a note is built, from the transfer of the 224-mode synthetic plate that already set the
decays [P8], at no cost per sample. The partials' levels spread around their trend by 4.8 to 5.3 dB, against 5.0 and
6.1 on the recordings (3.9 before).

**The bass strings' stiffness** was 1.4 to 1.8 times too high at A1; it is now level from C3 to A1, as measured.

**Tuning, measured, then changed** (parameter `stretch`, 1 by default). The fundamentals of both recorded grands against equal temperament, in cents
from A4, and a stretch computed from our own stiffness law (octaves 6:3 below E2, 4:2 to C4, 2:1 above):

| | A1 | A2 | C3 | A3 | C5 | A5 | C6 | A6 |
|---|---|---|---|---|---|---|---|---|
| First grand | −9.1 | −6.9 | −3.3 | +0.5 | +3.6 | +7.3 | +5.6 | +10.1 |
| Second grand | −6.0 | −3.1 | −8.0 | −2.6 | +2.1 | +1.7 | +6.7 | +8.2 |
| From our stiffness | −5.6 | −3.4 | −3.1 | −1.8 | +0.6 | +3.5 | +5.1 | +13.8 |

## 6. Plan, ranked

By what is heard, then by cost. "Sound" says whether fingerprints change.

| # | Change | Gain expected | Cost on the M7 (estimate) | Sound |
|---|---|---|---|---|
| 1 | **Done.** Morph filter: sections as state-variable filters with an output mix; a test with the cutoff hopping at each block (peak 0.27 for 0.1 in, NaN before) | no divergence, no 12 dB transients | the same | `va_morph_growl` |
| 2 | **Done.** `fm6` envelopes: the documented rate law and attack shape (`env_rl_step_db`); the ten native patches' rates converted (a fall keeps its time, a rise its 10 to 90 % time) | imported patches decay and swell as they should | none | all of `fm6` |
| 3 | **Done.** Oscillators: the 4-point cubic B-spline residual. Measured: saw at 2.5 kHz −53 → −81 dB under 10 kHz, −28.5 → −37 dB over the band; `mono` overdriven at C7 −45.5 → −56.7 dB; 0.1 to 0.4 dB less between 5 and 10 kHz | none measured on the host | 70 fingerprints |
| 4 | **Done for the analog oscillators** (`osc_process_pair`; the wavetable's sync warp is left). PWM at audio rate and hard sync of triangle and sine: the missing corrections. Measured at 1760 Hz, worst alias under 10 kHz: PWM −30 → −58 dB, synced triangle −28 → −53 dB, synced sine −37 → −62 dB, the pair's plain triangle −54 → −84 dB | from a trivial oscillator's level to polyBLEP's (about 25 dB) | a few operations per event | those cases |
| 5 | **Done** (parameter `oversample`, 2x by default; measured C7 at level 99: −41 → −94 dB, feedback 6: −99.6 dB, feedback 7 stays at −35 dB, the loop's own oscillation; host cost 74 → 148 ns per voice and sample for a note at 2x with six sounding operators). `fm6`: operators at twice the rate for the voices that need it (pitch × ratio × index, decided at note-on), or the index limited with the pitch | C7 at level 99: −42 → −140 dB | twice the operators for those voices only; none for the limit | high notes |
| 6 | Master clipper through the existing half-band at 2x; reconsider its knee | +6 dBFS mix: −41 → −64 dB | 150 to 250 cycles per sample, 23 samples of latency | hot mixes |
| 7 | Morph drive at 2x; scream and distortion at 4x above a drive threshold | −45 → about −75 dB; −47 → −91 dB; −26 → about −50 dB | only when driven | driven patches |
| 8 | Piano. **Done:** the soundboard, each partial's level, the bass stiffness (5.2), the stretched tuning (`stretch`), the contact's end in time, a cubic for the sympathetic strings. Left: the dampers, the unison coupled by the bridge, the action's noise, the bass's top partials (5.1) | realism | none to small | piano |
| 9 | **Done as a mode of `mono`** (`stage_saturation`, off by default; `ladder_set_stages`; to be judged by ear; not in `va` and `wt`). Ladder: a per-stage nonlinearity as a "character" mode | a level-dependent resonance, a richer drive (to be judged by ear) | 60 to 80 cycles per tick | a new mode |
| 10 | A diode ladder | the missing topology (acid) | as the ladder | new |
| 11 | A compressor in the rack; a true-peak option in the limiter; a bucket-brigade chorus | glue; no overshoot; character | 60 to 100 cycles per sample each | new |
| 12 | **Done:** `reso_tune` normalized. Left: the DC blocker at 5 Hz; matched designs for the static equalizer; wavetable levels chosen for 0.5 × SR | small | none | last bits |
| 13 | Tests: aliasing over the whole band, below the fundamental and A-weighted; zipper; true peak | guards the above | host only | none |

Not advised: changing the smoothing, the ADSR, the SVF's or the ladder's tuning, the half-band, the sine table, the
noise.

## References

Checked on Crossref, the DAFx archive (`dafx.de/paper-archive`) or the author's page, unless marked (partial).

**Oscillators**

- [O1] T. Stilson, J. Smith, "Alias-free digital synthesis of classic analog waveforms", ICMC 1996.
- [O2] E. Brandt, "Hard sync without aliasing", ICMC 2001 (from citing documents).
- [O3] V. Välimäki, "Discrete-time synthesis of the sawtooth waveform with reduced aliasing", IEEE SPL 12(3), 2005, doi:10.1109/LSP.2004.842271.
- [O4] V. Välimäki, A. Huovilainen, "Antialiasing oscillators in subtractive synthesis", IEEE SPM 24(2), 2007, doi:10.1109/MSP.2007.323276.
- [O5] V. Välimäki, J. Nam, J. Smith, J. Abel, "Alias-suppressed oscillators based on differentiated polynomial waveforms", IEEE TASLP 18(4), 2010, doi:10.1109/TASL.2009.2026507.
- [O6] J. Nam, V. Välimäki, J. Abel, J. Smith, "Efficient antialiasing oscillator algorithms using low-order fractional delay filters", IEEE TASLP 18(4), 2010, doi:10.1109/TASL.2009.2035039.
- [O7] V. Välimäki, J. Pekonen, J. Nam, "Perceptually informed synthesis of bandlimited classical waveforms using integrated polynomial interpolation", JASA 131(1), 2012, doi:10.1121/1.3651227.
- [O8] H.-M. Lehtonen, J. Pekonen, V. Välimäki, "Audibility of aliasing distortion in sawtooth signals and its implications for oscillator algorithm design", JASA 132(4), 2012, doi:10.1121/1.4748964.
- [O9] J. Kleimola, V. Välimäki, "Reducing aliasing from synthetic audio signals using polynomial transition regions", IEEE SPL 19(2), 2012, doi:10.1109/LSP.2011.2177819.
- [O10] J. Pekonen, J. Nam, J. Smith, V. Välimäki, "Optimized polynomial spline basis function design for quasi-bandlimited classical waveform synthesis", IEEE SPL 19(3), 2012, doi:10.1109/LSP.2012.2183123.
- [O11] J. Pekonen, V. Lazzarini, J. Timoney, J. Kleimola, V. Välimäki, "Discrete-time modelling of the Moog sawtooth oscillator waveform", EURASIP JASP 2011, doi:10.1155/2011/785103.
- [O12] F. Esqueda, V. Välimäki, S. Bilbao, "Rounding corners with BLAMP", DAFx-16.
- [O13] F. Esqueda, S. Bilbao, V. Välimäki, "Aliasing reduction in clipped signals", IEEE TSP 64(20), 2016, doi:10.1109/TSP.2016.2585091.
- [O14] P. P. La Pastina, S. D'Angelo, "A general antialiasing method for sine hard sync", DAFx20in22, 2022.
- [O15] Roth, Keller, Castañeda, Studer, "Alias-free oscillator synchronization via additive synthesis", DAFx26.
- [O16] V. Välimäki, A. Huovilainen, "Oscillator and filter algorithms for virtual analog synthesis", CMJ 30(2), 2006, doi:10.1162/comj.2006.30.2.19.
- [O17] G. Geiger, "Table lookup oscillators using generic integrated wavetables", DAFx-06.
- [O18] A. Franck, V. Välimäki, "Higher-order integrated wavetable and sampling synthesis", JAES 61(9), 2013.
- [O19] O. Niemitalo, "Polynomial interpolators for high-quality resampling of oversampled audio", 2001.
- [O20] L. Gabrielli, S. Squartini, "Simplifying antiderivative antialiasing with lookup table integration", DAFx25.
- [O21] M. Vicanek, "A new recursive quadrature oscillator", 2015, vicanek.de/articles/QuadOsc.pdf.
- [O22] C. Turner, "Recursive discrete-time sinusoidal oscillators", IEEE SPM 20(3), 2003, doi:10.1109/MSP.2003.1203213.
- [O23] J. Carson, "Notes on the theory of modulation", Proc. IRE 10(1), 1922, doi:10.1109/JRPROC.1922.219793.
- [O24] V. Lazzarini, J. Timoney, "Theory and practice of modified frequency modulation synthesis", JAES 58(6), 2010.
- [O25] J. Kleimola, V. Lazzarini, V. Välimäki, J. Timoney, "Feedback amplitude modulation synthesis", EURASIP JASP 2011, doi:10.1155/2011/434378.
- [O26] J. Kleimola, V. Lazzarini, J. Timoney, V. Välimäki, "Vector phaseshaping synthesis", DAFx-11.
- [O27] K. Shirriff, "Yamaha DX7 chip reverse-engineering, part 4: how algorithms are implemented", 2021, righto.com.
- [O28] D. Massie, "Wavetable sampling synthesis", in Applications of DSP to Audio and Acoustics, doi:10.1007/0-306-47042-x_8.
- [O29] J. Smith, P. Gossett, "A flexible sampling-rate conversion method", ICASSP 1984, doi:10.1109/ICASSP.1984.1172555.
- [O30] G. Marsaglia, "Xorshift RNGs", J. Stat. Software 8(14), 2003, doi:10.18637/jss.v008.i14.
- [O31] Shan, Hantrakul, Chen, Avent, Trevelyan, "Differentiable wavetable synthesis", ICASSP 2022, doi:10.1109/ICASSP43922.2022.9746940.

**Filters**

- [F1] V. Zavalishin, *The Art of VA Filter Design*, rev. 2.1.2, 2020.
- [F2] A. Simper, "Linear trapezoidal integrated state variable filter with low noise optimisation", 2011; "Solving the continuous SVF equations using trapezoidal integration and equivalent currents", 2013; "Solving the continuous Sallen Key low pass equations", cytomic.com/technical-papers.
- [F3] H. Chamberlin, *Musical Applications of Microprocessors*, 2nd ed., 1985.
- [F4] R. Bristow-Johnson, "Audio EQ Cookbook", W3C Note, 2021.
- [F5] M. Vicanek, "Matched second order digital filters", 2016; "Matched one-pole digital shelving filters", 2019, vicanek.de.
- [F6] S. Orfanidis, "Digital parametric equalizer design with prescribed Nyquist-frequency gain", JAES 45(6), 1997 (partial).
- [F8] M. Massberg, "Digital low-pass filter design with analog-matched magnitude response", AES Conv. 131, 2011 (partial).
- [F9] T. Stilson, J. Smith, "Analyzing the Moog VCF with considerations for digital implementation", ICMC 1996.
- [F10] A. Huovilainen, "Non-linear digital implementation of the Moog ladder filter", DAFx-04.
- [F12] S. D'Angelo, V. Välimäki, "An improved virtual analog model of the Moog ladder filter", ICASSP 2013, doi:10.1109/ICASSP.2013.6637744; "Generalized Moog ladder filter", parts I and II, IEEE/ACM TASLP 22(12), 2014, doi:10.1109/TASLP.2014.2352495 and doi:10.1109/TASLP.2014.2352556.
- [F13] E. Paschou, F. Esqueda, V. Välimäki, J. Mourjopoulos, "Modeling and measuring a Moog voltage-controlled filter", APSIPA ASC 2017, doi:10.1109/APSIPA.2017.8282295.
- [F14] T. Hélie, "Volterra series and state transformation for real-time simulations of audio circuits including saturations: application to the Moog ladder filter", IEEE TASLP 18(4), 2010, doi:10.1109/TASL.2009.2035211.
- [F16] "mystran", "Cheap non-linear zero-delay filters", KVR forum, 2012.
- [F17] A. Wishnick, "Time-varying filters for musical applications", DAFx-14.
- [F18] J. Laroche, "On the stability of time-varying recursive filters", JAES 55(6), 2007 (partial).
- [F19] T. Stilson, "Efficiently-variable non-oversampled algorithms in virtual-analog music synthesis", PhD thesis, Stanford, 2006.
- [F20] T. Stinchcombe, "A study of the Korg MS10 & MS20 filters", 2006.
- [F22] T. Stinchcombe, "Analysis of the Moog transistor ladder and derivative filters", 2008.
- [F23] M. Civolani, F. Fontana, "A nonlinear digital model of the EMS VCS3 voltage-controlled filter", DAFx-08; F. Fontana, M. Civolani, IEEE TASLP 18(4), 2010, doi:10.1109/TASL.2010.2046287; S. Zambon, F. Fontana, "Efficient polynomial implementation of the EMS VCS3 filter model", DAFx-11.
- [F24] Ó. Bogason, K. Werner, "Modeling circuits with operational transconductance amplifiers using wave digital filters", DAFx-17.
- [F25] L. Köper, M. Holters, F. Esqueda, J. Parker, "A virtual analog model of the EDP Wasp VCF", DAFx20in22.
- [F28] V. Lazzarini, J. Timoney, "Linear and nonlinear digital filters: from the analog and beyond", CMJ 45(2), 2021, doi:10.1162/comj_a_00599.
- [F29] J. Parker, S. D'Angelo, "A digital model of the Buchla lowpass-gate", DAFx-13.
- [F30] J. Najnudel, R. Müller, T. Hélie, D. Roze, "Power-balanced dynamic modeling of vactrols", DAFx23.
- [F31] M. Rest, J. Parker, K. Werner, "WDF modeling of a Korg MS-50 based non-linear diode bridge VCF", DAFx-17.
- [F33] J. Parker, F. Esqueda, A. Bergner, "Modelling of nonlinear state-space systems using a deep neural network", DAFx-19.
- [F37] M. Danish, S. Bilbao, M. Ducceschi, "Applications of port Hamiltonian methods to non-iterative stable simulations of the Korg35 and Moog 4-pole VCF", DAFx20in21, doi:10.23919/DAFx51585.2021.9768301.
- [F39] K. Werner, R. McClellan, "Moog ladder filter generalizations based on state variable filters", DAFx2020.
- [F40] K. Werner, R. McClellan, "Time-varying filter stability and state matrix products", DAFx20in22.
- [F41] R. McClellan, "Stability analysis of time-varying virtual analog filters", DAFx26.
- [F42] H. Oyama, "Quantifying nonlinear behavior in digital Moog ladder filters: cross-implementation comparison and common-core ablation", DAFx26.
- [F43] D. Yeh, J. Abel, J. Smith, "Automated physical modeling of nonlinear audio circuits for real-time audio effects, part I", IEEE TASLP 18(4), 2010, doi:10.1109/TASL.2009.2033978.
- [F44] M. Holters, U. Zölzer, "A generalized method for the derivation of non-linear state-space models from circuit schematics", EUSIPCO 2015, doi:10.1109/EUSIPCO.2015.7362548.
- [F45] K. Werner et al., "Resolving wave digital filters with multiple/multiport nonlinearities" and "Wave digital filter adaptors for arbitrary topologies and multiport linear elements", DAFx-15.
- [F46] A. Bernardini, E. Bozzo, F. Fontana, A. Sarti, "A wave digital Newton-Raphson method for virtual analog modeling of audio circuits with multiple one-port nonlinearities", IEEE/ACM TASLP 29, 2021, doi:10.1109/TASLP.2021.3084337.
- [F49] A. Falaize, T. Hélie, "Passive guaranteed simulation of analog audio circuits: a port-Hamiltonian approach", Applied Sciences 6(10), 2016, doi:10.3390/app6100273.
- [F51] M. Ducceschi, S. Bilbao, C. Webb, "Non-iterative schemes for the simulation of nonlinear audio circuits", DAFx20in21.
- [F54] F. Fontana, E. Bozzo, "Explicit fixed-point computation of nonlinear delay-free loop filter networks", IEEE/ACM TASLP 26(10), 2018, doi:10.1109/TASLP.2018.2847442.
- [F69] B. Kuznetsov, J. Parker, F. Esqueda, "Differentiable IIR filters for machine learning applications", DAFx2020.
- [F70] F. Esqueda, B. Kuznetsov, J. Parker, "Differentiable white-box virtual analog modeling", DAFx20in21, doi:10.23919/DAFx51585.2021.9768272.
- [F71] E. Gerat, P. Bhattacharya, U. Zölzer, "A differentiable digital Moog filter for machine learning applications", DAFx23.
- [F78] S. D'Angelo, L. Gabrielli, L. Turchet, "Fast approximation of the Lambert W function for virtual analog modelling", DAFx-19.
- [F82] D. Rossum, "The 'ARMAdillo' coefficient encoding scheme for digital audio filters", IEEE ASSP Workshop 1991, doi:10.1109/ASPAA.1991.634131.

**Nonlinearities, oversampling**

- [N1] J. Parker, V. Zavalishin, E. Le Bivic, "Reducing the aliasing of nonlinear waveshaping using continuous-time convolution", DAFx-16.
- [N2] S. Bilbao, F. Esqueda, J. Parker, V. Välimäki, "Antiderivative antialiasing for memoryless nonlinearities", IEEE SPL 24(7), 2017, doi:10.1109/LSP.2017.2675541.
- [N3] J. Kahles, F. Esqueda, V. Välimäki, "Oversampling for nonlinear waveshaping: choosing the right filters", JAES 67(6), 2019, doi:10.17743/jaes.2019.0012.
- [N4] R. Valenzuela, A. Constantinides, "Digital signal processing schemes for efficient interpolation and decimation", IEE Proc. G 130(6), 1983, doi:10.1049/ip-g-1.1983.0044.
- [N5] M. Holters, "Antiderivative antialiasing for stateful systems", Applied Sciences 10(1), 2019, doi:10.3390/app10010020.
- [N6] P. P. La Pastina, S. D'Angelo, "Antiderivative antialiasing with frequency compensation for stateful systems", DAFx20in22.
- [N7] R. Yates, R. Lyons, "DC blocker algorithms", IEEE SPM 25, 2008, doi:10.1109/MSP.2007.914713.
- [N8] P. P. La Pastina, S. D'Angelo, L. Gabrielli, "Arbitrary-order IIR antiderivative antialiasing", DAFx20in21, doi:10.23919/DAFx51585.2021.9768266.
- [N9] V. Zheleznov, S. Bilbao, "Interpolation filters for antiderivative antialiasing", DAFx24.

**Envelopes, effects, modal**

- [E1] "Dx7Envelope", wiki of the music-synthesizer-for-android project (documentation only).
- [X1] D. Giannoulis, M. Massberg, J. Reiss, "Digital dynamic range compressor design: a tutorial and analysis", JAES 60(6), 2012.
- [X2] A. Szabo, "How to emulate the super saw", KTH, 2010.
- [X3] C. Raffel, J. Smith, on modelling bucket-brigade device circuits, DAFx-10 (title not re-read).
- [X4] M. Holters, J. Parker, "A combined model for a bucket brigade device and its input and output filters", DAFx-18.
- [X5] T. Laakso, V. Välimäki, M. Karjalainen, U. Laine, "Splitting the unit delay", IEEE SPM 13, 1996, doi:10.1109/79.482137.
- [X6] J. Dattorro, "Effect design, part 1: reverberator and other filters", JAES 45(9), 1997.
- [X7] S. Schlecht, E. Habets, "On lossless feedback delay networks", IEEE TSP 65, 2017, doi:10.1109/TSP.2016.2637323.
- [X8] S. Schlecht, E. Habets, "Time-varying feedback matrices in feedback delay networks and their application in artificial reverberation", JASA 138, 2015, doi:10.1121/1.4928394.
- [X9] V. Välimäki, B. Holm-Rasmussen, B. Alary, H.-M. Lehtonen, "Late reverberation synthesis using filtered velvet noise", Applied Sciences 7, 2017, doi:10.3390/app7050483.
- [X10] V. Välimäki, J. Parker, L. Savioja, J. Smith, J. Abel, "Fifty years of artificial reverberation", IEEE TASLP 20, 2012, doi:10.1109/TASL.2012.2189567.
- [X11] J. Smith, S. Serafin, J. Abel, D. Berners, on the Doppler effect and the rotary speaker, DAFx-02 (title not re-read).
- [X12] J. Chowdhury, on the physical modelling of analog tape machines, DAFx-19 (title not re-read).
- [M1] M. Mathews, J. Smith, "Methods for synthesizing very high Q parametrically well behaved two pole filters", SMAC 2003.
- [M2] V. Välimäki, J. Pakarinen, C. Erkut, M. Karjalainen, "Discrete-time modelling of musical instruments", Rep. Prog. Phys. 69, 2006, doi:10.1088/0034-4885/69/1/R01.

**Piano**

- [P1] B. Bank, S. Zambon, F. Fontana, "A modal-based real-time piano synthesizer", IEEE TASLP 18(4), 2010, doi:10.1109/TASL.2010.2040524.
- [P2] B. Bank, "Perceptually motivated audio equalization using fixed-pole parallel second-order filters", IEEE SPL, 2008, doi:10.1109/LSP.2008.921473.
- [P3] B. Bank, J. Chabassier, "Model-based digital pianos: from physics to sound synthesis", IEEE SPM 36(1), 2019, doi:10.1109/MSP.2018.2872349.
- [P4] G. Weinreich, "Coupled piano strings", JASA 62, 1977, doi:10.1121/1.381677.
- [P5] J. Chabassier, A. Chaigne, P. Joly, "Modeling and simulation of a grand piano", JASA 134, 2013, doi:10.1121/1.4809649.
- [P8] K. Ege, X. Boutillon, M. Rébillat, "Vibroacoustics of the piano soundboard: (non)linearity and modal properties in the low- and mid-frequency ranges", J. Sound Vib. 332, 2013, doi:10.1016/j.jsv.2012.10.012; X. Boutillon, K. Ege, "Vibroacoustics of the piano soundboard: reduced models, mobility synthesis, and acoustical radiation regime", J. Sound Vib., 2013, doi:10.1016/j.jsv.2013.03.015.
- [P10] B. Bank, H.-M. Lehtonen, "Perception of longitudinal components in piano string vibrations", JASA 128, 2010, doi:10.1121/1.3453420; B. Bank, L. Sujbert, JASA 117, 2005, doi:10.1121/1.1868212.
- [P12] W. Goebl, R. Bresin, I. Fujinaga, "Perception of touch quality in piano tones", JASA 136, 2014, doi:10.1121/1.4896461.
- [P13] H.-M. Lehtonen, A. Askenfelt, V. Välimäki, "Analysis of the part-pedaling effect in the piano", JASA 126, 2009, doi:10.1121/1.3162438.
- [P14] A. Askenfelt, E. Jansson, "From touch to string vibrations. III: string motion and spectra", JASA 93, 1993, doi:10.1121/1.406680.
- [P15] L. Trautmann, R. Rabenstein, "Multirate simulations of string vibrations including nonlinear fret-string interactions using the functional transformation method", EURASIP JASP 2004, doi:10.1155/S1110865704312059.
- [P16] F. Rigaud, B. David, L. Daudet, "A parametric model and estimation techniques for the inharmonicity and tuning of the piano", JASA 133, 2013, doi:10.1121/1.4799806.
- [P17] N. Giordano, "Explaining the Railsback stretch in terms of the inharmonicity of piano tones and sensory dissonance", JASA 138, 2015, doi:10.1121/1.4931439.
- [P18] A. Stulov, "Hysteretic model of the grand piano hammer felt", JASA 97, 1995, doi:10.1121/1.411912.
- [P19] K. Hunt, F. Crossley, "Coefficient of restitution interpreted as damping in vibroimpact", J. Appl. Mech. 42, 1975, doi:10.1115/1.3423596.
- [P20] H. Conklin, "Design and tone in the mechanoacoustic piano. Part I. Piano hammers and tonal effects", JASA 99, 1996, doi:10.1121/1.414947.
- [P21] H.-M. Lehtonen, H. Penttinen, J. Rauhala, V. Välimäki, "Analysis and modeling of piano sustain-pedal effects", JASA 122, 2007, doi:10.1121/1.2756172.
- [P22] S. Zambon, H.-M. Lehtonen, B. Bank, "Simulation of piano sustain-pedal effect by parallel second-order filters", DAFx-08.
- [P23] F. Öberg, A. Askenfelt, "Acoustical and perceptual influence of duplex stringing in grand pianos", JASA 131, 2012, doi:10.1121/1.3664049.
- [P24] J. Chabassier, M. Duruflé, "Energy based simulation of a Timoshenko beam in non-forced rotation. Influence of the piano hammer shank flexibility on the sound", J. Sound Vib. 333, 2014, doi:10.1016/j.jsv.2014.08.017.

**Not checked** (cited from memory or second hand; to be checked before being quoted): J. Chowning, JAES 21(7),
1973; the Minimoog's and ARP's contour circuits; the eigenvalue form of Weinreich's coupled strings as recalled in
5.1; the feedback depth of the original FM instrument at level 7; the licence of the half-band library by L. de
Soras (treated as not to be read); any peer-reviewed model of the TB-303's filter, of the Polivoks, of the
Steiner-Parker filter or of the Curtis, SSM and Roland filter chips (none was found); any peer-reviewed bound on
fast tanh approximations (none was found; ours is the rational `x (27 + x²) / (27 + 9x²)`, 2.35 % at most,
measured).
