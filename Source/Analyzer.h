#pragma once
#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <cmath>
#include <vector>

/*  Keeps the most recent samples of one track and turns them into the same
    numbers the Oto-map page shows: pan, width, phase correlation, level,
    24 frequency bands (pan + dB each) and a thin set of L/R points for the
    Mid/Side scope. Band edges and dB scaling match the page's live input.  */
class Analyzer
{
public:
    /* 8192 samples (5.4 Hz per bin at 44.1 kHz) so the lowest bands, 20-27 Hz, get a bin of their own */
    static constexpr int fftOrder = 13, fftSize = 1 << fftOrder;
    /* notes need a long window: low notes are only a few Hz apart (A2 110 Hz, A#2 116.5 Hz).
       32768 samples at 44.1 kHz is 0.74 s and 1.35 Hz per bin; it is worked out every third frame. */
    static constexpr int noteOrder = 15, noteSize = 1 << noteOrder, ringSize = noteSize * 2;
    static constexpr int numBands = 24, numPoints = 256;
    static constexpr double fMin = 20.0, fMax = 20000.0;   /* the whole audible range, as on a CD */

    Analyzer() : fft (fftOrder), noteFft (noteOrder), window ((size_t) fftSize, juce::dsp::WindowingFunction<float>::blackman, false),
                 noteWindow ((size_t) noteSize, juce::dsp::WindowingFunction<float>::hann, false)
    {
        noteBuf.calloc (noteSize * 2);
        ringL.calloc (ringSize); ringR.calloc (ringSize);
        bufL.calloc (fftSize); bufR.calloc (fftSize);
        fftL.calloc (fftSize * 2); fftR.calloc (fftSize * 2);
    }

    void prepare (double newSampleRate) { sampleRate.store (newSampleRate > 0 ? newSampleRate : 44100.0); }

    /* audio thread: copy samples in, never blocks */
    void push (const float* l, const float* r, int n) noexcept
    {
        int w = writePos.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i)
        {
            ringL[w] = l[i];
            ringR[w] = r != nullptr ? r[i] : l[i];
            w = (w + 1) & (ringSize - 1);
        }
        writePos.store (w, std::memory_order_release);
        lastPushMs.store (juce::Time::getMillisecondCounter(), std::memory_order_relaxed);
    }

    /* analysis thread: returns a JSON object body like {"pan":..,"b":[..],"p":[..]} without braces of id/name */
    juce::String analyseToJson()
    {
        const int w = writePos.load (std::memory_order_acquire);
        for (int i = 0; i < fftSize; ++i)
        {
            const int idx = (w - fftSize + i + ringSize) & (ringSize - 1);
            bufL[i] = ringL[idx]; bufR[i] = ringR[idx];
        }
        const bool stale = juce::Time::getMillisecondCounter() - lastPushMs.load() > 500;
        if (stale) { juce::zeromem (bufL.get(), sizeof (float) * fftSize); juce::zeromem (bufR.get(), sizeof (float) * fftSize); }

        double sL = 0, sR = 0, sLR = 0;
        for (int i = 0; i < fftSize; ++i) { const double l = bufL[i], r = bufR[i]; sL += l * l; sR += r * r; sLR += l * r; }
        const double n = fftSize;
        const double rmsL = std::sqrt (sL / n), rmsR = std::sqrt (sR / n);
        const double pan = panOf (rmsL, rmsR);
        const double den = std::sqrt (sL * sR);
        const double corr = den > 1e-12 ? juce::jlimit (-1.0, 1.0, sLR / den) : 1.0;
        const double db = 10.0 * std::log10 ((sL + sR) / (2 * n) + 1e-12);

        /* spectrum: blackman window, power normalised by N^2 (same as AnalyserNode dB) */
        for (int i = 0; i < fftSize; ++i) { fftL[i] = bufL[i]; fftR[i] = bufR[i]; }
        juce::zeromem (fftL.get() + fftSize, sizeof (float) * fftSize);
        juce::zeromem (fftR.get() + fftSize, sizeof (float) * fftSize);
        window.multiplyWithWindowingTable (fftL.get(), (size_t) fftSize);
        window.multiplyWithWindowingTable (fftR.get(), (size_t) fftSize);
        fft.performRealOnlyForwardTransform (fftL.get(), true);   // interleaved re, im per bin
        fft.performRealOnlyForwardTransform (fftR.get(), true);

        double EL[numBands] = {}, ER[numBands] = {}, X[numBands] = {};
        const double sr = sampleRate.load(), norm = 1.0 / (n * n);
        for (int k = 1; k < fftSize / 2; ++k)
        {
            const double f = k * sr / n;
            if (f < fMin || f >= fMax) continue;
            const int b = (int) std::floor (std::log (f / fMin) / std::log (fMax / fMin) * numBands);
            if (b < 0 || b >= numBands) continue;
            const double lr = fftL[2 * k], li = fftL[2 * k + 1], rr = fftR[2 * k], ri = fftR[2 * k + 1];
            EL[b] += (lr * lr + li * li) * norm;
            ER[b] += (rr * rr + ri * ri) * norm;
            X[b]  += (lr * rr + li * ri) * norm;   // real part of L x conj(R): in-phase energy shared by both sides
        }

        /* 12-note chroma (C, C#, ... B) for key and chord detection on the page.
           Only spectral peaks count, at their interpolated frequency, so a note's energy is not smeared over its neighbours. */
        double chroma[12] = {};   /* this short-window chroma now only sets the loudness "kl"; the notes come from noteChroma() */
        {
            auto pw = [&] (int k) { const double a = fftL[2 * k], b = fftL[2 * k + 1], c = fftR[2 * k], d = fftR[2 * k + 1]; return a * a + b * b + c * c + d * d; };
            const int k0 = juce::jmax (2, (int) std::floor (90.0 * n / sr)), k1 = juce::jmin (fftSize / 2 - 2, (int) std::ceil (5000.0 * n / sr));
            for (int k = k0; k <= k1; ++k)
            {
                const double p0 = pw (k - 1), p1 = pw (k), p2 = pw (k + 1);
                if (! (p1 > p0 && p1 >= p2) || p1 <= 0.0) continue;
                const double a = std::log (p0 + 1e-30), b = std::log (p1 + 1e-30), c = std::log (p2 + 1e-30);
                const double den = a - 2.0 * b + c, off = std::abs (den) > 1e-12 ? juce::jlimit (-0.5, 0.5, 0.5 * (a - c) / den) : 0.0;
                const double f = (k + off) * sr / n;
                const int midi = (int) std::lround (69.0 + 12.0 * std::log2 (f / 440.0));
                chroma[((midi % 12) + 12) % 12] += std::sqrt (p1);
            }
        }
        double cmax = 0.0;
        for (double v : chroma) cmax = juce::jmax (cmax, v);

        if ((noteTick++ % 3) == 0 || stale) noteChroma (w, stale);

        juce::String s;
        s.preallocateBytes (8192);
        s << "\"pan\":" << num (pan) << ",\"corr\":" << num (corr) << ",\"width\":" << num ((1.0 - corr) / 2.0)
          << ",\"db\":" << num (db, 1) << ",\"msL\":" << num (sL / n, 6) << ",\"msR\":" << num (sR / n, 6) << ",\"b\":[";
        for (int b = 0; b < numBands; ++b)
        {
            const double a = std::sqrt (EL[b]), c = std::sqrt (ER[b]), t = a + c;
            if (b) s << ",";
            s << num (t > 1e-12 ? panOf (a, c) : 0.0) << "," << num (10.0 * std::log10 ((EL[b] + ER[b]) / 2.0 + 1e-14), 1);
        }
        /* per-band correlation: +1 mono, 0 wide/unrelated, below 0 out of phase */
        s << "],\"c\":[";
        for (int b = 0; b < numBands; ++b)
        {
            const double d = std::sqrt (EL[b] * ER[b]);
            if (b) s << ",";
            s << num (d > 1e-14 ? juce::jlimit (-1.0, 1.0, X[b] / d) : 1.0, 2);
        }
        s << "],\"fr\":[" << num (fMin, 0) << "," << num (fMax, 0) << "],\"k\":[";
        for (int i = 0; i < 12; ++i) { if (i) s << ","; s << num (notes[i], 2); }
        /* how strong the strongest note is (dB, full scale): the page weighs tracks by it and ignores leakage */
        s << "],\"kl\":" << num (20.0 * std::log10 (cmax / n + 1e-12), 1) << ",\"p\":[";
        const int step = fftSize / numPoints;
        for (int i = 0; i < numPoints; ++i)
        {
            if (i) s << ",";
            s << num (bufL[i * step], 3) << "," << num (bufR[i * step], 3);
        }
        s << "]";
        return s;
    }

private:
    /* 12-note chroma (C, C#, ... B) for key and chord detection on the page, from 25 Hz up (a bass note's own pitch, E1 is 41 Hz).
       Only spectral peaks count, at their interpolated frequency. A peak that sits on the 3rd, 5th, 6th or 7th
       harmonic of a lower peak, and is no louder than such an overtone would be, is mostly that note's overtone, not a note of its own
       (the 3rd harmonic of D is an A), so it counts for little. Octave harmonics keep their note and are left alone. */
    void noteChroma (int w, bool stale)
    {
        for (int i = 0; i < noteSize; ++i)
        {
            const int idx = (w - noteSize + i + ringSize) & (ringSize - 1);
            noteBuf[i] = stale ? 0.0f : 0.5f * (ringL[idx] + ringR[idx]);
        }
        juce::zeromem (noteBuf.get() + noteSize, sizeof (float) * noteSize);
        noteWindow.multiplyWithWindowingTable (noteBuf.get(), (size_t) noteSize);
        noteFft.performRealOnlyForwardTransform (noteBuf.get(), true);
        const double sr = sampleRate.load(), n = noteSize;
        auto pw = [&] (int k) { const double a = noteBuf[2 * k], b = noteBuf[2 * k + 1]; return a * a + b * b; };
        const int k0 = juce::jmax (3, (int) std::floor (25.0 * n / sr)), k1 = juce::jmin (noteSize / 2 - 3, (int) std::ceil (5000.0 * n / sr));
        struct Peak { double f, a; };
        std::vector<Peak> peaks; peaks.reserve (256);
        double pmax = 0;
        for (int k = k0; k <= k1; ++k) pmax = juce::jmax (pmax, pw (k));
        for (int k = k0; k <= k1; ++k)
        {
            const double p1 = pw (k);
            if (p1 < pmax * 1e-5) continue;   /* 50 dB below the loudest: noise and window leakage */
            if (! (p1 > pw (k - 1) && p1 >= pw (k + 1) && p1 > pw (k - 2) && p1 >= pw (k + 2))) continue;
            const double a = std::log (pw (k - 1) + 1e-30), b = std::log (p1 + 1e-30), c = std::log (pw (k + 1) + 1e-30);
            const double den = a - 2.0 * b + c, off = std::abs (den) > 1e-12 ? juce::jlimit (-0.5, 0.5, 0.5 * (a - c) / den) : 0.0;
            peaks.push_back ({ (k + off) * sr / n, std::sqrt (p1) });
        }
        double ch[12] = {};
        for (const auto& p : peaks)
        {
            double wgt = 1.0;
            for (const auto& q : peaks)
            {
                if (q.f >= p.f * 0.99) continue;
                /* an overtone h is about 1/h as loud as its note (a sawtooth's are exactly that); a real note
                   on the same pitch, such as the fifth an octave above the root, is louder than that and stays */
                for (int h : { 3, 5, 6, 7 })
                    if (std::abs (p.f / q.f - h) < h * 0.012 && p.a < q.a * 1.2 / h) { wgt = 0.25; break; }
                if (wgt < 1.0) break;
            }
            const int midi = (int) std::lround (69.0 + 12.0 * std::log2 (p.f / 440.0));
            ch[((midi % 12) + 12) % 12] += p.a * wgt;
        }
        double m = 0; for (double v : ch) m = juce::jmax (m, v);
        for (int i = 0; i < 12; ++i) notes[i] = m > 1e-12 ? ch[i] / m : 0.0;
    }

    /* pan from the L/R amplitude angle: matches a constant-power pan knob exactly (L100 .. C .. R100) */
    static double panOf (double l, double r)
    {
        return (l + r) > 1e-9 ? std::atan2 (r, l) * 4.0 / juce::MathConstants<double>::pi - 1.0 : 0.0;
    }

    static juce::String num (double v, int places = 3)
    {
        if (! std::isfinite (v)) v = 0;
        return juce::String (v, places, false);
    }

    juce::dsp::FFT fft, noteFft;
    juce::dsp::WindowingFunction<float> window, noteWindow;
    juce::HeapBlock<float> ringL, ringR, bufL, bufR, fftL, fftR, noteBuf;
    double notes[12] = {};
    int noteTick = 0;
    std::atomic<int> writePos { 0 };
    std::atomic<juce::uint32> lastPushMs { 0 };
    std::atomic<double> sampleRate { 44100.0 };
};
