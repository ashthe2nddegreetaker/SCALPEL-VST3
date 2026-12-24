#include "../Source/Dsp.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace scalpel;

static double rnd() { return 2.0 * std::rand() / RAND_MAX - 1.0; }

// noise, plus an optional ringing resonance, run through the engine
static void run(Engine& e, Settings& s, double ringHz, std::vector<float>* out = nullptr) {
    const double sr = 48000;
    Biquad ring; ring.set(Biquad::bandPass, sr, ringHz > 0 ? ringHz : 1000, 6.0);
    e.prepare(sr);
    std::vector<float> l(512);
    for (int block = 0; block < 200; ++block) {
        for (auto& v : l) { const double n = rnd(); v = (float) (0.05 * n + (ringHz > 0 ? 0.6 * ring.run(n, 0) : 0)); }
        e.process(l.data(), nullptr, (int) l.size(), s);
        for (float v : l) assert(std::isfinite(v) && std::fabs(v) < 8);
        if (out) out->insert(out->end(), l.begin(), l.end());
    }
}

int main() {
    Engine e; Settings s; s.hpOn = false;
    for (int b = 0; b < numBands; ++b) s.band[b] = { true, bandInfo[b].amount, 0, bandInfo[b].freq };

    const double spots[] = { 310, 1100, 3400, 6800 };
    const int which[]    = { 1, 3, 4, 5 };
    run(e, s, 0);
    double clean[numBands];
    for (int b = 0; b < numBands; ++b) { clean[b] = e.cut[b]; std::printf("flat noise  %-9s cut %.1f dB\n", bandInfo[b].name, clean[b]); }
    for (int i = 0; i < 4; ++i) {
        run(e, s, spots[i]);
        const int b = which[i];
        std::printf("ring %5.0f Hz  %-9s cut %.1f dB at %.0f Hz\n", spots[i], bandInfo[b].name, e.cut[b].load(), e.freq[b].load());
        assert(e.cut[b] > 2.0 && e.cut[b] > clean[b] + 2.0);
    }

    for (int slope = 0; slope < 4; ++slope) {
        CutFilter f; f.set(Biquad::highPass, 48000, 100, slope);
        std::printf("high pass slope %d: %.1f dB one octave down\n", slope, 20 * std::log10(f.magnitude(50, 48000)));
        assert(std::fabs(20 * std::log10(f.magnitude(100, 48000)) + 3.01) < 0.1);
    }

    assert(!tooMuch(s));
    s.autoMode = false; assert(!tooMuch(s));
    s.band[1].gain = 9; assert(tooMuch(s));
    s.band[1].on = false; assert(!tooMuch(s));
    s.band[1] = { true, 50, 0, 310 };

    Settings bp = s; bp.bypass = true;
    std::vector<float> a, b2;
    std::srand(1); run(e, bp, 1100, &a);
    Settings flat = s; flat.levelMatch = false;
    std::srand(1); run(e, flat, 1100, &b2);
    for (size_t i = 0; i < a.size(); ++i) assert(std::fabs(a[i] - b2[i]) < 1e-4);   // 0 dB manual = untouched
    std::puts("ALL TESTS PASSED");
}
