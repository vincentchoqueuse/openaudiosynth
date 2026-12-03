# The piano engine

`dsp/engines/piano.{c,h}`: three instruments behind one engine, chosen by `model`.

- **acoustic**: a grand modelled from physics.
- **tines**: an electric piano with tines, also modelled from physics.
- **measured**: a recorded tine piano, replayed from the modes found in its notes.

This page gives the equations and the values used, and how each model was checked against recordings. The equation
numbers (eq. N) are those of Bank, Zambon & Fontana 2010, which the code follows.

## 1. The acoustic model

### 1.1 The strings: a bank of modes

Each note is a bank of up to 96 transverse modes (`partials`), all below 14 kHz and below 0.45 × SR. Mode $k$ is a
complex one-pole resonator whose output is the imaginary part of its state (`dsp/filter/resonator.h`):

$$z_k[n+1] = r_k\, e^{i\omega_k} z_k[n] + g_k F[n], \qquad y[n] = \textstyle\sum_k \operatorname{Im} z_k[n]$$

Its impulse response is the sampled response of the string mode, with a leading zero (eqs. 10–11). The string's
displacement at sample $n$ therefore does not depend on the hammer's force at $n$, so the hammer and the string can
be solved one after the other, with no delay-free loop.

**Frequencies.** A stiff string's partials are stretched, more and more up the keyboard (eqs. 4–7):

$$f_k = k f_0 \sqrt{\frac{1 + B k^2}{1 + B}}$$

The stiffness $B$ follows Fletcher (1964) and Conklin (1996): $\log_{10} B$ rises 0.039 a semitone above C3. From C3
down to A1 it stays level, as measured on two recorded grands (0.9 to 1.2 × 10⁻⁴ at A1, where a law rising towards
the bass gave 1.7 × 10⁻⁴), and it rises again in the last octave. The setting `inharmonicity` scales it.

**Tuning (`stretch`, 1 by default).** A tuner sets an octave beatless on a pair of partials, and stretched
partials make that octave a little wide. With the upper note's $m$-th partial on the lower's $2m$-th, the octave is
wider than 2 by $1200 \log_2 \sqrt{(1 + 4m^2 B)/(1 + m^2 B)} \approx 2597\, m^2 B$ cents. The engine sums this key by
key from A4 with its own $B$: octaves 2:1 from C4 up, 4:2 down to E2, 6:3 below (Railsback's curve; Rigaud, David &
Daudet 2013; Giordano 2015). Against the fundamentals of two recorded grands, in cents from A4: A1 −5.6 for −9.1 and
−6.0; A2 −3.4 for −6.9 and −3.1; C6 +5.1 for +5.6 and +6.7; A6 +13.8 for +10.1 and +8.2. It is held within ±35
cents, follows `inharmonicity`, and the sympathetic strings are tuned with it. At 0 the piano is in strict equal
temperament, as it was (a synth layered in unison in the top or bottom octaves may prefer it).

**Losses.** Each partial loses energy as

$$\sigma_k = b_1 + b_2 f_k^2$$

- $b_1 = 6.91 / T_{60}$, where $T_{60}$ is `decay` at C4, scaled by `decay_track` octaves of ringing time per
  octave of keyboard.
- $b_2 = 6 \times 10^{-7} \times$ `damping`. It models the string's internal losses: the high partials die first.

**String values along the keyboard.** The speaking length is

$$L = \min(1.95,\; 0.62 \cdot 2^{-0.92 (n - 60) / 12}) \text{ m}$$

The mass per length $\mu$ is interpolated between key points. The tension follows from the pitch:
$T_0 = 4 L^2 f_0^2 \mu$ (eq. 6). There is one string per note up to A1 (note 28), two up to G#2 (note 43), and
three above.

### 1.2 The hammer

The hammer is a mass $m_h$ with felt that hardens as it is squeezed:

$$F = K\, d^{\,p} \quad (d > 0), \qquad m_h \ddot y_h = -F$$

$d$ is how far the felt is pressed: the hammer's position minus the string's displacement under it (eq. 15). $F$
drives every mode through $g_k$ (eq. 14). The hammer and the string are solved sample by sample while they touch, so
the contact time, and with it the brightness, follows the blow. The hammer leaves after at most 25 ms.

- **Values along the keyboard**, from Chaigne & Askenfelt 1994: $m_h$ falls from 11 g to 2 g. $K$ rises from
  $1.5 \times 10^8$ to $2 \times 10^{11}$. $p$ rises from 2.2 to 3.0.
- **Settings.** `hardness` multiplies $K$ by $2^{4(h - 0.5)}$; `hammer_mass` multiplies $m_h$.
- **Speed.** The hammer arrives at 0.1 to 5 m/s, as $\text{velocity}^{\,\texttt{velocity\_curve}}$.
  `velocity_curve` is 1.1 by default, fitted with `tools/piano_velocity.py` on a recorded grand, eight velocity
  layers from 30 to 124: the attack's level stays within about 1.3 dB of the recording's, and so does how the timbre
  brightens. A curve of 1.5 to 1.8 left the soft notes 6 to 8 dB too quiet and too dull, so a quiet piece lost its
  nuances. A heavy hammer (`hammer_mass` 1.6) also brightened too much with the blow; a dark piano is better made
  with the soundboard's tone than with the hammer.

**Strike position.** The hammer meets mode $k$ in proportion to $\sin(k\pi x_h)$ (eq. 14). A point strike leaves the
modes with a node at $x_h$ silent, a comb that sounded like a plucked string. Our 8th partial was 17 to 20 dB below a
recorded grand's. The felt has a width, and it meets the unison strings at slightly different points. So the window
is now averaged in power over $x_h \pm \Delta$, with $\Delta = 0.04$ (`PIANO_SPREAD`):

$$w_k^2 = \tfrac12 - \tfrac12 \cos(2\pi k x_h)\,\operatorname{sinc}(2\pi k \Delta)$$

The sign of $\sin(k\pi x_h)$ is kept.

### 1.3 Unison strings, double decay, beating

A second bank of up to 32 modes stands for the strings moving out of phase. For a single string, it stands for its
second polarization instead. This bank is driven by the same hammer at a lower level, $0.03 + 0.12 \times$
`aftersound`. It is detuned by `unison` cents and loses no energy through the bridge.

The main bank, the strings moving in phase, loses an extra amount through the bridge:

$$\sigma_k^{\text{bridge}} = \texttt{aftersound} \times \left(\texttt{bridge} \cdot 2^{\min(0, (n-60)/12 \cdot \texttt{bass\_sustain})} + b_1\right)$$

The in-phase sound dies fast; this is the prompt sound. The out-of-phase sound then rings on, beating; this is the
aftersound (Weinreich 1977).

### 1.4 Phantom partials (longitudinal motion)

The string's tension grows with its squared transverse motion. The products of pairs of modes, three or four apart,
drive the first longitudinal modes (Sec. V, eqs. 20–28). These push on the bridge and add the metallic growl of a
bass struck hard. This part grows with the square of the blow.

- `phantom` sets its level, and `PIANO_PHANTOM_TRIM` (0.4) keeps it calibrated: a G1 struck ff at full coupling
  comes out near the note's own level.
- It is computed only while it can be heard, up to 30 dB below the note.

### 1.5 The soundboard (sound colour)

Every note's bridge force goes through one soundboard shared by the whole engine. Per channel, it is 48 resonances on
a logarithmic frequency scale (Bank 2010, Sec. VII-B), the second channel's half a step from the first's.

**Its curve is measured.** `tools/piano_board.py` divides each partial's level on a recorded grand by its level in
our bare bridge force, over 11 notes and 3 layers of two grands. What the recordings ask for is a smooth curve: little
below 80 Hz (a bass note is heard by its partials), the lows about 10 dB over the mids (+6 dB under 150 Hz, −4 dB
above 600 Hz), falling above 6 kHz. The resonances' peaks follow that curve.

**Their signs alternate.** Between two neighbours of opposite signs the tails add, and the bank follows its curve
within about 2 dB. With random signs it made lumps of ±10 dB a third of an octave wide: from one key to the next a
whole group of partials came out louder or fainter (A4's partials 3 to 5 were 23 dB too loud against its first two,
measured on both recordings), and the board's low resonances answered each blow of the treble with a knock 15 dB too
loud. Against the first recorded grand, the balance of the groups of partials 3–5, 6–10 and 11–20 against 1–2 was
off by 12, 10 and 12 dB rms; it is now off by 5, 7 and 6.5 dB (two real grands differ by about 4).

- `soundboard` sets how much of the sound goes through it.
- `board_size` moves its resonances, `board_damping` sets their damping, and `board_tone` tilts them in dB per
  octave around 1 kHz, on top of the measured curve.

### 1.6 What makes each key and each blow its own

Measured on recorded grands with `tools/piano_irregularity.py`, the decay rates of our partials were twice too
regular: after the smooth trend is taken away, their spread was 0.21, against 0.42 to 0.48 on the recordings (a
logarithmic measure). Three settings fix this. Their defaults are fitted on the recordings; 0 brings back the smooth
model.

- **`board_grain`, the bridge's conductance (1 by default).** A partial loses its energy into the soundboard in
  proportion to the conductance $\operatorname{Re} Y(f)$ at its frequency and its key's place $x$ on the bridge.
  The board seen from the bridge is a synthetic orthotropic plate of 224 modes, drawn once and always the same,
  following the statistics of Ege, Boutillon & Rébillat 2013:
  - the modes are about 20 Hz apart up to 1 kHz, then $0.022 f$ apart because of the ribs;
  - the loss factor is $\eta = 2\,\%$;
  - each mode's shape along the bridge is a sine whose wavenumber grows as $\sqrt f$ (bending waves).

  The conductance is

  $$G(f, x) = \sum_m \phi_m(x)^2 \frac{\eta f_m f^2}{f_m\left[(f_m^2 - f^2)^2 + (\eta f_m f)^2\right]}$$

  Its smooth trend is taken away (a mean per octave). The fine structure that remains,
  $q_k = 2^{\,\texttt{board\_grain} \cdot \operatorname{clamp}(\log_2 G - \text{trend}, \pm 2)}$, scales the
  bridge's share of the loss: $\sigma_k = b_2 f_k^2 + (b_1 + \sigma^{\text{bridge}}) q_k$.

  The mean of $q$ over the first 16 partials is brought back to 1, so the note still decays as set. Everything is
  computed when the note starts, never per sample. The spread rises from 0.21 to 0.38.
- **`board_grain` also sets how loud each partial comes out.** A real board has hundreds of modes; at each
  partial's frequency they add or cancel, and 48 resonances cannot say so. The same synthetic plate gives the
  transfer from the key's place on the bridge to a listener,

  $$H(f, x) = \sum_m \frac{\phi_m(x)\,\psi_m}{f_m^2 - f^2 + i \eta f_m f}, \qquad \psi_m = \pm 1,$$

  and each partial is scaled by $|H|$ over its trend when the note is built: the mode's state is scaled by $c$
  ($g\,c$, $h / c$, so the hammer meets the same string), at no cost per sample. The spread is that of a dense
  response (5.6 dB) above 900 Hz and half of it below 300 Hz, where the board's modes no longer overlap: two
  recorded grands' partials differ by 6.5 dB above 600 Hz and by 3.5 dB below. The levels' spread around their trend
  (`tools/piano_irregularity.py`) is 4.8 to 5.3 dB, against 5.0 and 6.1 on the recordings (3.9 without it).
- **`unison_scatter`, the strings' tuning per partial (0.6 by default).** The mistuning between the strings changes
  from partial to partial, by a factor of $1 \pm 0.6$. It is fixed per key, like a real tuning. The beats come
  irregular instead of sounding like two detuned oscillators with a chorus.
- **`variation`, a pianist's blows (0.5 by default).** Each blow moves the strike point by up to ±4 % and the felt's
  stiffness by up to ±8 %, at the default. A repeated note is never a copy. A deterministic random generator keeps
  the renders identical from run to run.

### 1.7 The instrument: seed and deviation

- **`seed` (1 to 9999).** The instrument's serial number: the same model made again. A different seed draws another
  soundboard (its colour and its conductance at the bridge), other keys (`key_scatter`) and another tuning of the
  unison strings. The same seed always gives the same instrument, and seed 1 is the instrument as before. In the
  web interface, both are in the Character module, and a die next to the seed draws a new one.
- **`deviation` (0 to 1).** How far the instrument departs from the physical model, drawn from its seed by
  `dsp_deviate(seed, what)` (`dsp/core/dsp.h`, shared by every physical engine). At 0 it is the calibrated model;
  around 0.3 it is plausible but unknown; at 1 no such instrument exists. On the acoustic model it moves:
  - the stiffness law, $B k^2 \to B k^{2 + e}$ with $e$ up to $\pm 0.8$;
  - the loss law, $b_2 f^2 \to b_2 f^2 (f / 1\text{ kHz})^{e'}$ with $e'$ up to $\pm 0.8$;
  - every partial of every key, up to 40 cents off (the fundamental stays in tune);
  - the strike point, up to half an octave either way;
  - the felt's exponent $p$, up to $\pm 0.6$;
  - the soundboard's size (up to $\pm 0.6$ octave) and its tilt (up to $\pm 3$ dB per octave).

  On the tines model it moves the bell's three modes (up to half an octave each, so more or less inharmonic), the
  tone bar's tuning (up to $\pm 3$ cents) and the pickup's field, bent to one side ($u \to u + a\,x^2$).

A new seed or deviation rebuilds the soundboard and the bridge at most every 8 blocks. The notes that follow are
built on the new instrument.

### 1.8 Sympathetic strings (the pedal's halo)

The strings no hammer struck still sit on the bridge. When their dampers are off, they answer the partials of the
struck notes that fall on theirs and keep ringing after them (Bank et al. 2010, Sec. VI; Zambon, Lehtonen & Bank,
DAFx 2008). Their dampers are off under the sustain pedal, and always on the top keys, which have none.

The model is a bank of 178 resonators:
- each key's fundamental, the 2nd partials up to B4 and the 3rd up to B3;
- tuned with the strings' own stretch, and ringing as long as a free string;
- driven by the voices' bridge force: the force is low-passed and taken every 4th sample, so the bank runs at a
  quarter of the sample rate (12 kHz), and its output is interpolated back.

A resonator's input gain is $1 - r$ of its free radius, so its answer at resonance does not depend on how long it
rings. A key that sounds by itself is damped in the bank, so it does not double its own voice. A damped resonator
that has fallen silent is skipped.

- **`sympathy`** sets the level (0.5 by default, 1 on `piano_mellow`). A C3 held 0.5 s under the pedal leaves its
  free strings ringing about 31 dB below the held note, 1 to 2 s later. Without the pedal, they are about
  117 dB below.
- **Cost:** a few % of the piano's own; a 75 s pedalled piece renders in 0.74 s instead of 0.72 s on the Mac.

### 1.9 Dampers and pedal

When a key is released, every mode dies within `damper` ($T_{60}$) at most. From F6 up (note 89), the strings have
no dampers. The sustain pedal holds the dampers off.

### 1.10 Cost

- **Memory:** 72 KB of state for the engine, including 4.3 KB per voice for 16 voices.
- **CPU:** 16 held notes cost about 13 ns per voice and sample on the Mac, about 1 % of a core. Notes restruck
  every 0.25 s cost about 44 ns (`docs/bench.md`).
- Modes that have died away, the high ones first, are no longer computed. The irregularities cost nothing per
  sample.
- **`optimized`** (off by default) leaves out what cannot be heard:
  - a partial is dropped once it is 70 dB under the energy the blow left in the note (instead of −120 dB absolute);
    the highest go first, and a note ends once all its partials are gone;
  - the phantom partials stop once the note is 20 dB down (they are then 40 dB down, since they follow the square of
    the motion), instead of 30 dB.

  On the bench's 16 held notes it costs 11.2 instead of 17.1 ns per voice and sample (−35 %); on the opening of
  Clair de lune, the strings cost a third less. Without the sympathetic strings the output is the same within
  0.06 dB per third-octave band. With them, a key whose note has died is freed sooner, so its own string joins the
  halo earlier, and a key struck again starts from a string at rest: different in detail, as plausible as before.
  Two other reductions were tried and dropped: half the second bank (the beats of partials 17 to 32) and 20 instead
  of 40 modes driving the longitudinal motion. Each saved about 3 % and changed the waveform more (−35 and −49 dB).

## 2. The tines model

The tines model has no strings and no soundboard. A neoprene-tipped hammer strikes a tine, which the code models as:

- **a cantilever clamped at one end**, coupled to a heavier tone bar;
- **its first mode as two close normal modes:** the tine and its tone bar, `beat` cents apart, the partner ringing
  twice as long as loud as `tonebar` sets (a slow beat and a double decay);
- **three higher modes at 7.11, 20.25 and 39.8 times the fundamental:** a tuning spring raises them above a uniform
  beam's (Gabrielli et al. 2020). They die within tens of milliseconds and make the bell of the attack (`bell`,
  `bell_decay`).

**The hammer** follows a Hunt–Crossley law, $F = K d^{\,p}(1 + \mu \dot d)$, with $p = 2.8$, $\mu = 0.6$ s/m and
$K$ stiffer in the treble (Sonderbo 2024). It strikes the bass tines near their middle and the treble tines nearer
their base, from $0.4 L$ to $0.2 L$.

**The pickup** turns the tine's tip position $q$ into a voltage. The magnet's flux across the tine's path is a
Gaussian, and the coil gives its derivative:

$$\phi(u) = e^{-u^2},\quad u = \frac{q}{w}\,\texttt{bark} + \texttt{voicing},\qquad v[n] \propto \phi(u[n]) - \phi(u[n-1])$$

The field's width is $w = 12$ mm. The nonlinearity is smooth, so there is no aliasing without oversampling: the 12th
harmonic of a hard, offset C6 is 139 dB down. A centred tine sounds hollow, made of octaves; an offset one sounds
round; a hard blow barks. A gentle low-pass, `tone`, stands for the coil and the amplifier.

**Keys voiced one by one (`key_scatter`, 1 by default).** On a recorded instrument (jRhodes3d), the timbre, measured
as h2 against h1, varies by about 6.5 dB from key to key. Each pickup was set by hand. Our keys varied by 0.6 dB.
`key_scatter` spreads around the settings, fixed per key:

- the pickup's place: ±0.22 field widths;
- the tine's distance (`bark`): ±0.35 octave;
- the decay: ±0.4 octave;
- the tone bar's tuning: ±50 %.

At 1, the measured spread is about 6 dB for h2 against h1, 4 dB for h3 against h1, and 0.4 for the decays, all
close to the recording. `variation` moves the strike point and the tip's stiffness at each blow, as on the
acoustic model.

**An FM alternative.** `fm6_tines` (engine `fm6`) is the same instrument in six-operator FM, its settings found by
`tools/fm6_fit.py` against the recorded tine piano (harmonics 1-8 and the attack, 7 notes, 4 layers): 8.6 dB rms
from the recording, against 11.0 for this physical model (too little 2nd to 4th harmonic, its attack too dull) and
1.0 for the measured model (which plays the recording's own modes). The fit still gives too much 2nd and 4th
harmonic (+5 to +6 dB) and too little 7th and 8th (−10 dB).

## 3. The measured model

The measured model plays a recorded tine piano: jRhodes3d, by Jeff Learman, CC-BY 4.0, 15 notes × 5 velocity
layers. The recordings stay local; only the modes derived from them are in the repository
(`dsp/osc/tines_data.c`, 57.6 KB). `tools/tines_measure.py` builds that table:

1. Each band around $k f_0$ is shifted down to 0 Hz and decimated.
2. ESPRIT, run on a Hankel matrix, gives the modes' poles: frequency and decay.
3. A least-squares fit on a Vandermonde matrix gives their amplitudes and phases, extrapolated back to the note's
   start.
4. Modes faster than 150/s are attack bursts and are dropped. Poles outside the unit circle are pulled just inside.

The result has 48 modes per note and layer. They explain 29 dB of the recording on average, and 34 to 39 dB in the
middle of the keyboard.

To play a note, the engine takes the nearest sampled note, transposes it, and crossfades the two neighbouring
velocity layers. `bark`, `bell` and `decay` stay active on top.

## 4. The reed model

`model` = `reed` is a reed electric piano. It shares the tines model's mechanics and differs where the instrument
does (`cantilever_t` in `piano.c` holds what differs):

- **the reed:** a flat steel cantilever tuned by the solder on its tip, its higher modes at 6.6, 19 and 37.5 times the
  fundamental (the solder raises them a little less than a tine's tuning spring), and **no tone bar** (no beat, one
  decay);
- **the hammer:** felt instead of neoprene, softer and lossier (Hunt-Crossley K 4e9 at C4, exponent 2.5, losses
  1.2 s/m), striking nearer the reed's middle (0.35 L in the bass, 0.25 L in the treble);
- **the pickup:** electrostatic. The reed swings in a slot of a plate held at 170 V; the current is the voltage times
  the capacitance's rate of change, i = V dC/dt (Pfeifle, DAFx 2017, eqs. 10-11), and the capacitance falls as the
  reed leaves the plate's plane, inversely as the distance: C(u) = 1 / (1 + u²), u the reed's place in widths of the
  slot (`voicing` its rest offset, `bark` how far it swings). Its tails are heavier than the magnet's Gaussian: played
  hard, the reed barks and goes nasal (at A3, the 2nd and 3rd harmonics from −29 and −35 dB pp to −7 dB ff), and
  its harmonics reach far up. What folds back is heard at −80 dB under the fundamental at worst (C6 ff, full bark,
  tone open), so it runs at the base rate;
- **the pickup's high-pass:** the plate's bias resistor against the pickup's capacitance, a one-pole high-pass at
  500 Hz after the voices: the bass's fundamental is thin under its harmonics, as recorded (an A1 played hard has its
  2nd to 5th harmonics 15 to 20 dB above it);
- **the swing along the keys:** the long bass reeds swing far across the slot, the short treble ones far less
  (`bark` × 2^-(0.15 × octaves above C4) below C4, × 2^-(1.0 × octaves) above);
- **the decay:** 1.15 × `decay` at C4, and as steep along the keys as a piano's.

`piano_reed` plays it through the small amplifier's narrow band (a high-pass near 110 Hz, a bump near 1.1 kHz, the
highs rolled off), a little preamp grit and its tremolo near 5.5 Hz.

**Calibrated** (`tools/reed_measure.py`) on the 42 notes of a recorded Wurlitzer EP200 (Greg Sullivan's E-Pianos,
CC-BY 3.0, kept local; 4 layers, A1 to A♭6): the pickup's high-pass, the slot's width, the swing's tilt along the
keys and the decay. The patch against the recording, in dB of each harmonic against the fundamental:

| Register | Blow | h2 | h3 | h4 | h5 | Decay, patch / recording |
|---|---|---|---|---|---|---|
| bass (below C3) | soft | +3.1 | −0.5 | +3.1 | −12.9 | 1.21 |
| bass | hard | +6.0 | +4.5 | +7.4 | +5.4 | – |
| middle | soft | +2.7 | −5.7 | −17.8 | −30.8 | 0.90 |
| middle | hard | +5.3 | −2.5 | −12.0 | −12.1 | 1.55 |
| treble (C5 up) | soft | −0.3 | +3.5 | −7.8 | −14.4 | 1.23 |
| treble | hard | −2.7 | −2.5 | −29.6 | −26.3 | 1.03 |

Before, the bass was 10 to 30 dB too pure, the treble too barky, the middle and treble died 2 to 3 times too fast.
Still short: the middle's 4th and 5th harmonics (probably the recorded amplifier's own saturation, which the patch's
drive stands in for), and the reed's higher modes, the hammer and the felt, left from the literature. A sharper
capacitance curve, 1 / (1 + u²)², was tried and fits worse.

### Each instrument's decay along the keys

`decay_track` sets how much longer low notes ring than high ones; each model applies its own law to it:

| Model | Slope against `decay_track` | Why |
|---|---|---|
| acoustic | × 1 | a piano's strings: the bass rings far longer |
| tines | × 0.5 | a recorded stage tine piano dies about as fast everywhere (2-5 dB/s from A2 to B4) |
| reed | × 1 | short treble reeds die soon (as recorded) |

At the default 0.9, C3 rings 3.3 times as long as C5 on the piano, 1.8 times on the tines, 3.9 times on the reed
(measured on soft notes, where the pickups are nearly linear).

## 5. Calibration tools (recordings kept local, in `references/`)

| tool | what it compares |
|---|---|
| `tools/piano_partials.py` | the decay of partials 1, 2, 4, 8, early (0.1–0.6 s) and late (1.5–4 s), in dB/s |
| `tools/piano_velocity.py` | the attack's level and brightness against the velocity, eight layers |
| `tools/piano_board.py` | the board's transfer the recordings ask for, in third octaves, and the balance of groups of partials |
| `tools/piano_irregularity.py` | the partials' fine structure after the trend: level spread, decay spread, beat depth |
| `tools/tines_measure.py` | the ESPRIT analysis of a tine piano, its resynthesis error, the C table |
| `tools/reed_measure.py` | a reed piano's harmonics 2-5 and decay per note and layer, the patch's error by register |

The recordings used are local only and never committed:

- Salamander Grand Piano, Alexander Holm, CC-BY 3.0;
- Headroom Piano, Bengt Nilsson, CC-BY 4.0;
- jRhodes3d, Jeff Learman, CC-BY 4.0 (https://github.com/sfzinstruments/jlearman.jRhodes3d).
- Wurlitzer EP200 from Greg Sullivan's E-Pianos, CC-BY 3.0 (https://github.com/sfzinstruments/GregSullivan.E-Pianos):
  the reed model's calibration.

No code, data or values come from other piano engines; only published papers.

## 6. History of the main changes

- **Calibrating the middle register.** It sounded plucked: its high partials died too fast. The five acoustic
  patches were calibrated on Salamander (damping × 0.15, decay × 2).
- **A second grand, `piano_studio`.** Calibrated on Headroom.
- **The strike spread over a width.** It fills the comb notches left by a point strike, so the grands no longer
  sound plucked.
- **`board_grain`, `unison_scatter`, `variation`.** Each key and each blow of the acoustic piano become their own.
- **The velocity response and the sympathetic strings.** Velocity fitted on eight layers of a recorded grand; the
  pedal carried by the clips, and the free strings' halo.
- **`seed` and `deviation`.** Instruments of the same model, each its own, and departures from the model, drawn
  from the seed.
- **`key_scatter` and blow variation on the tines.** Each key of the tine piano is voiced its own way.
- **The measured model.** ESPRIT on jRhodes3d.
- **Stretched tuning (`stretch`),** the hammer's end of contact counted in time (it was 48 samples at any rate), the
  sympathetic strings interpolated by a cubic.
- **The soundboard measured.** Its curve taken from two recorded grands, its resonances' signs alternate (no more
  lumps from key to key, no more knock on the treble), each partial's level from the board's fine structure, the
  bass strings' stiffness level from C3 to A1. The acoustic patches' tone and volume set again.

## 7. What is still missing

Ranked by expected gain against cost on the STM32:

1. **Energy between the partials:** dense body resonances struck by the action and the keybed, and the cavity
   filling in at the attack (about 5 ms).
2. **Bridge coupling as a matrix** between the strings and both polarizations (Weinreich 1977). Today the two banks
   are independent, and our beats are about 1 dB weaker than the recordings'.
3. **The noises of release, pedal and hammer impact** (the sympathetic strings are done, section 1.8).
4. **A felt with a stiff core,** fitted on several dynamics.

## References

- B. Bank, S. Zambon, F. Fontana, "A modal-based real-time piano synthesizer", IEEE TASLP 18(4), 2010.
- B. Bank, J. Chabassier, "Model-based digital pianos: from physics to sound synthesis", IEEE SPM 36(1), 2019.
- A. Chaigne, A. Askenfelt, "Numerical simulations of piano strings", JASA 95, 1994.
- G. Weinreich, "Coupled piano strings", JASA 62, 1977.
- H. Fletcher, JASA 36, 1964; H. A. Conklin, JASA 100, 1996 (the strings' stiffness).
- K. Ege, X. Boutillon, M. Rébillat, "Vibroacoustics of the piano soundboard: (non)linearity and modal properties
  in the low- and mid-frequency ranges", J. Sound Vib. 332, 2013.
- A. Falaize, T. Hélie, "Passive simulation of the nonlinear port-Hamiltonian modeling of a Rhodes piano",
  J. Sound Vib. 390, 2017.
- M. Münster, F. Pfeifle et al., "Nonlinearities and self-organization in the sound production of the Rhodes
  piano", JASA 136, 2014.
- R. Roy, T. Kailath, "ESPRIT: estimation of signal parameters via rotational invariance techniques", IEEE TASSP
  37(7), 1989.
