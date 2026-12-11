# Legio Acid Bass (Legio 303) — Complete Manual

**Legio Acid Bass** turns any Noise Engineering Legio module into a **classic TB-303-inspired monophonic acid bassline synthesizer**, featuring anti-aliased sawtooth and asymmetric square oscillators, a resonant 4-pole zero-delay diode-style ladder filter, automatic pitch slide, accent dynamics, and three snappy decay presets.

> **How to Install:** Put your Noise Engineering Legio module into DFU bootloader mode and flash the `.bin` file via the [Noise Engineering Firmware Swap](https://noiseengineering.us) portal (select **Platform: Legio** → **Firmware: Custom Firmware**).

---

## 1. Controls *(Top to Bottom — Works With Any Legio Faceplate)*

### **Encoder *(Top Center — Tuning & Waveform Selector)***
* **In Plain Terms:**
  * **Turn:** Fine-tunes the oscillator pitch in subtle **0.1-semitone** steps (`±3 octaves` total range) so you can lock into tune with other oscillators.
  * **Press, Hold & Turn:** Coarse-tunes the pitch in **1-semitone (half-step)** increments for quick key changes or octave shifts.
  * **Quick Click:** Switches between the **bright Sawtooth wave** (**Left LED Blue**) and the **hollow, woody 303 Square wave** (**Left LED Green**).
* *Nerdy Details:* `hw.encoder.Increment()` adjusts `tune_semitones` (`[-36.0, +36.0]`) by `0.1f` normally or `1.0f` when `hw.encoder.Pressed()` is true. Releasing without rotation toggles `is_square`, switching between a PolyBLEP sawtooth `(2 * phase - 1) - PolyBlep(phase, dt)` and a 54% asymmetric PolyBLEP square wave (`54%` duty cycle).

### **Top Knob — Filter Cutoff**
* **In Plain Terms:** Sweeps the low-pass filter from deep, subby bass rumbles (full counter-clockwise) up to bright, squelchy acid highs (full clockwise)—tuned with a smooth top ceiling so cranking it past 12 o'clock stays warm and musical without digital harshness.
* *Nerdy Details:* Exponentially maps `CONTROL_KNOB_TOP` (`0.0–1.0`) across `base_hz = 35.0 * 108.0^cutoff_ctrl` (`35 Hz` to `3,780 Hz`), summed with envelope and accent modulation up to a `7,200 Hz` ceiling, with quadratic high-cutoff resonance damping (`1.0 - 0.28 * cutoff_ctrl²`).

### **Bottom Knob — Envelope Modulation Depth**
* **In Plain Terms:** Controls how strongly each incoming note plucks the filter cutoff upward—from static, steady-tone basslines (full counter-clockwise) to deep, rubbery "wow" acid sweeps (full clockwise).
* *Nerdy Details:* Scales the decaying filter envelope `env_val` across `0.0` to `3.5` octaves (`envmod_ctrl * 3.5f * env_val`) added exponentially to `base_hz` prior to `tanf()` pre-warping in the 4-pole ZDF ladder filter.

---

## 2. Toggle Switches *(Left & Right)*

### **Left Switch — Envelope & Note Decay**
* **In Plain Terms:** Sets how fast each note and filter sweep snaps shut:
  * **Up (Top):** **Medium Decay (`240 ms`)**—fuller, rubbery bass notes that still close cleanly without hanging.
  * **Center (Middle):** **Short Decay (`110 ms`)**—classic punchy, snappy 303 acid plucks.
  * **Down (Bottom):** **Very Short Decay (`45 ms`)**—tight, percussive acid blips and minimal-techno clicks.
* *Nerdy Details:* Reads `SW_LEFT` (inverted hardware wiring: `POS_DOWN` = physical Up `240 ms` filter / `290 ms` amp, `POS_CENTER` = `110 ms` filter / `140 ms` amp, `POS_UP` = physical Down `45 ms` filter / `60 ms` amp) with a squared VCA curve (`amp_env²`) and `15 ms` gate-off release.

### **Right Switch — Resonance & Overdrive**
* **In Plain Terms:** Sets the squelch and grit of the filter:
  * **Up (Top):** **High Squelch**—aggressive resonance and warm transistor-style drive.
  * **Center (Middle):** **Acid**—classic resonant 303 squelch with gentle saturation.
  * **Down (Bottom):** **Mild**—warm, rounded analog sub-bass.
* *Nerdy Details:* Reads `SW_RIGHT` (inverted hardware wiring: `POS_DOWN` = physical Up `k = 3.45, drive = 2.05`; `POS_CENTER` = `k = 2.85, drive = 1.35`; `POS_UP` = physical Down `k = 1.35, drive = 1.10`), stabilized with `FastTanh()` saturation in both the feedback summation `S` and input stage `u`, plus denormal/NaN flushing on all four integrator states (`z1..z4`).

---

## 3. LEDs & Patch Jacks

### **Front-Panel LEDs**
* **Left LED:** Shows active waveform (**Blue** = Sawtooth, **Green** = Square).
* **Right LED:** Pulses **Red/Orange** in real time with the filter envelope and accent brightness.

### **Bottom Jack Field**
* **Pitch *(Top-Left Jack)*:** `1V/octave` pitch CV input (`0V` to `+5V` / 5-octave tracking, `C2` base note `36` + encoder transpose).
* **Gate *(Top-Right Jack)*:** Trigger/Gate input (`> 0.35V` rising edge triggers envelopes; overlapping gates with pitch changes > `1.5 Hz` automatically engage a `60 ms` TB-303 pitch slide without retriggering the filter envelope).
* **In L *(Bottom-Left Jack — Accent CV/Gate Input)*:** Sending a gate or CV pulse above `~1.75V` (`> 0.35` normalized) simultaneously with a note trigger activates **303 Accent**—boosting volume, sharpening filter resonance, and adding an extra `+1.6 octaves` of filter sweep.
* **Out L / Out R *(Bottom-Right Jacks)*:** Dual-mono acid bassline audio outputs.
