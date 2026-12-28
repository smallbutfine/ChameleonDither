#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

//==============================================================================
// DitherEngine - TPDF dither + 2nd-order error-feedback noise shaping with
// quantization to a target bit depth.
//
// Ported from TaraDSP (UIRCore.pas, ApplyMasteringDither, (c) 2024
// Martin Haverland, BSD-style license - see ../LICENSE):
//
//   LSB     = 1 / Scale
//   Dither  = ((Random - 0.5) + (Random - 0.5)) * LSB * Amount   // TPDF
//   if |Sample| < 2*LSB: Dither *= 0.7                            // low-level trim
//   ResVal  = Sample + Dither + 1.5*Err[0] - 0.5*Err[1]           // noise shaping
//   ResVal  = clamp(ResVal, -1, 1)
//   ResVal  = round(ResVal * Scale) / Scale                       // quantize
//   Err     = Sample - ResVal  (shifted into the 2-deep history)
//
// Scale follows the TaraDSP mastering convention: 2^(bits-1) - 1
// (16 bit -> 32767, 24 bit -> 8388607).
// One engine instance per channel; the two error-history slots and the RNG
// state are per-instance (TaraDSP keeps one history pair per channel).
// Std-only, no JUCE, no allocations in process().
//==============================================================================
class DitherEngine
{
public:
    void reset (uint32_t channelSeed = 0) noexcept
    {
        errorHistory[0] = errorHistory[1] = 0.0f;
        // xorshift32 state; any nonzero seed works. Fixed seed base so the
        // noise is decorrelated per channel but reproducible per instance.
        rngState = 0x9E3779B9u * (channelSeed + 1u) | 1u;
    }

    float process (float sample, float amount, int targetBits, bool noiseShaping) noexcept
    {
        const float scale = scaleForBits (targetBits);
        const float lsb = 1.0f / scale;

        // TPDF dither: sum of two uniform [-0.5, 0.5) draws, triangular PDF.
        float dither = (nextRandom() + nextRandom()) * lsb * amount;

        if (std::abs (sample) < lsb * 2.0f)
            dither *= 0.7f;

        float shaped = sample + dither;
        if (noiseShaping)
            shaped += errorHistory[0] * 1.5f - errorHistory[1] * 0.5f;

        shaped = std::clamp (shaped, -1.0f, 1.0f);
        const float quantized = std::round (shaped * scale) / scale;

        const float error = sample - quantized;
        errorHistory[1] = errorHistory[0];
        errorHistory[0] = error;

        return quantized;
    }

    static float scaleForBits (int bits) noexcept
    {
        bits = std::clamp (bits, 2, 24);
        return static_cast<float> ((1 << (bits - 1)) - 1);
    }

private:
    // Uniform float in [0, 1) from a xorshift32 generator (RT-safe: no
    // state shared between channels, no locks, no allocation).
    float nextRandom() noexcept
    {
        uint32_t x = rngState;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        rngState = x;
        return static_cast<float> (x >> 8) * (1.0f / 16777216.0f); // top 24 bits
    }

    float errorHistory[2] = { 0.0f, 0.0f };
    uint32_t rngState = 0x9E3779B9u;
};

//==============================================================================
// BenfordWideEngine - faithful port of Airwindows NotJustAnotherDither
// (NotJustAnotherDitherProc.cpp, (c) 2016 Chris Johnson, MIT license):
// NOT a dither by definition - no random noise is added. The floor-vs-ceil
// quantization decision is chosen by which candidate puts the leading-digit
// (Benford) histogram closer to the Benford distribution, with the
// quantization error fed back through a clamp of +- |current sample|, so
// the effective noise floor tracks the signal and gates toward silence
// instead of sitting at a constant TPDF hiss level.
//
// Decorrelation (PaulWide-style, added here - Benford Wide itself does not):
// Benford Wide's per-channel state (separate byn histograms / shaping / fpd) is
// deterministic, so identical L/R input yields identical L/R output and the
// residual-noise image collapses to mono. The processor detects that case
// (identical input, identical quantized output) and calls applyFlip() on
// the second channel, moving it to the alternate quantization step - the
// same intent as PaulWide redrawing until |ditherL - ditherR| >= 0.5, but
// expressed on the quantization decision instead of an additive noise.
// One engine instance per channel.
//==============================================================================
class BenfordWideEngine
{
public:
    void reset (uint32_t seed = 1) noexcept
    {
        for (double& b : byn) b = 0.0;
        noiseShaping = 0.0;
        fpd = seed != 0 ? seed : 1u;
        lastChoseFloor = true;
        lastHotA = lastHotB = 10;
        lastDry = lastInput = lastOutput = 0.0;
    }

    float process (float sampleIn, int targetBits) noexcept
    {
        const double scale = scaleForBits (targetBits);

        double sample = sampleIn;
        // Benford Wide denormal flush: near-zero input is replaced by a tiny fpd
        // value, and the per-channel RNG advances every sample.
        if (std::abs (sample) < 1.18e-23) sample = (double) fpd * 1.18e-17;
        fpd ^= fpd << 13; fpd ^= fpd >> 17; fpd ^= fpd << 5;

        sample *= scale;
        const double dry = sample;
        sample -= noiseShaping;

        const int hotA = hotbinFor (std::floor (sample));
        const int hotB = hotbinFor (std::ceil (sample));
        const double totalA = totalFor (hotA);
        const double totalB = totalFor (hotB);

        double output;
        if (totalA < totalB) { byn[hotA] += 1.0; output = std::floor (sample);          lastChoseFloor = true;  }
        else                 { byn[hotB] += 1.0; output = std::floor (sample + 1.0);    lastChoseFloor = false; }

        if (cutbins) {
            for (int i = 1; i <= 10; ++i) byn[i] *= 0.99;
            cutbins = false;
        }

        noiseShaping += output - dry;
        const double limit = std::abs (sample);
        noiseShaping = std::clamp (noiseShaping, -limit, limit);

        lastHotA = hotA; lastHotB = hotB;
        lastDry = dry; lastInput = sample; lastOutput = output;
        lastScale = scale;

        double result = output / scale;
        return (float) std::clamp (result, -1.0, 1.0);
    }

    // Moves the last decision to the alternate quantization step (+-1 LSB),
    // committing the histogram/shaping consequences of the flipped output.
    // Returns the new output in normalised units.
    float applyFlip() noexcept
    {
        const double delta = lastChoseFloor ? 1.0 : -1.0;
        const int chosenBin = lastChoseFloor ? lastHotA : lastHotB;
        const int otherBin  = lastChoseFloor ? lastHotB : lastHotA;
        if (chosenBin >= 0 && chosenBin < (int) (sizeof (byn) / sizeof (byn[0]))) byn[chosenBin] -= 1.0;
        if (otherBin  >= 0 && otherBin  < (int) (sizeof (byn) / sizeof (byn[0]))) byn[otherBin]  += 1.0;

        lastOutput += delta;
        lastChoseFloor = ! lastChoseFloor;

        noiseShaping += delta;
        const double limit = std::abs (lastInput);
        noiseShaping = std::clamp (noiseShaping, -limit, limit);

        const double result = lastOutput / lastScale;
        return (float) std::clamp (result, -1.0, 1.0);
    }

    bool lastChoseFloorStep() const noexcept { return lastChoseFloor; }

    static double scaleForBits (int bits) noexcept
    {
        bits = std::clamp (bits, 2, 24);
        return (double) (1 << (bits - 1)); // Benford Wide convention: 16 bit -> 32768, 24 bit -> 8388608
    }

private:
    int hotbinFor (double value) noexcept
    {
        double benfordize = value;
        while (benfordize >= 1.0) benfordize /= 10.0;
        while (benfordize < 1.0 && benfordize > 0.0000001) benfordize *= 10.0;
        int hotbin = (int) std::floor (benfordize);
        return (hotbin > 0 && hotbin < 10) ? hotbin : 10;
    }

    double totalFor (int hotbin) noexcept
    {
        static constexpr double targets[10] = { 0, 301, 176, 125, 97, 79, 67, 58, 51, 46 };
        if (hotbin <= 0 || hotbin >= 10)
            return 0.0;

        byn[hotbin] += 1.0;
        if (byn[hotbin] > 982.0) cutbins = true;

        double total = 0.0;
        for (int i = 1; i <= 9; ++i) total += targets[i] - byn[i];

        byn[hotbin] -= 1.0;
        return total;
    }

    double byn[13] = {};
    double noiseShaping = 0.0;
    uint32_t fpd = 1;

    bool cutbins = false;
    bool lastChoseFloor = true;
    int lastHotA = 10, lastHotB = 10;
    double lastDry = 0.0, lastInput = 0.0, lastOutput = 0.0, lastScale = 32768.0;
};
