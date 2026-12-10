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
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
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

    // 2. Knobs + CV (Middle = Cutoff, Bottom = Env Mod)
    float cutoff_ctrl = fclamp(hw.GetKnobValue(DaisyLegio::CONTROL_KNOB_TOP), 0.0f, 1.0f);
    float envmod_ctrl = fclamp(hw.GetKnobValue(DaisyLegio::CONTROL_KNOB_BOTTOM), 0.0f, 1.0f);

    // 3. Left Switch: Note + Filter Decay (Physical UP = Short, CENTER = Mid, DOWN = Long)
    int sw_decay = hw.sw[DaisyLegio::SW_LEFT].Read();
    float filt_decay_sec = 0.40f;
    float amp_decay_sec  = 0.55f;
    if (sw_decay == Switch3::POS_DOWN) {
        // Physical UP: Short punchy plucks
        filt_decay_sec = 0.12f;
        amp_decay_sec  = 0.16f;
    } else if (sw_decay == Switch3::POS_UP) {
        // Physical DOWN: Long sustained acid sweeps
        filt_decay_sec = 1.40f;
        amp_decay_sec  = 2.20f;
    }

    // 4. Right Switch: Resonance & Drive (Physical UP = Mild, CENTER = Acid, DOWN = Screaming)
    int sw_res = hw.sw[DaisyLegio::SW_RIGHT].Read();
    float res_amount = 3.25f;
    float drive = 1.45f;
    if (sw_res == Switch3::POS_DOWN) {
        // Physical UP: Mild warm bass
        res_amount = 1.50f;
        drive = 1.15f;
    } else if (sw_res == Switch3::POS_UP) {
        // Physical DOWN: Screaming resonance + overdrive
        res_amount = 3.88f;
        drive = 2.60f;
    }

    // 5. Pitch CV (1V/Oct on Pitch jack)
    float pitch_cv = hw.GetKnobValue(DaisyLegio::CONTROL_PITCH);
    float midi_note = 36.0f + (pitch_cv * 60.0f) + tune_semitones;
    target_freq = mtof(midi_note);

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

    // LED Feedback
    hw.SetLed(DaisyLegio::LED_LEFT,  is_square ? 0.0f : 0.2f, is_square ? 0.8f : 0.4f, is_square ? 0.2f : 1.0f);
    hw.SetLed(DaisyLegio::LED_RIGHT, env_val * 0.9f, accent_env * 0.5f, 0.1f);
    hw.UpdateLeds();

    // Per-sample DSP coefficients
    float decay_coeff = expf(-1.0f / (filt_decay_sec * sample_rate));
    float acc_decay   = expf(-1.0f / (0.20f * sample_rate));
    float amp_decay   = expf(-1.0f / (amp_decay_sec * sample_rate));
    float amp_rel     = gate_high ? amp_decay : expf(-1.0f / (0.025f * sample_rate));
    float slide_coeff = slide_active ? expf(-1.0f / (0.060f * sample_rate)) : 0.5f;

    for (size_t i = 0; i < size; i++) {
        current_freq += (target_freq - current_freq) * (1.0f - slide_coeff);

        float dt = current_freq / sample_rate;
        phase += dt;
        if (phase >= 1.0f) phase -= 1.0f;

        float saw = (2.0f * phase - 1.0f) - PolyBlep(phase, dt);
        float osc = saw;
        if (is_square) {
            osc = FastTanh((saw + 0.18f) * 3.5f);
        }

        float eff_decay = accent_env > 0.1f ? (decay_coeff * 0.9992f) : decay_coeff;
        env_val *= eff_decay;
        accent_env *= acc_decay;
        amp_env *= amp_rel;

        float base_hz = 35.0f * powf(240.0f, cutoff_ctrl);
        float mod_octaves = (envmod_ctrl * 4.2f * env_val) + (accent_env * 2.2f);
        float cutoff_hz = fclamp(base_hz * powf(2.0f, mod_octaves), 25.0f, sample_rate * 0.42f);

        float g = tanf(3.14159265f * cutoff_hz / sample_rate);
        float G = g / (1.0f + g);
        float k = res_amount + (accent_env * 0.35f);

        float S = (G * G * G * z1 + G * G * z2 + G * z3 + z4) / (1.0f + k * G * G * G * G);
        float u = FastTanh((osc - k * S) * drive);

        float v1 = (u - z1) * G; float lp1 = v1 + z1; z1 = lp1 + v1;
        float v2 = (lp1 - z2) * G; float lp2 = v2 + z2; z2 = lp2 + v2;
        float v3 = (lp2 - z3) * G; float lp3 = v3 + z3; z3 = lp3 + v3;
        float v4 = (lp3 - z4) * G; float lp4 = v4 + z4; z4 = lp4 + v4;

        float gain = amp_env * (1.0f + 0.55f * accent_env);
        float sig = FastTanh(lp4 * gain * 1.45f) * 0.78f;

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
        System::Delay(1);
    }
}
