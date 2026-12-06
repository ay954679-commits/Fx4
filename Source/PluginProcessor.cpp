#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>

namespace
{
struct BusBuilder final : public juce::AudioProcessor
{
    static BusesProperties create16x16()
    {
        BusesProperties props;
        for (int i = 0; i < AeroSphereElementGraph16Processor::kRealChannels; ++i)
        {
            props.addBus(true,
                         "In " + juce::String(i + 1),
                         juce::AudioChannelSet::discreteChannels(1),
                         true);
        }
        for (int i = 0; i < AeroSphereElementGraph16Processor::kRealChannels; ++i)
        {
            props.addBus(false,
                         "Out " + juce::String(i + 1),
                         juce::AudioChannelSet::discreteChannels(1),
                         true);
        }
        return props;
    }

    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    const juce::String getName() const override { return {}; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}
};
} // namespace

AeroSphereElementGraph16Processor::AeroSphereElementGraph16Processor()
    : AudioProcessor(BusBuilder::create16x16()),
      apvts(*this, nullptr, "AEROSPHERE_ELEMENT_GRAPH_16X16_STATE", createParameterLayout())
{
    formatManager.addDefaultFormats();
    initializeDome16();

    for (int c = 0; c < kRealChannels; ++c)
    {
        chEngines[static_cast<size_t>(c)].reset();
        inputPeaks[static_cast<size_t>(c)].store(0.0f);
        outputPeaks[static_cast<size_t>(c)].store(0.0f);
    }

    customVst3Paths.add("C:\\Program Files\\Common Files\\VST3");
    customVst3Paths.add("C:\\Program Files\\VST3");

    azimuthParam   = apvts.getRawParameterValue("azimuth_deg");
    elevationParam = apvts.getRawParameterValue("elevation_deg");
    activeChParam  = apvts.getRawParameterValue("active_channels");
    spreadParam    = apvts.getRawParameterValue("dome_spread");

    initDefaultGraph();
}

AeroSphereElementGraph16Processor::~AeroSphereElementGraph16Processor()
{
    const juce::ScopedLock sl(graphLock);
    for (auto& n : nodes)
    {
        if (n != nullptr)
        {
            n->vst3Window.reset();
            n->vst3Editor.reset();
            if (n->vst3Instance != nullptr)
                n->vst3Instance->releaseResources();
        }
    }
    nodes.clear();
    cables.clear();
}

int AeroSphereElementGraph16Processor::layoutToChannels(ChannelLayoutMode mode) noexcept
{
    switch (mode)
    {
        case ChannelLayoutMode::Mono:        return 1;
        case ChannelLayoutMode::Stereo:      return 2;
        case ChannelLayoutMode::Quad:        return 4;
        case ChannelLayoutMode::Surround51:  return 6;
        case ChannelLayoutMode::Surround71:  return 8;
        case ChannelLayoutMode::Surround714: return 12;
        case ChannelLayoutMode::Surround916: return 16;
        default:                             return 16;
    }
}

juce::String AeroSphereElementGraph16Processor::layoutToName(ChannelLayoutMode mode)
{
    switch (mode)
    {
        case ChannelLayoutMode::Mono:        return "Mono (1-Ch)";
        case ChannelLayoutMode::Stereo:      return "Stereo (2-Ch)";
        case ChannelLayoutMode::Quad:        return "Quad (4-Ch)";
        case ChannelLayoutMode::Surround51:  return "5.1 (6-Ch)";
        case ChannelLayoutMode::Surround71:  return "7.1 (8-Ch)";
        case ChannelLayoutMode::Surround714: return "7.1.4 (12-Ch)";
        case ChannelLayoutMode::Surround916: return "9.1.6 (16-Ch)";
        default:                             return "9.1.6 (16-Ch)";
    }
}

void AeroSphereElementGraph16Processor::initDefaultGraph()
{
    const juce::ScopedLock sl(graphLock);
    nodes.clear();
    cables.clear();
    nextNodeId = 1;

    auto nIn = std::make_shared<GraphNode>();
    nIn->id = nextNodeId++;
    nIn->type = NodeType::AudioIn;
    nIn->name = "Audio In";
    nIn->vendor = "16 Real Inputs";
    nIn->numAudioIns = 0;
    nIn->numAudioOuts = graphAudioInsCount;
    nIn->layoutMode = ChannelLayoutMode::Surround916;
    nIn->posX = 0.25f;
    nIn->posY = 0.28f;

    auto nOut = std::make_shared<GraphNode>();
    nOut->id = nextNodeId++;
    nOut->type = NodeType::AudioOut;
    nOut->name = "Audio Out";
    nOut->vendor = "16 Real Outputs";
    nOut->numAudioIns = graphAudioOutsCount;
    nOut->numAudioOuts = 0;
    nOut->layoutMode = ChannelLayoutMode::Surround916;
    nOut->posX = 0.72f;
    nOut->posY = 0.62f;

    const int idIn = nIn->id;
    const int idOut = nOut->id;

    nodes.push_back(std::move(nIn));
    nodes.push_back(std::move(nOut));

    for (int ch = 0; ch < kRealChannels; ++ch)
        cables.push_back({ idIn, ch, idOut, ch });
}

juce::StringArray AeroSphereElementGraph16Processor::getVst3SearchPaths() const
{
    juce::StringArray paths;
    for (int i = 0; i < formatManager.getNumFormats(); ++i)
    {
        auto* fmt = formatManager.getFormat(i);
        if (fmt != nullptr && fmt->getName().containsIgnoreCase("VST3"))
        {
            const auto defSearch = fmt->getDefaultLocationsToSearch();
            for (int j = 0; j < defSearch.getNumPaths(); ++j)
            {
                const auto p = defSearch[j].getFullPathName();
                if (!paths.contains(p))
                    paths.add(p);
            }
        }
    }

    for (const auto& p : customVst3Paths)
    {
        if (p.isNotEmpty() && !paths.contains(p))
            paths.add(p);
    }

    return paths;
}

void AeroSphereElementGraph16Processor::addCustomVst3Path(const juce::String& folderPath)
{
    const auto trimmed = folderPath.trim();
    if (trimmed.isNotEmpty() && !customVst3Paths.contains(trimmed))
        customVst3Paths.add(trimmed);
}

void AeroSphereElementGraph16Processor::scanSystemVst3Plugins()
{
    scannedVst3s.clear();

    const auto allPaths = getVst3SearchPaths();
    juce::FileSearchPath searchPath;
    for (const auto& p : allPaths)
    {
        const juce::File f(p);
        if (f.exists())
            searchPath.add(f);
    }

    for (int i = 0; i < formatManager.getNumFormats(); ++i)
    {
        auto* fmt = formatManager.getFormat(i);
        if (fmt != nullptr && fmt->getName().containsIgnoreCase("VST3"))
        {
            juce::PluginDirectoryScanner scanner(knownPlugins, *fmt, searchPath, true, juce::File());
            juce::String pluginBeingScanned;
            while (scanner.scanNextFile(true, pluginBeingScanned)) {}
        }
    }

    for (const auto& desc : knownPlugins.getTypes())
    {
        if (desc.pluginFormatName.containsIgnoreCase("VST3"))
            scannedVst3s.add(new juce::PluginDescription(desc));
    }
}

void AeroSphereElementGraph16Processor::applyLayoutToHostedInstance(GraphNode& node, int numCh)
{
    if (node.vst3Instance == nullptr)
        return;

    auto layout = node.vst3Instance->getBusesLayout();
    juce::AudioChannelSet targetSet;

    if (numCh <= 1)
        targetSet = juce::AudioChannelSet::mono();
    else if (numCh == 2)
        targetSet = juce::AudioChannelSet::stereo();
    else if (numCh == 4)
        targetSet = juce::AudioChannelSet::quadraphonic();
    else if (numCh == 6)
        targetSet = juce::AudioChannelSet::create5point1();
    else if (numCh == 8)
        targetSet = juce::AudioChannelSet::create7point1();
    else if (numCh == 12)
        targetSet = juce::AudioChannelSet::create7point1point4();
    else
        targetSet = juce::AudioChannelSet::discreteChannels(juce::jlimit(1, kRealChannels, numCh));

    for (int b = 0; b < layout.inputBuses.size(); ++b)
        layout.inputBuses.getReference(b) = targetSet;
    for (int b = 0; b < layout.outputBuses.size(); ++b)
        layout.outputBuses.getReference(b) = targetSet;

    if (!node.vst3Instance->setBusesLayout(layout))
    {
        auto fallback = node.vst3Instance->getBusesLayout();
        const auto disc = juce::AudioChannelSet::discreteChannels(juce::jlimit(1, kRealChannels, numCh));
        for (int b = 0; b < fallback.inputBuses.size(); ++b)
            fallback.inputBuses.getReference(b) = disc;
        for (int b = 0; b < fallback.outputBuses.size(); ++b)
            fallback.outputBuses.getReference(b) = disc;
        node.vst3Instance->setBusesLayout(fallback);
    }

    node.vst3Instance->prepareToPlay(fs, blockSize);
    node.numAudioIns = juce::jlimit(1, kRealChannels, juce::jmax(numCh, node.vst3Instance->getTotalNumInputChannels()));
    node.numAudioOuts = juce::jlimit(1, kRealChannels, juce::jmax(numCh, node.vst3Instance->getTotalNumOutputChannels()));
}

bool AeroSphereElementGraph16Processor::addVst3NodeToGraph(const juce::PluginDescription& desc,
                                                          float xNorm, float yNorm, juce::String& errOut)
{
    juce::String errorMessage;
    auto instance = formatManager.createPluginInstance(desc, fs, blockSize, errorMessage);
    if (instance == nullptr)
    {
        errOut = "Failed to load VST3 (" + desc.name + "): " + errorMessage;
        return false;
    }

    const juce::ScopedLock sl(graphLock);
    if (static_cast<int>(nodes.size()) >= kMaxGraphNodes)
    {
        errOut = "Maximum graph nodes reached.";
        return false;
    }

    auto node = std::make_shared<GraphNode>();
    node->id = nextNodeId++;
    node->type = NodeType::HostedVst3;
    node->name = desc.name;
    node->vendor = desc.manufacturerName.isNotEmpty() ? desc.manufacturerName : "VST3";
    node->filePath = desc.fileOrIdentifier;
    node->layoutMode = ChannelLayoutMode::Surround916;
    node->posX = juce::jlimit(0.12f, 0.88f, xNorm);
    node->posY = juce::jlimit(0.15f, 0.85f, yNorm);
    node->vst3Instance = std::move(instance);

    applyLayoutToHostedInstance(*node, layoutToChannels(node->layoutMode));

    nodes.push_back(std::move(node));
    return true;
}

bool AeroSphereElementGraph16Processor::addVst3FileToGraph(const juce::File& vst3File,
                                                        float xNorm, float yNorm, juce::String& errOut)
{
    if (!vst3File.exists())
    {
        errOut = "Selected .vst3 file does not exist.";
        return false;
    }

    if (vst3File.getParentDirectory().getFullPathName().isNotEmpty())
        addCustomVst3Path(vst3File.getParentDirectory().getFullPathName());

    juce::OwnedArray<juce::PluginDescription> found;
    for (int i = 0; i < formatManager.getNumFormats(); ++i)
    {
        auto* fmt = formatManager.getFormat(i);
        if (fmt != nullptr && fmt->getName().containsIgnoreCase("VST3"))
            fmt->findAllTypesForFile(found, vst3File.getFullPathName());
    }

    if (found.isEmpty())
    {
        errOut = "No valid VST3 plugin found in file.";
        return false;
    }

    return addVst3NodeToGraph(*found.getFirst(), xNorm, yNorm, errOut);
}

void AeroSphereElementGraph16Processor::addSpatial16DNodeToGraph(float xNorm, float yNorm)
{
    const juce::ScopedLock sl(graphLock);
    if (static_cast<int>(nodes.size()) >= kMaxGraphNodes)
        return;

    auto node = std::make_shared<GraphNode>();
    node->id = nextNodeId++;
    node->type = NodeType::Spatial16D;
    node->name = "16D Spatial";
    node->vendor = "16D Out";
    node->layoutMode = ChannelLayoutMode::Surround916;
    node->numAudioIns = graphAudioInsCount;
    node->numAudioOuts = 16;
    node->posX = juce::jlimit(0.12f, 0.88f, xNorm);
    node->posY = juce::jlimit(0.15f, 0.85f, yNorm);
    nodes.push_back(std::move(node));
}

void AeroSphereElementGraph16Processor::setNodeChannelLayout(int nodeId, ChannelLayoutMode mode)
{
    const juce::ScopedLock sl(graphLock);
    const int ch = layoutToChannels(mode);
    for (auto& n : nodes)
    {
        if (n != nullptr && n->id == nodeId)
        {
            n->layoutMode = mode;
            if (n->type == NodeType::AudioIn)
            {
                graphAudioInsCount = ch;
                n->numAudioOuts = ch;
            }
            else if (n->type == NodeType::AudioOut)
            {
                graphAudioOutsCount = ch;
                n->numAudioIns = ch;
            }
            else if (n->type == NodeType::Spatial16D)
            {
                n->numAudioIns = ch;
                n->numAudioOuts = 16;
            }
            else if (n->type == NodeType::HostedVst3)
            {
                applyLayoutToHostedInstance(*n, ch);
            }
            break;
        }
    }
    autoRouteGraph();
}

void AeroSphereElementGraph16Processor::removeNode(int nodeId)
{
    const juce::ScopedLock sl(graphLock);
    for (auto it = nodes.begin(); it != nodes.end(); ++it)
    {
        if ((*it) != nullptr && (*it)->id == nodeId)
        {
            (*it)->vst3Window.reset();
            (*it)->vst3Editor.reset();
            if ((*it)->vst3Instance != nullptr)
                (*it)->vst3Instance->releaseResources();

            nodes.erase(it);
            break;
        }
    }

    cables.erase(std::remove_if(cables.begin(), cables.end(),
                               [nodeId](const PatchCable& c) { return c.srcNodeId == nodeId || c.dstNodeId == nodeId; }),
                 cables.end());
}

void AeroSphereElementGraph16Processor::openVst3EditorWindow(int nodeId)
{
    const juce::ScopedLock sl(graphLock);
    for (auto& n : nodes)
    {
        if (n != nullptr && n->id == nodeId && n->type == NodeType::HostedVst3 && n->vst3Instance != nullptr)
        {
            if (n->vst3Window != nullptr)
            {
                n->vst3Window->setVisible(true);
                n->vst3Window->toFront(true);
                return;
            }

            auto* ed = n->vst3Instance->createEditorIfNeeded();
            if (ed == nullptr)
                return;

            struct HostedWindow final : public juce::DocumentWindow
            {
                HostedWindow(const juce::String& title, juce::Component* contentComp)
                    : juce::DocumentWindow(title,
                                           juce::Desktop::getInstance().getDefaultLookAndFeel()
                                               .findColour(juce::ResizableWindow::backgroundColourId),
                                           juce::DocumentWindow::closeButton)
                {
                    setUsingNativeTitleBar(true);
                    setContentOwned(contentComp, true);
                    centreWithSize(getWidth(), getHeight());
                    setVisible(true);
                }

                void closeButtonPressed() override
                {
                    setVisible(false);
                }
            };

            n->vst3Editor.reset(ed);
            n->vst3Window = std::make_unique<HostedWindow>(n->name + " (VST3)", n->vst3Editor.get());
            return;
        }
    }
}

void AeroSphereElementGraph16Processor::connectPins(int srcNodeId, int srcPin, int dstNodeId, int dstPin)
{
    if (srcNodeId == dstNodeId)
        return;

    const juce::ScopedLock sl(graphLock);
    cables.erase(std::remove_if(cables.begin(), cables.end(),
                               [dstNodeId, dstPin](const PatchCable& c) { return c.dstNodeId == dstNodeId && c.dstPin == dstPin; }),
                 cables.end());

    cables.push_back({ srcNodeId, srcPin, dstNodeId, dstPin });
}

void AeroSphereElementGraph16Processor::autoRouteGraph()
{
    const juce::ScopedLock sl(graphLock);
    cables.clear();

    int inId = -1, outId = -1;
    std::vector<std::shared_ptr<GraphNode>> fxNodes;

    for (const auto& n : nodes)
    {
        if (n == nullptr) continue;
        if (n->type == NodeType::AudioIn) inId = n->id;
        else if (n->type == NodeType::AudioOut) outId = n->id;
        else fxNodes.push_back(n);
    }

    if (inId < 0 || outId < 0)
        return;

    const int chCount = juce::jlimit(1, kRealChannels, graphAudioOutsCount);

    if (fxNodes.empty())
    {
        for (int ch = 0; ch < chCount; ++ch)
            cables.push_back({ inId, ch, outId, ch });
        return;
    }

    for (int ch = 0; ch < chCount; ++ch)
    {
        const int fIns = juce::jmax(1, fxNodes.front()->numAudioIns);
        cables.push_back({ inId, ch % juce::jmax(1, graphAudioInsCount), fxNodes.front()->id, ch % fIns });
    }

    for (size_t i = 0; i + 1 < fxNodes.size(); ++i)
    {
        const int srcOuts = juce::jmax(1, fxNodes[i]->numAudioOuts);
        const int dstIns  = juce::jmax(1, fxNodes[i + 1]->numAudioIns);
        for (int ch = 0; ch < chCount; ++ch)
            cables.push_back({ fxNodes[i]->id, ch % srcOuts, fxNodes[i + 1]->id, ch % dstIns });
    }

    const int lastOuts = juce::jmax(1, fxNodes.back()->numAudioOuts);
    for (int ch = 0; ch < chCount; ++ch)
        cables.push_back({ fxNodes.back()->id, ch % lastOuts, outId, ch });
}

void AeroSphereElementGraph16Processor::gatherNodesLayout()
{
    const juce::ScopedLock sl(graphLock);
    if (nodes.empty()) return;

    int fxIndex = 0;
    int fxTotal = 0;
    for (const auto& n : nodes)
        if (n != nullptr && n->type != NodeType::AudioIn && n->type != NodeType::AudioOut)
            ++fxTotal;

    for (auto& n : nodes)
    {
        if (n == nullptr) continue;
        if (n->type == NodeType::AudioIn) { n->posX = 0.25f; n->posY = 0.28f; }
        else if (n->type == NodeType::AudioOut) { n->posX = 0.72f; n->posY = 0.62f; }
        else
        {
            const float t = static_cast<float>(fxIndex + 1) / static_cast<float>(fxTotal + 1);
            n->posX = 0.28f + 0.44f * t;
            n->posY = 0.45f;
            ++fxIndex;
        }
    }
}

void AeroSphereElementGraph16Processor::syncHostedPluginAzimuth(float newAzimuthDeg)
{
    const float normAz = juce::jlimit(0.0f, 1.0f, (newAzimuthDeg + 180.0f) / 360.0f);
    const juce::ScopedLock sl(graphLock);
    for (auto& n : nodes)
    {
        if (n == nullptr || n->type != NodeType::HostedVst3 || n->vst3Instance == nullptr)
            continue;

        const auto& params = n->vst3Instance->getParameters();
        for (auto* p : params)
        {
            if (p != nullptr && p->getName(64).containsIgnoreCase("azimuth"))
            {
                if (std::abs(p->getValue() - normAz) > 0.0005f)
                    p->setValueNotifyingHost(normAz);
            }
        }
    }
}

void AeroSphereElementGraph16Processor::initializeDome16() noexcept
{
    for (int i = 0; i < kRealChannels; ++i)
    {
        const float az = static_cast<float>(i) * (360.0f / static_cast<float>(kRealChannels)) - 180.0f;
        const float el = (i >= 12) ? 42.0f : ((i >= 8) ? 18.0f : 0.0f);
        dome16[static_cast<size_t>(i)] = sphericalToCartesian(az, el);
    }
}

AeroSphereElementGraph16Processor::Vec3 AeroSphereElementGraph16Processor::sphericalToCartesian(float azDeg, float elDeg) noexcept
{
    const float azRad = azDeg * static_cast<float>(M_PI) / 180.0f;
    const float elRad = elDeg * static_cast<float>(M_PI) / 180.0f;
    const float cosEl = std::cos(elRad);
    return {
        cosEl * std::sin(azRad),
        cosEl * std::cos(azRad),
        std::sin(elRad)
    };
}

juce::AudioProcessorValueTreeState::ParameterLayout AeroSphereElementGraph16Processor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "azimuth_deg", 1 }, "Azimuth",
        juce::NormalisableRange<float>(-180.0f, 180.0f, 0.1f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "elevation_deg", 1 }, "Elevation",
        juce::NormalisableRange<float>(-90.0f, 90.0f, 0.5f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "active_channels", 1 }, "Active Channels",
        1, 16, 16));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "dome_spread", 1 }, "16D Spread",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.5f), 100.0f));

    return { params.begin(), params.end() };
}

float AeroSphereElementGraph16Processor::readFractionalRing(
    const std::array<float, kDelayLineLen>& ring, int writeIdx, float delaySamples) noexcept
{
    const float d = juce::jlimit(0.0f, static_cast<float>(kDelayLineLen - 4), delaySamples);
    const float rPos = static_cast<float>(writeIdx) - d;
    int i0 = static_cast<int>(std::floor(rPos));
    const float frac = rPos - static_cast<float>(i0);
    i0 = ((i0 % kDelayLineLen) + kDelayLineLen) % kDelayLineLen;
    const int i1 = (i0 + 1) % kDelayLineLen;

    return ring[static_cast<size_t>(i0)] * (1.0f - frac)
         + ring[static_cast<size_t>(i1)] * frac;
}

float AeroSphereElementGraph16Processor::sanitize(float x) noexcept
{
    if (!std::isfinite(x))
        return 0.0f;
    return juce::jlimit(-1.0f, 1.0f, x);
}

void AeroSphereElementGraph16Processor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    fs = (sampleRate > 1000.0) ? sampleRate : 48000.0;
    blockSize = (samplesPerBlock > 0) ? samplesPerBlock : 512;

    scratchA.setSize(kRealChannels, blockSize, false, true, true);
    smAzimuthDeg = (azimuthParam != nullptr) ? azimuthParam->load() : 0.0f;
    smElevationDeg = (elevationParam != nullptr) ? elevationParam->load() : 0.0f;

    for (int c = 0; c < kRealChannels; ++c)
        chEngines[static_cast<size_t>(c)].reset();

    const juce::ScopedLock sl(graphLock);
    for (auto& n : nodes)
    {
        if (n != nullptr && n->vst3Instance != nullptr)
            n->vst3Instance->prepareToPlay(fs, blockSize);
    }
}

void AeroSphereElementGraph16Processor::releaseResources()
{
    const juce::ScopedLock sl(graphLock);
    for (auto& n : nodes)
    {
        if (n != nullptr && n->vst3Instance != nullptr)
            n->vst3Instance->releaseResources();
    }
}

bool AeroSphereElementGraph16Processor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    int totalIn = 0;
    int totalOut = 0;
    for (const auto& b : layouts.inputBuses)
        totalIn += b.size();
    for (const auto& b : layouts.outputBuses)
        totalOut += b.size();

    return totalIn >= 1 && totalIn <= kRealChannels && totalOut >= 1 && totalOut <= kRealChannels;
}

void AeroSphereElementGraph16Processor::renderSpatial16DBuffer(juce::AudioBuffer<float>& ioBuffer, int numSamples, int activeCh)
{
    const float targetAz = (azimuthParam != nullptr) ? azimuthParam->load() : 0.0f;
    const float targetEl = (elevationParam != nullptr) ? elevationParam->load() : 0.0f;
    const float spread = ((spreadParam != nullptr) ? spreadParam->load() : 100.0f) * 0.01f;

    std::vector<std::vector<float>> origIn(
        static_cast<size_t>(kRealChannels),
        std::vector<float>(static_cast<size_t>(numSamples), 0.0f));

    for (int ch = 0; ch < kRealChannels; ++ch)
        std::copy_n(ioBuffer.getReadPointer(ch), numSamples, origIn[static_cast<size_t>(ch)].begin());

    const float smoothAlpha = static_cast<float>(1.0 - std::exp(-2.0 * M_PI * 45.0 / fs));
    const float lpAlpha = static_cast<float>(1.0 - std::exp(-2.0 * M_PI * 14500.0 / fs));

    for (int i = 0; i < numSamples; ++i)
    {
        smAzimuthDeg += smoothAlpha * (targetAz - smAzimuthDeg);
        smElevationDeg += smoothAlpha * (targetEl - smElevationDeg);

        const Vec3 srcPos = sphericalToCartesian(smAzimuthDeg, smElevationDeg);

        for (int ch = 0; ch < kRealChannels; ++ch)
        {
            float* outPtr = ioBuffer.getWritePointer(ch);
            if (ch >= activeCh)
            {
                outPtr[i] = 0.0f;
                continue;
            }

            const float chAngleOffset = (static_cast<float>(ch) / static_cast<float>(juce::jmax(1, activeCh))) * 360.0f * spread;
            const Vec3 nodePos = sphericalToCartesian(smAzimuthDeg + chAngleOffset, smElevationDeg);
            const float dot = juce::jlimit(-1.0f, 1.0f, srcPos.x * nodePos.x + srcPos.y * nodePos.y + srcPos.z * nodePos.z);
            const float gain = 0.55f + 0.65f * std::pow(0.5f * (dot + 1.0f), 1.2f);
            const float delayMs = (1.0f - 0.5f * (dot + 1.0f)) * 1.4f;
            const float delaySamp = delayMs * 0.001f * static_cast<float>(fs);

            auto& eng = chEngines[static_cast<size_t>(ch)];
            eng.ring[static_cast<size_t>(eng.writeIdx)] = origIn[static_cast<size_t>(ch % kRealChannels)][static_cast<size_t>(i)];
            const float delayed = readFractionalRing(eng.ring, eng.writeIdx, delaySamp);
            eng.writeIdx = (eng.writeIdx + 1) % kDelayLineLen;

            eng.curGain += smoothAlpha * (gain - eng.curGain);
            eng.curDelaySamp += smoothAlpha * (delaySamp - eng.curDelaySamp);
            eng.lpState += lpAlpha * (delayed - eng.lpState);

            outPtr[i] = sanitize(eng.lpState * eng.curGain);
        }
    }
}

void AeroSphereElementGraph16Processor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    const int totalIn = getTotalNumInputChannels();
    const int totalOut = getTotalNumOutputChannels();
    const int numSamples = buffer.getNumSamples();
    if (numSamples == 0 || totalIn == 0 || totalOut == 0)
        return;

    if (azimuthParam != nullptr)
    {
        const float curAz = azimuthParam->load();
        if (std::abs(curAz - lastSyncedAzimuth) > 0.05f)
        {
            lastSyncedAzimuth = curAz;
            syncHostedPluginAzimuth(curAz);
        }
    }

    if (scratchA.getNumChannels() < kRealChannels || scratchA.getNumSamples() < numSamples)
        scratchA.setSize(kRealChannels, numSamples, false, true, true);

    scratchA.clear();
    const int activeIns = juce::jlimit(1, kRealChannels, graphAudioInsCount);
    for (int ch = 0; ch < kRealChannels; ++ch)
    {
        float inPeak = 0.0f;
        if (audioInputsEnabled && ch < activeIns)
        {
            const int hostSrc = ch % totalIn;
            scratchA.copyFrom(ch, 0, buffer, hostSrc, 0, numSamples);
            inPeak = buffer.getMagnitude(hostSrc, 0, numSamples);
        }
        inputPeaks[static_cast<size_t>(ch)].store(inPeak);
    }

    const juce::ScopedLock sl(graphLock);
    for (auto& node : nodes)
    {
        if (node == nullptr || node->bypassed)
            continue;

        if (node->type == NodeType::Spatial16D)
        {
            const int chMode = layoutToChannels(node->layoutMode);
            renderSpatial16DBuffer(scratchA, numSamples, juce::jmax(16, chMode));
        }
        else if (node->type == NodeType::HostedVst3 && node->vst3Instance != nullptr)
        {
            const int modeCh = layoutToChannels(node->layoutMode);
            const int instIn = juce::jmax(1, node->vst3Instance->getTotalNumInputChannels());
            const int instOut = juce::jmax(1, node->vst3Instance->getTotalNumOutputChannels());
            const int procCh = juce::jlimit(1, kRealChannels, juce::jmax(modeCh, juce::jmax(instIn, instOut)));

            juce::AudioBuffer<float> nodeBuf(procCh, numSamples);
            nodeBuf.clear();
            for (int c = 0; c < procCh; ++c)
                nodeBuf.copyFrom(c, 0, scratchA, c % kRealChannels, 0, numSamples);

            scratchMidi = midi;
            node->vst3Instance->processBlock(nodeBuf, scratchMidi);

            const auto& params = node->vst3Instance->getParameters();
            for (auto* p : params)
            {
                if (p != nullptr && p->getName(64).containsIgnoreCase("azimuth"))
                {
                    const float deg = p->getValue() * 360.0f - 180.0f;
                    if (azimuthParam != nullptr && std::abs(azimuthParam->load() - deg) > 0.2f)
                    {
                        if (auto* ap = dynamic_cast<juce::AudioParameterFloat*>(apvts.getParameter("azimuth_deg")))
                            *ap = deg;
                        lastSyncedAzimuth = deg;
                    }
                    break;
                }
            }

            for (int c = 0; c < kRealChannels; ++c)
                scratchA.copyFrom(c, 0, nodeBuf, c % procCh, 0, numSamples);
        }
    }

    buffer.clear();
    const int activeOuts = juce::jlimit(1, kRealChannels, graphAudioOutsCount);
    for (int ch = 0; ch < totalOut; ++ch)
    {
        float outPeak = 0.0f;
        if (audioOutputsEnabled && ch < activeOuts)
        {
            buffer.copyFrom(ch, 0, scratchA, ch % kRealChannels, 0, numSamples);
            outPeak = buffer.getMagnitude(ch, 0, numSamples);
        }
        if (ch < kRealChannels)
            outputPeaks[static_cast<size_t>(ch)].store(outPeak);
    }
}

juce::AudioProcessorEditor* AeroSphereElementGraph16Processor::createEditor()
{
    return new AeroSphereElementGraph16Editor(*this);
}

void AeroSphereElementGraph16Processor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty("graphName", graphName, nullptr);
    state.setProperty("graphAudioIns", graphAudioInsCount, nullptr);
    state.setProperty("graphAudioOuts", graphAudioOutsCount, nullptr);
    state.setProperty("vst3Paths", customVst3Paths.joinIntoString(";"), nullptr);
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    copyXmlToBinary(*xml, destData);
}

void AeroSphereElementGraph16Processor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState(getXmlFromBinary(data, sizeInBytes));
    if (xmlState != nullptr && xmlState->hasTagName(apvts.state.getType()))
    {
        auto vt = juce::ValueTree::fromXml(*xmlState);
        graphName = vt.getProperty("graphName", "Graph 1").toString();
        graphAudioInsCount = juce::jlimit(1, kRealChannels, static_cast<int>(vt.getProperty("graphAudioIns", 16)));
        graphAudioOutsCount = juce::jlimit(1, kRealChannels, static_cast<int>(vt.getProperty("graphAudioOuts", 16)));
        const auto pathsStr = vt.getProperty("vst3Paths", "").toString();
        if (pathsStr.isNotEmpty())
            customVst3Paths = juce::StringArray::fromTokens(pathsStr, ";", "");
        apvts.replaceState(vt);
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AeroSphereElementGraph16Processor();
}
