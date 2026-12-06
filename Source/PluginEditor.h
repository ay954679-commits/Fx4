#pragma once

#include <JuceHeader.h>
#include "PluginProcessor.h"
#include <memory>

class AeroSphereElementGraph16Editor : public juce::AudioProcessorEditor,
                                        private juce::Timer
{
public:
    explicit AeroSphereElementGraph16Editor(AeroSphereElementGraph16Processor&);
    ~AeroSphereElementGraph16Editor() override = default;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    void openGraphContextMenu(juce::Point<int> screenPos);
    void openNodeSettingsMenu(int nodeId, juce::Point<int> screenPos);
    void openVst3PathManagerDialog();

    juce::Rectangle<int> getNodeBounds(const AeroSphereElementGraph16Processor::GraphNode& n) const;
    juce::Rectangle<int> getCanvasBounds() const;
    juce::Rectangle<int> getRemoveBtnBounds(const juce::Rectangle<int>& nodeBounds) const;
    juce::Rectangle<int> getGearBtnBounds(const juce::Rectangle<int>& nodeBounds) const;

    AeroSphereElementGraph16Processor& audioProcessor;

    juce::ComboBox renderModeBox;
    juce::ComboBox velCurveBox;
    juce::ComboBox midiChanBox;
    juce::ComboBox programBox;

    juce::TextButton mapHotKeyBtn { "Map" };
    juce::TextButton clearHotKeyBtn { "Clear" };
    juce::TextButton addAudioInBtn { "+" };
    juce::TextButton subAudioInBtn { "-" };
    juce::TextButton addAudioOutBtn { "+" };
    juce::TextButton subAudioOutBtn { "-" };
    juce::TextButton addMidiInBtn { "+" };
    juce::TextButton subMidiInBtn { "-" };
    juce::TextButton addMidiOutBtn { "+" };
    juce::TextButton subMidiOutBtn { "-" };

    juce::Slider azimuthSlider;
    juce::Label azimuthLabel { {}, "Azimuth Auto" };

    juce::TextButton viewBtn { "view" };
    juce::TextButton vstPathBtn { "VST3 Path" };

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> azimuthAttach;
    std::unique_ptr<juce::FileChooser> fileChooser;
    std::unique_ptr<juce::Component> activePathDialog;

    int draggedNodeId = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AeroSphereElementGraph16Editor)
};
