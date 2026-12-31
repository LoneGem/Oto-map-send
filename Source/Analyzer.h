#pragma once
#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <cmath>

/*  Keeps the most recent samples of one track and turns them into the same
    numbers the Oto-map page shows: pan, width, phase correlation, level,
    24 frequency bands (pan + dB each) and a thin set of L/R points for the
    Mid/Side scope. Band edges and dB scaling match the page's live input.  */
class Analyzer
{
public:
    static constexpr int fftOrder = 12, fftSize = 1 << fftOrder, ringSize = fftSize * 2;
    static constexpr int numBands = 24, numPoints = 256;
    static constexpr double fMin = 40.0, fMax = 16000.0;

    Analyzer() : fft (fftOrder), window ((size_t) fftSize, juce::dsp::WindowingFunction<float>::blackman, false)
    {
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
        double chroma[12] = {};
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
        s << "],\"k\":[";
        for (int i = 0; i < 12; ++i) { if (i) s << ","; s << num (cmax > 1e-12 ? chroma[i] / cmax : 0.0, 2); }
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

    juce::dsp::FFT fft;
    juce::dsp::WindowingFunction<float> window;
    juce::HeapBlock<float> ringL, ringR, bufL, bufR, fftL, fftR;
    std::atomic<int> writePos { 0 };
    std::atomic<juce::uint32> lastPushMs { 0 };
    std::atomic<double> sampleRate { 44100.0 };
};
