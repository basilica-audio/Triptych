#include "PluginProcessor.h"
#include "dsp/TriptychEngine.h"
#include "params/ParameterIds.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

namespace
{
    // Drives the Lookahead choice parameter to one of its four options and
    // lets the AsyncUpdater-mediated latency handshake settle. The processor
    // deliberately refuses to reconfigure until the host has been told about
    // the new latency on the message thread (see
    // TriptychAudioProcessor::processBlock), so a test has to pump the
    // message queue between blocks - exactly what a host does.
    void selectLookahead (TriptychAudioProcessor& processor, int choiceIndex, double sampleRate, int blockSize)
    {
        auto* parameter = processor.apvts.getParameter (ParamIDs::lookahead);
        REQUIRE (parameter != nullptr);

        parameter->setValueNotifyingHost (parameter->convertTo0to1 (static_cast<float> (choiceIndex)));

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;

        // Three rounds is more than enough: one block publishes the request,
        // the message-thread dispatch reports it, the next block applies it.
        for (int round = 0; round < 3; ++round)
        {
            buffer.clear();
            processor.processBlock (buffer, midi);

            // Stand in for the host's message loop: the processor only
            // reconfigures once setLatencySamples() has actually run.
            processor.handleUpdateNowIfNeeded();
        }

        juce::ignoreUnused (sampleRate);
    }

    int expectedLatencySamples (int choiceIndex, double sampleRate)
    {
        return static_cast<int> (std::lround (static_cast<double> (TriptychAudioProcessor::lookaheadSecondsForChoice (choiceIndex)) * sampleRate));
    }
}

// The v0.1-v0.4 invariant, deliberately retained rather than weakened: with
// Lookahead at its default Off, both the LR crossovers (minimum-phase IIR)
// and the causal, ballistics-driven gain computers add zero latency, so
// Triptych still reports exactly 0 samples. Every session saved before
// v0.5.0 has Lookahead Off (the parameter did not exist), so every one of
// them keeps its zero-latency behaviour.
TEST_CASE ("getLatencySamples() reports zero latency at the default Lookahead Off, before and after prepareToPlay", "[latency]")
{
    TriptychAudioProcessor processor;

    CHECK (processor.getLatencySamples() == 0);

    processor.prepareToPlay (48000.0, 512);

    CHECK (processor.getLatencySamples() == 0);
    CHECK (processor.getLatencySamples() == 0);
}

TEST_CASE ("Latency stays zero across sample-rate and block-size changes while Lookahead is Off", "[latency]")
{
    TriptychAudioProcessor processor;

    processor.prepareToPlay (44100.0, 256);
    CHECK (processor.getLatencySamples() == 0);

    processor.prepareToPlay (96000.0, 1024);
    CHECK (processor.getLatencySamples() == 0);

    processor.prepareToPlay (192000.0, 32);
    CHECK (processor.getLatencySamples() == 0);
}

// T12: with lookahead engaged the reported latency is exactly
// round (lookaheadSeconds * fs) - an integer by construction, because hosts
// only accept whole samples of delay compensation.
TEST_CASE ("T12: reported latency equals the exact lookahead sample count at every rate", "[latency][lookahead]")
{
    for (const auto sampleRate : { 44100.0, 48000.0, 96000.0 })
    {
        TriptychAudioProcessor processor;
        processor.prepareToPlay (sampleRate, 512);

        REQUIRE (processor.getLatencySamples() == 0);

        for (int choice = 1; choice <= 3; ++choice)
        {
            selectLookahead (processor, choice, sampleRate, 512);

            const auto expected = expectedLatencySamples (choice, sampleRate);

            CHECK (expected > 0);
            CHECK (processor.getLatencySamples() == expected);
        }

        // Back to Off restores the zero-latency invariant exactly.
        selectLookahead (processor, 0, sampleRate, 512);
        CHECK (processor.getLatencySamples() == 0);
    }
}

// T12 (continued): the reported latency is a property of the lookahead choice
// and the sample rate only - never of the host's block size.
TEST_CASE ("T12: reported latency is stable across block sizes", "[latency][lookahead]")
{
    constexpr auto sampleRate = 48000.0;

    for (const auto blockSize : { 1, 64, 513, 4096 })
    {
        TriptychAudioProcessor processor;
        processor.prepareToPlay (sampleRate, blockSize);

        selectLookahead (processor, 2, sampleRate, blockSize);

        CHECK (processor.getLatencySamples() == expectedLatencySamples (2, sampleRate));
    }
}

// The engine's own accessor tracks the same value, so an engine driven
// directly by a test (rather than through the processor) reports honestly too.
TEST_CASE ("TriptychEngine::getLatencySamples() follows the configured lookahead", "[latency][lookahead]")
{
    TriptychEngine engine;

    juce::dsp::ProcessSpec spec;
    spec.sampleRate = 48000.0;
    spec.maximumBlockSize = 512;
    spec.numChannels = 2;

    engine.prepare (spec);
    CHECK (engine.getLatencySamples() == 0);

    engine.setLookaheadSamples (144);
    CHECK (engine.getLatencySamples() == 144);

    engine.setLookaheadSamples (0);
    CHECK (engine.getLatencySamples() == 0);
}

// Issue #60 / TRIPTYCH-02: Off -> 3 ms -> Off inside the async window. The
// request for 3 ms is published, the parameter returns to Off before the
// handler runs, the handler then reports 3 ms to the host. The engine must
// not stay at 0 while the host compensates 3 ms: the processor has to
// reconcile and report 0 again.
TEST_CASE ("Latency handshake reconciles Off -> 3 ms -> Off inside the async window", "[latency][lookahead][threading]")
{
    constexpr auto sampleRate = 48000.0;
    constexpr int blockSize = 256;

    TriptychAudioProcessor processor;
    processor.prepareToPlay (sampleRate, blockSize);
    REQUIRE (processor.getLatencySamples() == 0);

    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;

    auto* parameter = processor.apvts.getParameter (ParamIDs::lookahead);
    REQUIRE (parameter != nullptr);

    parameter->setValueNotifyingHost (parameter->convertTo0to1 (2.0f)); // 3 ms
    buffer.clear();
    processor.processBlock (buffer, midi); // publishes the request, async update pending

    parameter->setValueNotifyingHost (parameter->convertTo0to1 (0.0f)); // back to Off
    processor.handleUpdateNowIfNeeded(); // handler reports the stale 3 ms to the host
    REQUIRE (processor.getLatencySamples() == expectedLatencySamples (2, sampleRate));

    for (int round = 0; round < 3; ++round)
    {
        buffer.clear();
        processor.processBlock (buffer, midi);
        processor.handleUpdateNowIfNeeded();
    }

    REQUIRE (processor.getLatencySamples() == 0);
}

// A host may answer a latency change by re-preparing on the same thread.
TEST_CASE ("prepareToPlay from inside the latency notification does not deadlock", "[latency][lookahead][threading]")
{
    struct ReprepareListener final : juce::AudioProcessorListener
    {
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}

        void audioProcessorChanged (juce::AudioProcessor* changed, const ChangeDetails& details) override
        {
            if (details.latencyChanged && calls == 0)
            {
                ++calls;
                changed->prepareToPlay (48000.0, 512);
            }
        }

        int calls = 0;
    };

    TriptychAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    ReprepareListener listener;
    processor.addListener (&listener);
    selectLookahead (processor, 2, 48000.0, 512);
    processor.removeListener (&listener);

    CHECK (listener.calls == 1);
    CHECK (processor.getLatencySamples() == expectedLatencySamples (2, 48000.0));
}

TEST_CASE ("processBlockBypassed delays the dry signal by the reported latency", "[latency][lookahead][bypass]")
{
    constexpr int blockSize = 512;

    for (const auto choice : { 0, 2 })
    {
        INFO ("lookaheadChoice=" << choice);

        TriptychAudioProcessor processor;
        auto* parameter = processor.apvts.getParameter (ParamIDs::lookahead);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (static_cast<float> (choice)));
        processor.prepareToPlay (48000.0, blockSize);

        const auto latency = processor.getLatencySamples();
        REQUIRE (latency == expectedLatencySamples (choice, 48000.0));

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;

        buffer.clear();
        buffer.setSample (0, 10, 1.0f);
        processor.processBlockBypassed (buffer, midi);

        for (int i = 0; i < blockSize; ++i)
            CHECK (buffer.getSample (0, i) == (i == 10 + latency ? 1.0f : 0.0f));
    }
}

TEST_CASE ("Engaging bypass keeps the audio already in flight", "[latency][lookahead][bypass]")
{
    constexpr int blockSize = 512;

    TriptychAudioProcessor processor;
    auto* parameter = processor.apvts.getParameter (ParamIDs::lookahead);
    parameter->setValueNotifyingHost (parameter->convertTo0to1 (2.0f));
    processor.prepareToPlay (48000.0, blockSize);

    const auto latency = processor.getLatencySamples();
    REQUIRE (latency > 12);

    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;

    buffer.clear();
    buffer.setSample (0, blockSize - 12, 0.25f);
    processor.processBlock (buffer, midi);

    buffer.clear();
    processor.processBlockBypassed (buffer, midi);

    CHECK (buffer.getSample (0, latency - 12) == 0.25f);
}
