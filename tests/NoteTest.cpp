/* Feeds the analyzer Gen's rootless voicings (low register, saw waves like a synth) and prints the notes it hears. */
#include "../Source/Analyzer.h"
#include <cstdio>
static double hz (int midi) { return 440.0 * std::pow (2.0, (midi - 69) / 12.0); }
static const char* NM[12] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
int main()
{
    /* MIDI numbers: C3 in DP is middle C (60); DP's D2 = 50 etc. Here use real MIDI: DP C3 = 60 */
    struct Ch { const char* name; std::vector<int> notes; };
    std::vector<Ch> chords = {
        { "F#7alt  (D G A# C)",       { 50, 55, 58, 60 } },
        { "B7b9#9  (C# D# C D)",      { 49, 51, 60, 62 } },
        { "G#sus4  (D# A A# C#)",     { 51, 57, 58, 61 } },
        { "Emaj7   (D# F# A A#)",     { 51, 54, 57, 58 } },
        { "bass F#1 alone",           { 30 } },
        { "bass B1 alone",            { 35 } },
        { "bass G#1 alone",           { 32 } },
        { "bass E1 alone",            { 28 } },
    };
    const double sr = 44100.0;
    for (auto& c : chords)
    {
        Analyzer an; an.prepare (sr);
        const int N = 40000; std::vector<float> L (N);
        for (int i = 0; i < N; ++i)
        {
            double v = 0;
            for (int m : c.notes) { const double f = hz (m); for (int h = 1; h * f < 8000; ++h) v += std::sin (2 * M_PI * f * h * i / sr) / h; }   // sawtooth
            L[i] = (float) (0.08 * v);
        }
        an.push (L.data(), L.data(), N);
        juce::String js = an.analyseToJson();
        const int a = js.indexOf ("\"k\":[") + 5, b = js.indexOf (a, "]");
        juce::StringArray k; k.addTokens (js.substring (a, b), ",", "");
        std::printf ("%-26s", c.name);
        for (int i = 0; i < 12; ++i) { const double v = k[i].getDoubleValue(); if (v > 0.25) std::printf (" %s(%.2f)", NM[i], v); }
        std::printf ("\n");
    }
    return 0;
}
