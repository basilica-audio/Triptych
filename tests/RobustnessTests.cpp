#include "AllocationGuard.h"

#include "PluginProcessor.h"
#include "params/ParameterIds.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <random>

namespace
{
    void setParam (TriptychAudioProcessor& processor, const char* id, float realValue)
    {
        auto* param = processor.apvts.getParameter (id);
        REQUIRE (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (realValue));
    }

    void setAllBandParams (TriptychAudioProcessor& processor,
                            float thresholdDb, float ratio, float attackMs, float releaseMs, float makeupDb)
    {
        setParam (processor, ParamIDs::lowThreshold, thresholdDb);
        setParam (processor, ParamIDs::lowRatio, ratio);
        setParam (processor, ParamIDs::lowAttack, attackMs);
        setParam (processor, ParamIDs::lowRelease, releaseMs);
        setParam (processor, ParamIDs::lowMakeup, makeupDb);

        setParam (processor, ParamIDs::midThreshold, thresholdDb);
        setParam (processor, ParamIDs::midRatio, ratio);
        setParam (processor, ParamIDs::midAttack, attackMs);
        setParam (processor, ParamIDs::midRelease, releaseMs);
        setParam (processor, ParamIDs::midMakeup, makeupDb);

        setParam (processor, ParamIDs::highThreshold, thresholdDb);
        setParam (processor, ParamIDs::highRatio, ratio);
        setParam (processor, ParamIDs::highAttack, attackMs);
        setParam (processor, ParamIDs::highRelease, releaseMs);
        setParam (processor, ParamIDs::highMakeup, makeupDb);
    }

    // v0.3.0: Range Enabled + Range amount, every band.
    void setAllBandRangeParams (TriptychAudioProcessor& processor, bool rangeEnabled, float rangeDb)
    {
        setParam (processor, ParamIDs::lowRangeEnabled, rangeEnabled ? 1.0f : 0.0f);
        setParam (processor, ParamIDs::lowRange, rangeDb);
        setParam (processor, ParamIDs::midRangeEnabled, rangeEnabled ? 1.0f : 0.0f);
        setParam (processor, ParamIDs::midRange, rangeDb);
        setParam (processor, ParamIDs::highRangeEnabled, rangeEnabled ? 1.0f : 0.0f);
        setParam (processor, ParamIDs::highRange, rangeDb);
    }
}

TEST_CASE ("Silence produces silence (and no NaN/Inf)", "[robustness]")
{
    TriptychAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    setAllBandParams (processor, -20.0f, 10.0f, 1.0f, 50.0f, 12.0f);

    juce::AudioBuffer<float> buffer (2, 512);
    buffer.clear();

    juce::MidiBuffer midi;

    for (int i = 0; i < 8; ++i)
        CHECK_NOTHROW (processor.processBlock (buffer, midi));

    CHECK (TestHelpers::allSamplesFinite (buffer));
}

TEST_CASE ("Full-scale input at extreme ratio/makeup produces no NaN/Inf", "[robustness]")
{
    TriptychAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    setAllBandParams (processor, -60.0f, 20.0f, 0.1f, 1000.0f, 24.0f);
    setParam (processor, ParamIDs::output, 24.0f);

    juce::AudioBuffer<float> buffer (2, 512);
    TestHelpers::fillWithSine (buffer, 48000.0, 1000.0, 1.0f);

    juce::MidiBuffer midi;

    for (int i = 0; i < 8; ++i)
        CHECK_NOTHROW (processor.processBlock (buffer, midi));

    CHECK (TestHelpers::allSamplesFinite (buffer));
    CHECK (TestHelpers::peakAbsolute (buffer) < 1000.0f); // sane bound, not just "finite"
}

TEST_CASE ("Denormal-range input produces no NaN/Inf output", "[robustness]")
{
    TriptychAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    setAllBandParams (processor, -30.0f, 4.0f, 5.0f, 100.0f, 6.0f);

    constexpr int numSamples = 512;
    juce::AudioBuffer<float> buffer (2, numSamples);

    const auto denormalValue = std::numeric_limits<float>::denorm_min() * 4.0f;

    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
    {
        auto* data = buffer.getWritePointer (channel);

        for (int sample = 0; sample < numSamples; ++sample)
            data[sample] = (sample % 2 == 0) ? denormalValue : -denormalValue;
    }

    juce::MidiBuffer midi;

    for (int i = 0; i < 8; ++i)
        CHECK_NOTHROW (processor.processBlock (buffer, midi));

    CHECK (TestHelpers::allSamplesFinite (buffer));
}

TEST_CASE ("Zero-sample buffer does not crash processBlock", "[robustness]")
{
    TriptychAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 0);
    juce::MidiBuffer midi;

    CHECK_NOTHROW (processor.processBlock (buffer, midi));
    CHECK (buffer.getNumSamples() == 0);
}

TEST_CASE ("Extreme parameter values at both range edges produce no NaN/Inf", "[robustness]")
{
    TriptychAudioProcessor processor;
    processor.prepareToPlay (44100.0, 256);

    juce::AudioBuffer<float> buffer (2, 256);
    juce::MidiBuffer midi;

    for (bool useMinimum : { true, false })
    {
        setParam (processor, ParamIDs::lowMidSplit, useMinimum ? 40.0f : 1000.0f);
        setParam (processor, ParamIDs::midHighSplit, useMinimum ? 400.0f : 12000.0f);
        setAllBandParams (processor,
                           useMinimum ? -60.0f : 0.0f,
                           // v0.3.0: Ratio's minimum is now 0.2 (upward),
                           // widened from 1.0 - see
                           // docs/design-brief-v3-dynamics.md.
                           useMinimum ? 0.2f : 20.0f,
                           useMinimum ? 0.1f : 100.0f,
                           useMinimum ? 10.0f : 1000.0f,
                           useMinimum ? -12.0f : 24.0f);
        setAllBandRangeParams (processor, true, useMinimum ? 0.0f : 30.0f);
        setParam (processor, ParamIDs::output, useMinimum ? -24.0f : 24.0f);

        TestHelpers::fillWithSine (buffer, 44100.0, 440.0, 0.8f);

        CHECK_NOTHROW (processor.processBlock (buffer, midi));
        CHECK (TestHelpers::allSamplesFinite (buffer));
    }
}

TEST_CASE ("Extreme upward ratio (0.2) with deep threshold and Range disabled produces no NaN/Inf", "[robustness]")
{
    // v0.3.0: the specific scenario that would blow up unclamped (see
    // KneeGainComputerTests.cpp's Range-clamp test) - deepest threshold,
    // most extreme upward ratio, Range explicitly left disabled, full-scale
    // input. A *fresh* sine is supplied every block (matching how a real
    // host actually calls processBlock() - always with a new slice of
    // program material, never the plugin's own prior output fed back in as
    // if it were new input), the same convention the "Rapid parameter
    // automation" test below uses. Deliberately reusing an unrefreshed
    // buffer across many calls instead would model a literal audio feedback
    // loop (the host routing this band's own output back into itself) -
    // for an upward (ratio < 1) band that is a genuine, expected positive-
    // feedback divergence (each pass's already-amplified output becomes the
    // next pass's input, which an upward transfer curve amplifies further
    // still), no different in kind from a delay-with-feedback-over-100% or
    // a self-oscillating resonant filter; not a property this per-block
    // static transfer curve is responsible for damping.
    TriptychAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    setAllBandParams (processor, -60.0f, 0.2f, 0.1f, 10.0f, 0.0f);
    setAllBandRangeParams (processor, false, 30.0f); // disabled - the sentinel path is what's under test
    setParam (processor, ParamIDs::output, 0.0f);

    juce::MidiBuffer midi;

    for (int i = 0; i < 8; ++i)
    {
        juce::AudioBuffer<float> buffer (2, 512);
        TestHelpers::fillWithSine (buffer, 48000.0, 1000.0, 1.0f);

        CHECK_NOTHROW (processor.processBlock (buffer, midi));
        CHECK (TestHelpers::allSamplesFinite (buffer));
    }
}

TEST_CASE ("Range enabled at its tightest (0 dB) and loosest (30 dB) settings produces no NaN/Inf", "[robustness]")
{
    TriptychAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    for (const auto rangeDb : { 0.0f, 30.0f })
    {
        setAllBandParams (processor, -40.0f, 0.3f, 1.0f, 50.0f, 6.0f);
        setAllBandRangeParams (processor, true, rangeDb);

        TestHelpers::fillWithSine (buffer, 48000.0, 1000.0, 0.9f);

        CHECK_NOTHROW (processor.processBlock (buffer, midi));
        CHECK (TestHelpers::allSamplesFinite (buffer));
    }
}

TEST_CASE ("Rapid parameter automation across many blocks produces no NaN/Inf", "[robustness]")
{
    TriptychAudioProcessor processor;
    processor.prepareToPlay (48000.0, 256);

    std::mt19937 rng (1234);
    std::uniform_real_distribution<float> unit (0.0f, 1.0f);

    juce::MidiBuffer midi;

    for (int block = 0; block < 100; ++block)
    {
        setParam (processor, ParamIDs::lowMidSplit, 40.0f + unit (rng) * 960.0f);
        setParam (processor, ParamIDs::midHighSplit, 400.0f + unit (rng) * 11600.0f);

        setAllBandParams (processor,
                           -60.0f + unit (rng) * 60.0f,
                           // v0.3.0: sweep the full 0.2-20 range, including
                           // upward (< 1.0) ratios.
                           0.2f + unit (rng) * 19.8f,
                           0.1f + unit (rng) * 99.9f,
                           10.0f + unit (rng) * 990.0f,
                           -12.0f + unit (rng) * 36.0f);
        setAllBandRangeParams (processor, unit (rng) > 0.5f, unit (rng) * 30.0f);
        setParam (processor, ParamIDs::output, -24.0f + unit (rng) * 48.0f);

        juce::AudioBuffer<float> buffer (2, 256);
        TestHelpers::fillWithSine (buffer, 48000.0, 200.0 + unit (rng) * 4000.0, 0.7f);

        CHECK_NOTHROW (processor.processBlock (buffer, midi));
        CHECK (TestHelpers::allSamplesFinite (buffer));
    }
}

TEST_CASE ("reset() followed by processBlock does not crash", "[robustness]")
{
    TriptychAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    setAllBandParams (processor, -18.0f, 4.0f, 10.0f, 100.0f, 0.0f);

    juce::AudioBuffer<float> buffer (2, 512);
    TestHelpers::fillWithSine (buffer, 48000.0, 1000.0, 0.6f);
    juce::MidiBuffer midi;

    processor.processBlock (buffer, midi);

    CHECK_NOTHROW (processor.reset());

    TestHelpers::fillWithSine (buffer, 48000.0, 1000.0, 0.6f);
    CHECK_NOTHROW (processor.processBlock (buffer, midi));
    CHECK (TestHelpers::allSamplesFinite (buffer));
}

TEST_CASE ("Block larger than prepareToPlay's declared size is handled defensively", "[robustness]")
{
    TriptychAudioProcessor processor;
    processor.prepareToPlay (48000.0, 128);

    setAllBandParams (processor, -18.0f, 4.0f, 10.0f, 100.0f, 0.0f);

    // Deliberately larger than the 128 declared to prepareToPlay - exercises
    // TriptychEngine::process()'s internal chunking of an oversized block
    // into <= prepared-capacity pieces (see EngineTests.cpp's dedicated
    // "fully processed, not dry-passthrough past the boundary" test for the
    // stronger property that every sample - not just the first 128 - is
    // actually run through the chain).
    juce::AudioBuffer<float> buffer (2, 4096);
    TestHelpers::fillWithSine (buffer, 48000.0, 1000.0, 0.7f);

    juce::MidiBuffer midi;
    CHECK_NOTHROW (processor.processBlock (buffer, midi));
    CHECK (TestHelpers::allSamplesFinite (buffer));
}

//==============================================================================
// v0.5.0 robustness (brief section 6, T14 and T15).

namespace
{
    // Drives every v0.5.0 feature at once: external sidechain, maximum
    // lookahead, RMS detection, VCA character, the steepest crossover, full
    // stereo link, gate shaping and a half-wet mix.
    void engageEveryV050Feature (TriptychAudioProcessor& processor)
    {
        const auto setChoice = [&] (const char* id, int index)
        {
            auto* parameter = processor.apvts.getParameter (id);
            REQUIRE (parameter != nullptr);
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (static_cast<float> (index)));
        };

        const auto setFloat = [&] (const char* id, float value)
        {
            auto* parameter = processor.apvts.getParameter (id);
            REQUIRE (parameter != nullptr);
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
        };

        setChoice (ParamIDs::scSource, 1);        // External
        setChoice (ParamIDs::crossoverSlope, 2);  // 48 dB/oct
        setChoice (ParamIDs::lookahead, 3);       // 5 ms
        setFloat (ParamIDs::mix, 50.0f);

        for (const auto* id : { ParamIDs::lowDetectorMode, ParamIDs::midDetectorMode, ParamIDs::highDetectorMode })
            setChoice (id, 1);                    // RMS

        for (const auto* id : { ParamIDs::lowCharacter, ParamIDs::midCharacter, ParamIDs::highCharacter })
            setChoice (id, 1);                    // VCA

        for (const auto* id : { ParamIDs::lowAutoRelease, ParamIDs::midAutoRelease, ParamIDs::highAutoRelease })
            setFloat (id, 1.0f);

        for (const auto* id : { ParamIDs::lowStereoLink, ParamIDs::midStereoLink, ParamIDs::highStereoLink })
            setFloat (id, 100.0f);

        for (const auto* id : { ParamIDs::lowGateEnabled, ParamIDs::midGateEnabled, ParamIDs::highGateEnabled })
            setFloat (id, 1.0f);

        for (const auto* id : { ParamIDs::lowGateHold, ParamIDs::midGateHold, ParamIDs::highGateHold })
            setFloat (id, 250.0f);

        for (const auto* id : { ParamIDs::lowGateHysteresis, ParamIDs::midGateHysteresis, ParamIDs::highGateHysteresis })
            setFloat (id, 8.0f);

        setFloat (ParamIDs::highLimiterEnabled, 1.0f);
    }

    // A processor with the sidechain bus genuinely enabled, so the buffer
    // handed to processBlock carries four channels.
    void enableSidechainBus (TriptychAudioProcessor& processor)
    {
        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (juce::AudioChannelSet::stereo());
        layout.inputBuses.add (juce::AudioChannelSet::stereo());
        layout.outputBuses.add (juce::AudioChannelSet::stereo());

        REQUIRE (processor.setBusesLayout (layout));
    }
}

// T14: no heap allocation on the audio thread, with every v0.5.0 feature
// engaged at once. v0.5.0 adds delay lines, key buffers and a whole second
// crossover pair to the signal path; all of them are sized in prepare(), and
// this is the gate that keeps it that way.
TEST_CASE ("T14: processBlock allocates nothing with the full v0.5.0 feature matrix engaged", "[robustness][allocation]")
{
    TriptychAudioProcessor processor;
    enableSidechainBus (processor);
    engageEveryV050Feature (processor);

    processor.prepareToPlay (48000.0, 512);

    // Let the AsyncUpdater-mediated lookahead handshake complete and the
    // engine reconfigure BEFORE the guard goes up - the reconfigure itself
    // runs on the audio thread but only ever after prepare has sized
    // everything, and the first post-change block is the one that applies it.
    juce::AudioBuffer<float> buffer (4, 512);
    juce::MidiBuffer midi;

    for (int warmup = 0; warmup < 8; ++warmup)
    {
        buffer.clear();
        processor.processBlock (buffer, midi);
        processor.handleUpdateNowIfNeeded();
    }

    REQUIRE (processor.getLatencySamples() > 0);

    juce::Random random (0x4110);

    for (int channel = 0; channel < 4; ++channel)
        for (int i = 0; i < 512; ++i)
            buffer.setSample (channel, i, 0.5f * (random.nextFloat() * 2.0f - 1.0f));

    {
        const TestAlloc::AllocationGuard guard;

        for (int blockIndex = 0; blockIndex < 32; ++blockIndex)
            processor.processBlock (buffer, midi);

        CHECK (guard.count() == 0);
    }

    CHECK (TestHelpers::allSamplesFinite (buffer));
}

// The allocation guard itself: T14 above (and every other AllocationGuard-
// backed test in this suite) is only meaningful if TestAlloc::AllocationGuard
// actually observes a real heap allocation while active, and stays silent
// otherwise. A naive self-test using a new-expression (e.g. `new float[64]`
// immediately followed by `delete[]`) is not sufficient: per [expr.new],
// a conforming compiler is permitted to elide a new-expression whose
// storage is never observably used, which would silently make this self-test
// (and, by extension, every guarded assertion in the suite) vacuous in an
// optimised build. Using ::operator new directly plus a volatile write to
// the returned storage forces the allocation to actually happen and be
// observed - the same pattern sibling plugin Requiem uses
// (tests/EngineTests.cpp, "6.12 The allocation guard itself works").
TEST_CASE ("The allocation guard itself works", "[robustness][allocation]")
{
    {
        const TestAlloc::AllocationGuard guard;

        auto* deliberate = static_cast<float*> (::operator new (64 * sizeof (float)));
        *static_cast<volatile float*> (deliberate) = 1.0f;
        ::operator delete (deliberate);

        CHECK (guard.count() > 0);
    }

    {
        const TestAlloc::AllocationGuard guard;

        volatile auto sum = 0.0f;
        for (int i = 0; i < 1000; ++i)
            sum = sum + static_cast<float> (i);

        CHECK (guard.count() == 0);
    }
}

// T15: NaN, Inf and denormal input with every new parameter at an extreme
// must not produce non-finite output, and the engine must recover once the
// input becomes sane again.
TEST_CASE ("T15: extreme v0.5.0 parameter settings survive NaN/Inf/denormal input", "[robustness][nan]")
{
    for (const auto lookaheadChoice : { 0, 3 })
    {
        for (const auto slopeChoice : { 0, 2 })
        {
            TriptychAudioProcessor processor;
            enableSidechainBus (processor);
            engageEveryV050Feature (processor);

            const auto setChoice = [&] (const char* id, int index)
            {
                auto* parameter = processor.apvts.getParameter (id);
                REQUIRE (parameter != nullptr);
                parameter->setValueNotifyingHost (parameter->convertTo0to1 (static_cast<float> (index)));
            };

            setChoice (ParamIDs::lookahead, lookaheadChoice);
            setChoice (ParamIDs::crossoverSlope, slopeChoice);
            setChoice (ParamIDs::scListen, 2); // audition the Mid key as well

            processor.prepareToPlay (48000.0, 256);

            juce::AudioBuffer<float> buffer (4, 256);
            juce::MidiBuffer midi;

            // A block of pathological values.
            for (int channel = 0; channel < 4; ++channel)
                for (int i = 0; i < 256; ++i)
                {
                    const auto pattern = i % 4;
                    buffer.setSample (channel, i, pattern == 0 ? std::numeric_limits<float>::quiet_NaN()
                                                                : pattern == 1 ? std::numeric_limits<float>::infinity()
                                                                                : pattern == 2 ? -std::numeric_limits<float>::infinity()
                                                                                                : 1.0e-40f);
                }

            CHECK_NOTHROW (processor.processBlock (buffer, midi));
            processor.handleUpdateNowIfNeeded();

            CHECK (TestHelpers::allSamplesFinite (buffer));

            // Recovery without reset(): a non-finite sample must not latch.
            juce::Random random (0x1EEE);

            for (int blockIndex = 0; blockIndex < 12; ++blockIndex)
            {
                for (int channel = 0; channel < 4; ++channel)
                    for (int i = 0; i < 256; ++i)
                        buffer.setSample (channel, i, 0.3f * (random.nextFloat() * 2.0f - 1.0f));

                CHECK_NOTHROW (processor.processBlock (buffer, midi));
                processor.handleUpdateNowIfNeeded();

                INFO ("lookaheadChoice=" << lookaheadChoice << " slopeChoice=" << slopeChoice
                      << " blockIndex=" << blockIndex);
                CHECK (TestHelpers::allSamplesFinite (buffer));
            }
        }
    }
}

// =========================================================================
// Fleet audit class 2b (issue #43): the decaying-tail denormal guard.
//
// The fleet ships with JUCE_DSP_ENABLE_SNAP_TO_ZERO=0 and relies wholly on
// the juce::ScopedNoDenormals held across processBlock() for its denormal
// discipline. That flag also silenced the per-block snapToZero() pass
// inside the two juce::dsp classes carrying this plugin's recursive state:
// LinkwitzRileyFilter (both crossovers, per band and channel) and
// BallisticsFilter (each band's compressor envelope). This test is what
// proves the FTZ path covers them: a loud burst charges every crossover,
// envelope, lookahead line and the high-band limiter, then digital silence
// must leave
//   (a) no subnormal output samples (FP_ZERO/FP_NORMAL only) - guaranteed
//       while the ScopedNoDenormals holds, tripped on every platform the
//       moment anyone drops it or adds a path outside its scope;
//   (b) an exact-zero rest - a state parked on a small-but-normal rounding
//       fixed point (the Miserere#46 failure class: an HPF-like TDF2
//       state resting at ~1e-34 on x86, sustained indefinitely) fails
//       this even with FTZ on. The +12 dB per-band makeup keeps any such
//       parked crossover state amplified into visibility, and the gates
//       stay OFF precisely so nothing attenuates the observable rest
//       (their BallisticsFilter states are the same class the compressors
//       already exercise);
//   (c) silent blocks no dearer than busy blocks - the audible symptom of
//       denormal grinding on Intel is a plugin that slows down exactly
//       when the track goes quiet. Both timed loops share one body, so
//       the ratio isolates DSP cost. The 10x bound derives from the
//       failure mode (Intel's subnormal microcode assist costs 10-100x
//       per op), not from noise: scheduler jitter on a mean over ~840
//       blocks stays within a few tens of percent.
TEST_CASE ("After a loud burst, a silent tail decays to exact-zero rest with no denormal residue",
           "[robustness][denormal]")
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    TriptychAudioProcessor processor;

    // All three bands compressing hard with makeup high (amplifies any
    // parked upstream state), lookahead and the high-band limiter engaged,
    // mix fully wet.
    setAllBandParams (processor, -45.0f, 8.0f, 5.0f, 200.0f, 12.0f);
    setParam (processor, ParamIDs::lookahead, 1.0f);
    setParam (processor, ParamIDs::highLimiterEnabled, 1.0f);
    setParam (processor, ParamIDs::highLimiterThreshold, -12.0f);
    setParam (processor, ParamIDs::mix, 100.0f);

    processor.prepareToPlay (sampleRate, blockSize);

    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;

    constexpr auto blocksPerSecond = static_cast<int> (sampleRate) / blockSize;

    // Two seconds of hot programme, timing the second second with the same
    // loop body as the silent loop below.
    for (int block = 0; block < blocksPerSecond; ++block)
    {
        TestHelpers::fillWithSine (buffer, sampleRate, 110.0, 0.9f,
                                   static_cast<juce::int64> (block) * blockSize);
        processor.processBlock (buffer, midi);
    }

    const auto busyStart = juce::Time::getHighResolutionTicks();

    for (int block = 0; block < blocksPerSecond; ++block)
    {
        TestHelpers::fillWithSine (buffer, sampleRate, 110.0, 0.9f,
                                   static_cast<juce::int64> (block) * blockSize);
        processor.processBlock (buffer, midi);
        REQUIRE (TestHelpers::allSamplesFinite (buffer));
    }

    const auto busyTicks = juce::Time::getHighResolutionTicks() - busyStart;

    // Ten seconds of digital silence. The first two seconds legitimately
    // carry the crossover ring-out, the envelopes' release, the lookahead
    // line draining and the engine's one-second rest-flush dwell (see
    // TriptychEngine.h); after that, any surviving non-zero sample is a
    // parked state.
    constexpr int silentBlocks = 10 * blocksPerSecond;

    float worstTail = 0.0f;
    int subnormalSamples = 0;

    const auto silentStart = juce::Time::getHighResolutionTicks();

    for (int block = 0; block < silentBlocks; ++block)
    {
        buffer.clear();
        processor.processBlock (buffer, midi);
        REQUIRE (TestHelpers::allSamplesFinite (buffer));

        // The subnormal census runs from the FIRST silent block: with
        // FTZ/DAZ engaged no output sample can ever classify as subnormal,
        // while without it the decaying tail itself sweeps through the
        // subnormal range on its way down and trips this on every
        // platform. worstTail, by contrast, only counts after the
        // legitimate ring-out window.
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* data = buffer.getReadPointer (channel);

            for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            {
                const auto classification = std::fpclassify (data[sample]);

                if (classification != FP_ZERO && classification != FP_NORMAL)
                    ++subnormalSamples;
            }
        }

        if (block < 2 * blocksPerSecond)
            continue;

        worstTail = juce::jmax (worstTail, TestHelpers::peakAbsolute (buffer));
    }

    const auto silentTicks = juce::Time::getHighResolutionTicks() - silentStart;

    INFO ("worst tail after 2 s of silence = " << worstTail
          << ", subnormal samples = " << subnormalSamples);

    // (a) FTZ discipline covers the whole output path.
    CHECK (subnormalSamples == 0);

    // (b) True rest - measured at exactly zero on both arm64 (native) and
    // x86_64 (Rosetta 2, SSE mul/add rounding like the Windows leg).
    CHECK (worstTail == 0.0f);

    // (c) Silence must not cost more than programme (derivation above).
    const auto busyPerBlock = static_cast<double> (busyTicks) / blocksPerSecond;
    const auto silentPerBlock = static_cast<double> (silentTicks) / silentBlocks;

    INFO ("silent block cost " << silentPerBlock << " ticks vs busy " << busyPerBlock);
    CHECK (silentPerBlock <= busyPerBlock * 10.0);

    // And the engine wakes up cleanly (a few blocks: the lookahead delay
    // and the envelopes need a moment before output is fully back).
    for (int block = 0; block < 8; ++block)
    {
        TestHelpers::fillWithSine (buffer, sampleRate, 110.0, 0.9f,
                                   static_cast<juce::int64> (block) * blockSize);
        processor.processBlock (buffer, midi);
        REQUIRE (TestHelpers::allSamplesFinite (buffer));
    }

    CHECK (TestHelpers::peakAbsolute (buffer) > 1.0e-3f);
}

// =========================================================================
// Issue #59: one NaN/Inf sample, or an overflowing block, must not latch in
// the crossover, detector or ballistics state. Unlike a host transport
// restart, nothing here calls reset().
namespace
{
    enum class Poison { none, mainNonFinite, sidechainNonFinite, mainOverflow };

    struct PoisonRun
    {
        bool everyBlockFinite = true;
        double finalRms = 0.0;
        float finalMidReductionDb = 0.0f;
    };

    PoisonRun runPoisonScenario (Poison poison, bool externalKey)
    {
        constexpr auto sampleRate = 48000.0;
        constexpr int blockSize = 512;
        constexpr int poisonBlock = 5;
        constexpr int numBlocks = 80;

        TriptychAudioProcessor processor;
        enableSidechainBus (processor);

        const auto set = [&processor] (const char* id, float value)
        {
            auto* parameter = processor.apvts.getParameter (id);
            REQUIRE (parameter != nullptr);
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
        };

        // Only the Mid band compresses.
        set (ParamIDs::lowRatio, 1.0f);
        set (ParamIDs::highRatio, 1.0f);
        set (ParamIDs::midThreshold, -40.0f);
        set (ParamIDs::midRatio, 8.0f);
        set (ParamIDs::scSource, externalKey ? 1.0f : 0.0f);

        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> buffer (4, blockSize);
        juce::MidiBuffer midi;
        PoisonRun result;

        for (int blockIndex = 0; blockIndex < numBlocks; ++blockIndex)
        {
            const auto offset = static_cast<juce::int64> (blockIndex) * blockSize;
            juce::AudioBuffer<float> main (buffer.getArrayOfWritePointers(), 2, blockSize);
            juce::AudioBuffer<float> key (buffer.getArrayOfWritePointers() + 2, 2, blockSize);
            TestHelpers::fillWithSine (main, sampleRate, 1000.0, 0.5f, offset);
            TestHelpers::fillWithSine (key, sampleRate, 1000.0, 0.8f, offset);

            if (blockIndex == poisonBlock && poison != Poison::none)
            {
                auto& victim = poison == Poison::sidechainNonFinite ? key : main;

                for (int channel = 0; channel < 2; ++channel)
                {
                    if (poison == Poison::mainOverflow)
                    {
                        for (int i = 0; i < blockSize; ++i)
                            victim.setSample (channel, i, (i % 2 == 0 ? 1.0f : -1.0f) * std::numeric_limits<float>::max());
                    }
                    else
                    {
                        victim.setSample (channel, 10, std::numeric_limits<float>::quiet_NaN());
                        victim.setSample (channel, 20, std::numeric_limits<float>::infinity());
                        victim.setSample (channel, 30, -std::numeric_limits<float>::infinity());
                    }
                }
            }

            processor.processBlock (buffer, midi);

            if (! TestHelpers::allSamplesFinite (main))
                result.everyBlockFinite = false;

            if (blockIndex == numBlocks - 1)
                result.finalRms = TestHelpers::rms (main);
        }

        result.finalMidReductionDb = processor.getGainReductionMeter().mid.loadCompressorDb();
        return result;
    }
}

TEST_CASE ("Non-finite or overflowing input does not latch; no reset() needed (issue #59)", "[robustness][nan][regression]")
{
    struct Scenario { Poison poison; bool externalKey; const char* name; };

    for (const auto& scenario : { Scenario { Poison::mainNonFinite, false, "main input, internal key" },
                                  Scenario { Poison::mainNonFinite, true, "main input, external key" },
                                  Scenario { Poison::sidechainNonFinite, true, "sidechain bus" },
                                  Scenario { Poison::mainOverflow, false, "overflowing main input" } })
    {
        INFO (scenario.name);

        const auto reference = runPoisonScenario (Poison::none, scenario.externalKey);
        const auto poisoned = runPoisonScenario (scenario.poison, scenario.externalKey);

        // The reference compresses, so the comparisons below are not vacuous.
        REQUIRE (reference.finalMidReductionDb < -3.0f);

        CHECK (poisoned.everyBlockFinite);
        CHECK (std::abs (juce::Decibels::gainToDecibels (poisoned.finalRms) - juce::Decibels::gainToDecibels (reference.finalRms)) <= 1.0);
        CHECK (std::abs (poisoned.finalMidReductionDb - reference.finalMidReductionDb) <= 1.0f);
    }
}

TEST_CASE ("A NaN split or mix value is ignored by the engine", "[robustness][nan]")
{
    for (const auto* id : { ParamIDs::lowMidSplit, ParamIDs::midHighSplit, ParamIDs::mix })
    {
        INFO (id);

        TriptychAudioProcessor processor;
        processor.prepareToPlay (48000.0, 512);

        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (std::numeric_limits<float>::quiet_NaN());

        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;

        for (int blockIndex = 0; blockIndex < 8; ++blockIndex)
        {
            TestHelpers::fillWithSine (buffer, 48000.0, 1000.0, 0.5f, static_cast<juce::int64> (blockIndex) * 512);
            processor.processBlock (buffer, midi);
            CHECK (TestHelpers::allSamplesFinite (buffer));
        }

        CHECK (TestHelpers::rms (buffer) > 0.01);
    }
}
