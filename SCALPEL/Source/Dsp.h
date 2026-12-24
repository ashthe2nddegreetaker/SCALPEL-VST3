// SCALPEL DSP core: plain C++17, no framework, so it can be tested on its own.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>

namespace scalpel {

constexpr int numBands = 6;
constexpr double pi = 3.14159265358979323846;

struct BandInfo { const char* name; float lo, hi, freq, maxCut, q, amount; };
inline const BandInfo bandInfo[numBands] = {
    { "Rumble",    20,   80,   70,   18, 0.7f, 70 },
    { "Mud",       200,  500,  310,  8,  1.4f, 60 },
    { "Boxy",      500,  800,  630,  6,  2.0f, 35 },
    { "Nasal",     800,  1500, 1100, 8,  2.2f, 55 },
    { "Harsh",     2500, 5000, 3400, 9,  2.2f, 65 },
    { "Sibilance", 5000, 9000, 6800, 10, 2.0f, 50 } };

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1[2] = {}, z2[2] = {};
    enum Type { peak, lowShelf, highPass, lowPass, bandPass };

    void set(Type type, double sr, double f, double q, double gainDb = 0) {
        f = std::clamp(f, 10.0, sr * 0.45);
        const double w = 2 * pi * f / sr, c = std::cos(w), al = std::sin(w) / (2 * q);
        const double A = std::pow(10.0, gainDb / 40.0), sA = 2 * std::sqrt(A) * al;
        double a0 = 1 + al;
        a1 = -2 * c; a2 = 1 - al;
        switch (type) {
            case peak:     b0 = 1 + al * A; b1 = -2 * c; b2 = 1 - al * A; a0 = 1 + al / A; a2 = 1 - al / A; break;
            case highPass: b0 = (1 + c) / 2; b1 = -(1 + c); b2 = b0; break;
            case lowPass:  b0 = (1 - c) / 2; b1 = 1 - c; b2 = b0; break;
            case bandPass: b0 = al; b1 = 0; b2 = -al; break;
            case lowShelf:
                b0 = A * ((A + 1) - (A - 1) * c + sA);
                b1 = 2 * A * ((A - 1) - (A + 1) * c);
                b2 = A * ((A + 1) - (A - 1) * c - sA);
                a0 = (A + 1) + (A - 1) * c + sA;
                a1 = -2 * ((A - 1) + (A + 1) * c);
                a2 = (A + 1) + (A - 1) * c - sA;
                break;
        }
        b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
    }
    double run(double x, int ch) {
        const double y = b0 * x + z1[ch];
        z1[ch] = b1 * x - a1 * y + z2[ch] + 1e-25;   // tiny offset avoids denormals
        z2[ch] = b2 * x - a2 * y;
        return y;
    }
    double magnitude(double f, double sr) const {
        const auto z = std::polar(1.0, -2 * pi * f / sr);
        return std::abs((b0 + b1 * z + b2 * z * z) / (1.0 + a1 * z + a2 * z * z));
    }
    void reset() { z1[0] = z1[1] = z2[0] = z2[1] = 0; }
};

// Butterworth cascade. slope index 0..3 = 12, 24, 48, 96 dB/oct ("brickwall").
struct CutFilter {
    static constexpr int maxSections = 8;
    Biquad s[maxSections];
    int sections = 1;
    void set(Biquad::Type type, double sr, double f, int slope) {
        const int n = 1 << std::clamp(slope, 0, 3);
        if (n != sections) reset();
        sections = n;
        for (int k = 0; k < n; ++k)
            s[k].set(type, sr, f, 1.0 / (2 * std::cos(pi * (2 * k + 1) / (4.0 * n))));
    }
    double run(double x, int ch) { for (int k = 0; k < sections; ++k) x = s[k].run(x, ch); return x; }
    double magnitude(double f, double sr) const {
        double m = 1;
        for (int k = 0; k < sections; ++k) m *= s[k].magnitude(f, sr);
        return m;
    }
    void reset() { for (auto& b : s) b.reset(); }
};

struct BandSettings { bool on = true; float amount = 50, gain = 0, freq = 1000; };
struct Settings {
    bool autoMode = true, levelMatch = true, delta = false, bypass = false, hpOn = true, lpOn = false;
    float intensity = 100, hpFreq = 40, lpFreq = 18000;
    int hpSlope = 1, lpSlope = 0, solo = -1;
    BandSettings band[numBands];
};

// "You are cutting too much" light. Only for manual mode.
inline bool tooMuch(const Settings& s) {
    if (s.autoMode || s.bypass) return false;
    float sum = 0;
    for (auto& b : s.band) {
        const float c = b.on ? b.gain : 0.0f;
        if (c > 6.0f) return true;
        sum += c;
    }
    return sum > 18.0f || (s.hpOn && s.hpFreq > 150) || (s.lpOn && s.lpFreq < 10000);
}

class Engine {
public:
    std::atomic<float> cut[numBands] {}, freq[numBands] {};

    void prepare(double sampleRate) {
        sr = sampleRate;
        for (int i = 0; i < numBands; ++i) {
            curCut[i] = 0; curFreq[i] = bandInfo[i].freq; target[i] = 0; targetFreq[i] = bandInfo[i].freq;
            cut[i] = 0; freq[i] = bandInfo[i].freq;
            eq[i] = {}; solo[i] = {};
            for (int k = 0; k < 3; ++k) {
                const double r = bandInfo[i].hi / bandInfo[i].lo;
                cand[i][k] = bandInfo[i].lo * std::pow(r, (k + 0.5) / 3.0);
                for (int j = 0; j < 3; ++j) {
                    det[i][k][j] = {};
                    det[i][k][j].set(Biquad::bandPass, sr, cand[i][k] * std::pow(1.8, j - 1), 2.0);
                    env[i][k][j] = 0;
                }
            }
        }
        sub = {}; sub.set(Biquad::lowPass, sr, 55, 0.707);
        hp.reset(); lp.reset();
        subEnv = totalEnv = inEnv = outEnv = 0;
        makeup = 1; counter = 0;
    }

    void process(float* left, float* right, int n, const Settings& s) {
        const double fast = coef(0.030), slow = coef(0.400), ramp = coef(0.020);
        if (s.hpOn) hp.set(Biquad::highPass, sr, s.hpFreq, s.hpSlope);
        if (s.lpOn) lp.set(Biquad::lowPass, sr, s.lpFreq, s.lpSlope);
        if (s.solo >= 0) solo[s.solo].set(Biquad::bandPass, sr, curFreq[s.solo], 2.0);

        for (int i = 0; i < n; ++i) {
            const double dry[2] = { left[i], right != nullptr ? right[i] : left[i] };
            const double mono = 0.5 * (dry[0] + dry[1]);

            // listen
            totalEnv += fast * (mono * mono - totalEnv);
            const double low = sub.run(mono, 0);
            subEnv += fast * (low * low - subEnv);
            for (int b = 1; b < numBands; ++b)
                for (int k = 0; k < 3; ++k)
                    for (int j = 0; j < 3; ++j) {
                        const double v = det[b][k][j].run(mono, 0);
                        env[b][k][j] += fast * (v * v - env[b][k][j]);
                    }

            if (counter-- <= 0) { counter = 31; update(s); }

            // cut
            double wet[2];
            for (int ch = 0; ch < 2; ++ch) {
                double x = dry[ch];
                for (auto& f : eq) x = f.run(x, ch);
                if (s.hpOn) x = hp.run(x, ch);
                if (s.lpOn) x = lp.run(x, ch);
                wet[ch] = x;
            }

            // level match, so "quieter" is not mistaken for "better"
            const double wetMono = 0.5 * (wet[0] + wet[1]);
            inEnv += slow * (mono * mono - inEnv);
            outEnv += slow * (wetMono * wetMono - outEnv);
            double wanted = 1;
            if (s.levelMatch && inEnv > 1e-6 && outEnv > 1e-9)
                wanted = std::clamp(std::sqrt(inEnv / outEnv), 0.7, 2.0);
            makeup += ramp * (wanted - makeup);

            double out[2];
            for (int ch = 0; ch < 2; ++ch) {
                out[ch] = wet[ch] * makeup;
                if (s.delta) out[ch] = dry[ch] - wet[ch];
                if (s.solo >= 0) out[ch] = solo[s.solo].run(dry[ch], ch);
                if (s.bypass) out[ch] = dry[ch];
            }
            left[i] = (float) out[0];
            if (right != nullptr) right[i] = (float) out[1];
        }
    }

private:
    double sr = 44100;
    Biquad eq[numBands], solo[numBands], sub, det[numBands][3][3];
    CutFilter hp, lp;
    double env[numBands][3][3] {}, cand[numBands][3] {};
    double subEnv = 0, totalEnv = 0, inEnv = 0, outEnv = 0, makeup = 1;
    double curCut[numBands] {}, curFreq[numBands] {}, target[numBands] {}, targetFreq[numBands] {};
    int counter = 0;

    double coef(double seconds) const { return 1.0 - std::exp(-1.0 / (seconds * sr)); }
    static double db(double power) { return 10.0 * std::log10(power + 1e-12); }

    void update(const Settings& s) {
        const double attack = 1 - std::exp(-32.0 / (0.015 * sr)), release = 1 - std::exp(-32.0 / (0.120 * sr));
        const bool silent = db(totalEnv) < -60;
        for (int b = 0; b < numBands; ++b) {
            const auto& info = bandInfo[b];
            const auto& p = s.band[b];
            if (s.autoMode) {
                double excess = 0;
                if (b == 0) {
                    excess = db(subEnv) - db(totalEnv) + 24.0;
                    targetFreq[b] = 80;
                } else {
                    // how far a spot sticks out above its neighbours on both sides
                    double best = -1000;
                    for (int k = 0; k < 3; ++k) {
                        const double e = db(env[b][k][1]) - 0.5 * (db(env[b][k][0]) + db(env[b][k][2]));
                        if (e > best) { best = e; targetFreq[b] = cand[b][k]; }
                    }
                    excess = (best - 3.0) * 1.5;
                }
                target[b] = silent ? 0.0
                    : std::min(18.0, std::clamp(excess, 0.0, (double) info.maxCut) * (p.amount / 100.0) * 1.5 * (s.intensity / 100.0));
            } else {
                target[b] = p.gain;
                targetFreq[b] = p.freq;
            }
            if (!p.on) target[b] = 0;

            curCut[b] += (target[b] > curCut[b] ? attack : release) * (target[b] - curCut[b]);
            curFreq[b] *= std::pow(targetFreq[b] / curFreq[b], release);
            eq[b].set(b == 0 ? Biquad::lowShelf : Biquad::peak, sr, curFreq[b], info.q, -curCut[b]);
            cut[b] = (float) curCut[b];
            freq[b] = (float) curFreq[b];
        }
    }
};

} // namespace scalpel
