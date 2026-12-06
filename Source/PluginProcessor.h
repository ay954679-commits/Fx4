#pragma once

#include <JuceHeader.h>
#include <array>
#include <vector>
#include <memory>
#include <cmath>
#include <atomic>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

class AeroSphereElementGraph16Processor : public juce::AudioProcessor
{
public:
    static constexpr int kMaxChannels = 32;
    static constexpr int kRealChannels = 16;
    static constexpr int kDelayLineLen = 32768;
    static constexpr int kMaxGraphNodes = 24;

    enum class NodeType
    {
        AudioIn,
        AudioOut,
        Spatial16D,
        HostedVst3
    };

    enum class ChannelLayoutMode
    {
        Mono = 1,
        Stereo = 2,
        Quad = 4,
        Surround51 = 6,
        Surround71 = 8,
        Surround714 = 12,
        Surround916 = 16
    };

    struct GraphNode
    {
        int id = 0;
        NodeType type = NodeType::AudioIn;
        juce::String name;
        juce::String vendor;
        juce::String filePath;
        int numAudioIns = 16;
        int numAudioOuts = 16;
        ChannelLayoutMode layoutMode = ChannelLayoutMode::Surround916;
        float posX = 0.25f;
        float posY = 0.28f;
        bool bypassed = false;
        std::unique_ptr<juce::AudioPluginInstance> vst3Instance;
        std::unique_ptr<juce::AudioProcessorEditor> vst3Editor;
        std::unique_ptr<juce::DocumentWindow> vst3Window;
    };

    struct PatchCable
    {
        int srcNodeId = -1;
        int srcPin = 0;
        int dstNodeId = -1;
        int dstPin = 0;
    };

    struct Vec3
    {
        float x = 0.0f;
        float y = 1.0f;
        float z = 0.0f;
    };

    struct SpatialChEngine
    {
        std::array<float, kDelayLineLen> ring {};
        int writeIdx = 0;
        float lpState = 0.0f;
        float curGain = 1.0f;
        float curDelaySamp = 0.0f;

        void reset() noexcept
        {
            ring.fill(0.0f);
            writeIdx = 0;
            lpState = 0.0f;
            curGain = 1.0f;
            curDelaySamp = 0.0f;
        }
    };

    AeroSphereElementGraph16Processor();
    ~AeroSphereElementGraph16Processor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

   #ifndef JucePlugin_PreferredChannelConfigurations
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
   #endif

    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 1.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    static int layoutToChannels(ChannelLayoutMode mode) noexcept;
    static juce::String layoutToName(ChannelLayoutMode mode);

    juce::StringArray getVst3SearchPaths() const;
    void addCustomVst3Path(const juce::String& folderPath);
    void scanSystemVst3Plugins();
    const juce::OwnedArray<juce::PluginDescription>& getScannedVst3List() const noexcept { return scannedVst3s; }

    bool addVst3NodeToGraph(const juce::PluginDescription& desc, float xNorm, float yNorm, juce::String& errOut);
    bool addVst3FileToGraph(const juce::File& vst3File, float xNorm, float yNorm, juce::String& errOut);
    void addSpatial16DNodeToGraph(float xNorm, float yNorm);
    void setNodeChannelLayout(int nodeId, ChannelLayoutMode mode);
    void removeNode(int nodeId);
    void openVst3EditorWindow(int nodeId);
    void connectPins(int srcNodeId, int srcPin, int dstNodeId, int dstPin);
    void autoRouteGraph();
    void gatherNodesLayout();

    void syncHostedPluginAzimuth(float newAzimuthDeg);

    float getInputPeak(int ch) const noexcept
    {
        if (ch < 0 || ch >= kRealChannels) return 0.0f;
        return inputPeaks[static_cast<size_t>(ch)].load();
    }

    float getOutputPeak(int ch) const noexcept
    {
        if (ch < 0 || ch >= kRealChannels) return 0.0f;
        return outputPeaks[static_cast<size_t>(ch)].load();
    }

    bool audioInputsEnabled = true;
    bool audioOutputsEnabled = true;
    bool midiInputEnabled = true;
    bool midiOutputEnabled = true;
    int graphAudioInsCount = 16;
    int graphAudioOutsCount = 16;
    int graphMidiInsCount = 1;
    int graphMidiOutsCount = 1;
    juce::String graphName = "Graph 1";

    juce::CriticalSection graphLock;
    std::vector<std::shared_ptr<GraphNode>> nodes;
    std::vector<PatchCable> cables;
    juce::StringArray customVst3Paths;

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    static BusesProperties makeReal16x16Buses();
    static Vec3 sphericalToCartesian(float azDeg, float elDeg) noexcept;
    static float readFractionalRing(const std::array<float, kDelayLineLen>& ring, int writeIdx, float delaySamples) noexcept;
    static float sanitize(float x) noexcept;

    void initDefaultGraph();
    void initializeDome16() noexcept;
    void applyLayoutToHostedInstance(GraphNode& node, int numCh);
    void renderSpatial16DBuffer(juce::AudioBuffer<float>& ioBuffer, int numSamples, int activeCh);

    juce::AudioPluginFormatManager formatManager;
    juce::OwnedArray<juce::PluginDescription> scannedVst3s;
    juce::KnownPluginList knownPlugins;

    std::array<Vec3, kRealChannels> dome16 {};
    std::array<SpatialChEngine, kRealChannels> chEngines;
    std::array<std::atomic<float>, kRealChannels> inputPeaks {};
    std::array<std::atomic<float>, kRealChannels> outputPeaks {};

    std::atomic<float>* azimuthParam = nullptr;
    std::atomic<float>* elevationParam = nullptr;
    std::atomic<float>* activeChParam = nullptr;
    std::atomic<float>* spreadParam = nullptr;

    double fs = 48000.0;
    int blockSize = 512;
    int nextNodeId = 1;
    float smAzimuthDeg = 0.0f;
    float smElevationDeg = 0.0f;
    float lastSyncedAzimuth = 9999.0f;

    juce::AudioBuffer<float> scratchA;
    juce::MidiBuffer scratchMidi;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AeroSphereElementGraph16Processor)
};
