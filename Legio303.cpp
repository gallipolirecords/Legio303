#include "daisy_legio.h"
#include "daisysp.h"
#include <cmath>

using namespace daisy;
using namespace daisysp;

DaisyLegio hw;

static float sample_rate = 48000.0f;
static float phase = 0.0f;
static float current_freq = 130.81f;
static float target_freq = 130.81f;
static float tune_semitones = 0.0f;
static bool is_square = false;
static bool enc_turned_while_pressed = false;

static float env_val = 0.0f;
static float amp_env = 0.0f;
static float accent_env = 0.0f;
static bool gate_high = false;
static bool prev_gate = false;
static bool slide_active = false;

static float z1 = 0.0f, z2 = 0.0f, z3 = 0.0f, z4 = 0.0f;

// Shared LED state updated safely from main() loop rather than inside AudioCallback
static volatile float led_l_r = 0.2f, led_l_g = 0.4f, led_l_b = 1.0f;
static volatile float led_r_r = 0.0f, led_r_g = 0.0f, led_r_b = 0.1f;

static inline float PolyBlep(float t, float dt) {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    } else if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

static inline float FastTanh(float x) {
    x = fclamp(x, -4.5f, 4.5f);
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

static inline float FlushDenormal(float x) {
    if (!std::isfinite(x) || fabsf(x) < 1e-12f) {
        return 0.0f;
    }
    return x;
}

void AudioCallback(AudioHandle::InputBuffer in,
                   AudioHandle::OutputBuffer out,
                   size_t size) {
    hw.ProcessAllControls();

    // 1. Encoder: Turn = Fine tune (0.1 st), Press+Hold+Turn = Coarse tune (1.0 st)
    int inc = hw.encoder.Increment();
    if (inc != 0) {
        if (hw.encoder.Pressed()) {
            tune_semitones += inc * 1.0f;
            enc_turned_while_pressed = true;
        } else {
            tune_semitones += inc * 0.1f;
        }
        tune_semitones = fclamp(tune_semitones, -36.0f, 36.0f);
    }

    if (hw.encoder.RisingEdge()) {
        enc_turned_while_pressed = false;
    }
    if (hw.encoder.FallingEdge() && !enc_turned_while_pressed) {
        is_square = !is_square;
    }

    // 2. Knobs + CV (Top = Cutoff, Bottom = Env Mod)
    float cutoff_ctrl = fclamp(hw.GetKnobValue(DaisyLegio::CONTROL_KNOB_TOP), 0.0f, 1.0f);
    float envmod_ctrl = fclamp(hw.GetKnobValue(DaisyLegio::CONTROL_KNOB_BOTTOM), 0.0f, 1.0f);

    // 3. Left Switch: Note + Filter Decay (Physical UP = Very Short, CENTER = Short, DOWN = Medium)
    int sw_decay = hw.sw[DaisyLegio::SW_LEFT].Read();
    float filt_decay_sec = 0.16f; // Physical CENTER: Short snappy acid pluck
    float amp_decay_sec  = 0.22f;
    if (sw_decay == Switch3::POS_DOWN) {
        // Physical UP: Very Short percussive blip
        filt_decay_sec = 0.055f;
        amp_decay_sec  = 0.080f;
    } else if (sw_decay == Switch3::POS_UP) {
        // Physical DOWN: Medium punchy decay (no runaway multi-second tail)
        filt_decay_sec = 0.42f;
        amp_decay_sec  = 0.55f;
    }

    // 4. Right Switch: Resonance & Drive (Physical UP = Mild, CENTER = Acid, DOWN = Screaming)
    int sw_res = hw.sw[DaisyLegio::SW_RIGHT].Read();
    float res_amount = 2.85f;
    float drive = 1.35f;
    if (sw_res == Switch3::POS_DOWN) {
        // Physical UP: Mild warm bass
        res_amount = 1.35f;
        drive = 1.10f;
    } else if (sw_res == Switch3::POS_UP) {
        // Physical DOWN: High acid squelch (kept safely below digital harshness)
        res_amount = 3.45f;
        drive = 2.05f;
    }

    // 5. Pitch CV (1V/Oct on Pitch jack)
    float pitch_cv = hw.GetKnobValue(DaisyLegio::CONTROL_PITCH);
    float midi_note = 36.0f + (pitch_cv * 60.0f) + tune_semitones;
    target_freq = fclamp(mtof(midi_note), 16.0f, 4200.0f);

    // 6. Gate & Accent detection
    gate_high = hw.Gate();
    bool accent_in = (in[0][0] > 0.35f);

    if (gate_high && !prev_gate) {
        if (!slide_active) {
            env_val = 1.0f;
            if (accent_in) {
                accent_env = 1.0f;
            }
        }
        amp_env = 1.0f;
    }
    slide_active = gate_high && (fabsf(target_freq - current_freq) > 1.5f);
    prev_gate = gate_high;

    // Update LED color values for main() loop
    led_l_r = is_square ? 0.0f : 0.2f;
    led_l_g = is_square ? 0.8f : 0.4f;
    led_l_b = is_square ? 0.2f : 1.0f;
    led_r_r = env_val * 0.9f;
    led_r_g = accent_env * 0.5f;
    led_r_b = 0.1f;

    // Per-sample DSP coefficients
    float decay_coeff = expf(-1.0f / (filt_decay_sec * sample_rate));
    float acc_decay   = expf(-1.0f / (0.16f * sample_rate));
    float amp_decay   = expf(-1.0f / (amp_decay_sec * sample_rate));
    float amp_rel     = gate_high ? amp_decay : expf(-1.0f / (0.020f * sample_rate));
    float slide_coeff = slide_active ? expf(-1.0f / (0.060f * sample_rate)) : 0.5f;

    // Gentle high-cutoff resonance rolloff so cranking cutoff past 12 o'clock never screeches
    float high_cut_damp = 1.0f - (0.28f * cutoff_ctrl * cutoff_ctrl);

    for (size_t i = 0; i < size; i++) {
        current_freq += (target_freq - current_freq) * (1.0f - slide_coeff);

        float dt = fclamp(current_freq / sample_rate, 0.0001f, 0.25f);
        phase += dt;
        if (phase >= 1.0f) phase -= 1.0f;

        float saw = (2.0f * phase - 1.0f) - PolyBlep(phase, dt);
        float osc = saw;
        if (is_square) {
            osc = FastTanh((saw + 0.18f) * 3.0f);
        }

        float eff_decay = accent_env > 0.1f ? (decay_coeff * 0.9994f) : decay_coeff;
        env_val    = FlushDenormal(env_val * eff_decay);
        accent_env = FlushDenormal(accent_env * acc_decay);
        amp_env    = FlushDenormal(amp_env * amp_rel);

        // Dialed-back cutoff sweep (35 Hz to 3.8 kHz base, 7.2 kHz ceiling) for smooth top end
        float base_hz     = 35.0f * powf(108.0f, cutoff_ctrl);
        float mod_octaves = (envmod_ctrl * 3.5f * env_val) + (accent_env * 1.6f);
        float cutoff_hz   = fclamp(base_hz * powf(2.0f, mod_octaves), 25.0f, 7200.0f);

        float g = tanf(3.14159265f * cutoff_hz / sample_rate);
        float G = g / (1.0f + g);
        float k = (res_amount + (accent_env * 0.25f)) * high_cut_damp;

        float S = (G * G * G * z1 + G * G * z2 + G * z3 + z4) / (1.0f + k * G * G * G * G);
        S = FastTanh(S);
        float u = FastTanh((osc - k * S) * drive);

        float v1 = (u - z1) * G; float lp1 = v1 + z1; z1 = FlushDenormal(lp1 + v1);
        float v2 = (lp1 - z2) * G; float lp2 = v2 + z2; z2 = FlushDenormal(lp2 + v2);
        float v3 = (lp2 - z3) * G; float lp3 = v3 + z3; z3 = FlushDenormal(lp3 + v3);
        float v4 = (lp3 - z4) * G; float lp4 = v4 + z4; z4 = FlushDenormal(lp4 + v4);

        float gain = amp_env * (1.0f + 0.45f * accent_env);
        float sig = FastTanh(lp4 * gain * 1.35f) * 0.78f;

        out[0][i] = sig;
        out[1][i] = sig;
    }
}

int main(void) {
    hw.Init();
    sample_rate = hw.AudioSampleRate();
    hw.StartAdc();
    hw.StartAudio(AudioCallback);

    while (1) {
        hw.SetLed(DaisyLegio::LED_LEFT, led_l_r, led_l_g, led_l_b);
        hw.SetLed(DaisyLegio::LED_RIGHT, led_r_r, led_r_g, led_r_b);
        hw.UpdateLeds();
        System::Delay(16); // ~60 Hz LED refresh outside audio interrupt
    }
}
