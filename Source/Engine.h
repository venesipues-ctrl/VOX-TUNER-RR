#pragma once
#include <vector>
#include <cmath>
#include <algorithm>

struct TunerParams {
    float sweet = .65f, humanize = .80f, drift = .45f, vibrato = .70f,
          transition = .60f, formant = .75f, modern = .30f;
    int mode = 0, key = 0, scale = 0; // mode: Adoration, Ballad, Bolero
};

// Motor mono: deteccion YIN + correccion musical + TD-PSOLA
class Engine {
public:
    TunerParams p;
    void prepare(double sampleRate) {
        sr = sampleRate;
        dec = std::max(1, (int) std::lround(sr / 22050.0));
        maxP = (int) (sr / 75.0);
        latency = 3 * maxP;
        hop = (int) (sr * 0.006);
        in.assign(N, 0.f); out.assign(N, 0.f); wgt.assign(N, 0.f);
        d.assign((size_t) (maxP / dec) + 2, 0.f);
        t = 0; s = 0; a = 0; hopCount = 0;
        period = (float) (sr / 200.0); ratio = 1.f; voiced = false; corr = 0.f;
    }
    int getLatency() const { return latency; }

    // devuelve la voz afinada; dry recibe la entrada alineada en el tiempo
    float process(float x, float& dry) {
        in[t & M] = x;
        if (++hopCount >= hop) { hopCount = 0; analyse(); }
        while (s + latency - (long long) period <= t) grain();
        long long r = t - latency;
        float y = 0.f; dry = 0.f;
        if (r >= 0) {
            dry = in[r & M];
            y = wgt[r & M] > 1.0e-3f ? out[r & M] / wgt[r & M] : 0.f;
            out[r & M] = 0.f; wgt[r & M] = 0.f;
        }
        ++t;
        return y;
    }
private:
    static constexpr int N = 16384, M = N - 1;
    std::vector<float> in, out, wgt, d;
    double sr = 44100;
    int dec = 2, maxP = 588, latency = 1764, hop = 264, hopCount = 0, note = 60;
    long long t = 0, s = 0, a = 0;
    float period = 220.f, ratio = 1.f, corr = 0.f, base = 60.f, slow = 60.f;
    bool voiced = false;

    float at(long long i) const { return i < 0 ? 0.f : in[i & M]; }

    float detect() {
        const int maxL = maxP / dec, minL = std::max(2, (int) (sr / 900.0) / dec), W = maxL * 2;
        const long long start = t - (long long) (W + maxL) * dec;
        if (start < 0) return 0.f;
        float energy = 0.f;
        for (int i = 0; i < W; ++i) { float v = at(start + (long long) i * dec); energy += v * v; }
        if (energy / W < 1.0e-5f) return 0.f;
        float run = 0.f; d[0] = 1.f;
        for (int L = 1; L <= maxL; ++L) {
            float sum = 0.f;
            for (int i = 0; i < W; ++i) {
                float e = at(start + (long long) i * dec) - at(start + (long long) (i + L) * dec);
                sum += e * e;
            }
            run += sum;
            d[L] = run > 0.f ? sum * L / run : 1.f;
        }
        for (int L = minL; L < maxL; ++L)
            if (d[L] < 0.15f) {
                while (L + 1 < maxL && d[L + 1] < d[L]) ++L;
                float l = d[L - 1], c = d[L], r = d[L + 1], den = l - 2 * c + r;
                float off = std::abs(den) > 1.0e-9f ? 0.5f * (l - r) / den : 0.f;
                return (L + off) * dec;
            }
        return 0.f;
    }

    bool inScale(int n) const {
        static const int masks[4] = { 0xFFF, 0xAB5, 0x5AD, 0x9AD }; // cromatica, mayor, menor, menor armonica
        return (masks[p.scale] >> (((n - p.key) % 12 + 12) % 12)) & 1;
    }

    static float smooth(float cur, float target, float dt, float tau) {
        return cur + (target - cur) * (1.f - std::exp(-dt / tau));
    }

    void analyse() {
        const float per = detect(), dt = (float) (hop / sr);
        if (per <= 0.f) { voiced = false; ratio = 1.f; corr = 0.f; period = (float) (sr / 200.0); return; }
        const float m = 69.f + 12.f * std::log2((float) (sr / per) / 440.f);
        const bool onset = ! voiced || std::abs(m - base) > 0.8f;
        voiced = true; period = per;
        if (onset) { base = slow = m; }
        base = smooth(base, m, dt, 0.12f);
        slow = smooth(slow, m, dt, 0.40f);

        const float ref = base + (slow - base) * p.drift;
        int best = note; float bestDist = inScale(note) ? std::abs(ref - note) - 0.2f : 1.0e9f;
        for (int n = (int) ref - 3; n <= (int) ref + 3; ++n)
            if (inScale(n) && std::abs(ref - n) < bestDist) { best = n; bestDist = std::abs(ref - n); }
        note = best;

        static const float speed[3] = { 1.3f, 1.0f, 1.2f }, room[3] = { 1.1f, 1.0f, 1.15f },
                           keep[3] = { 1.0f, 0.95f, 1.1f };
        const float hard = p.modern;
        float err = (float) note - ref;
        const float dead = p.humanize * 0.20f * room[p.mode] * (1.f - hard);
        err = std::copysign(std::max(0.f, std::abs(err) - dead), err);
        const float strength = p.sweet + (1.f - p.sweet) * hard;
        const float tau = (0.015f + p.transition * 0.22f) * speed[p.mode] * (1.f - 0.9f * hard);
        corr = smooth(corr, err * strength, dt, tau);

        const float vib = std::min(1.f, p.vibrato * keep[p.mode]) * (1.f - 0.6f * hard);
        const float shift = corr - (m - base) * (1.f - vib);
        ratio = std::clamp(std::pow(2.f, shift / 12.f), 0.75f, 1.33f);
    }

    void grain() {
        const int P = std::max(16, (int) std::lround(period));
        if (! voiced) a = s;
        else {
            int guard = 0;
            while (a + P / 2 < s && guard++ < 64) {
                a += P;
                long long pk = a;
                for (long long i = a - P / 8; i <= a + P / 8; ++i) if (at(i) > at(pk)) pk = i;
                a += (long long) std::lround(0.3 * (double) (pk - a));
            }
            if (std::llabs(a - s) > P) a = s;
        }
        const float g = 1.f + (ratio - 1.f) * (1.f - p.formant); // formant 1 = timbre intacto
        for (int n = -P; n <= P; ++n) {
            const long long o = s + n;
            if (o < 0 || o < t - latency) continue;
            const float w = 0.5f + 0.5f * std::cos(3.14159265f * n / (float) P);
            const double pos = (double) a + n * (double) g;
            const long long i = (long long) std::floor(pos);
            const float f = (float) (pos - i);
            out[o & M] += w * (at(i) + f * (at(i + 1) - at(i)));
            wgt[o & M] += w;
        }
        s += std::max(8, (int) std::lround(period / ratio));
    }
};
