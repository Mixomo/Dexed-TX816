/**
 *
 * Copyright (c) 2013-2018 Pascal Gauthier.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
 *
 */

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "GlobalEditor.h"
#include "ParamDialog.h"
#include "SysexComm.h"
#include "TuningShow.h"
#include "Dexed.h"
#include "math.h"
#include <fstream>
#include <memory>

#include "msfa/fm_op_kernel.h"

struct DexedAudioProcessorEditor::Tx816ControlsLookAndFeel : public LookAndFeel_V4 {
    Tx816ControlsLookAndFeel() {
        setColour(TextButton::buttonColourId, Colour(0xff202326));
        setColour(TextButton::buttonOnColourId, Colour(0xff3c3020));
        setColour(TextButton::textColourOffId, Colour(0xffe1dfd6));
        setColour(TextButton::textColourOnId, Colour(0xffff3535));
        setColour(ComboBox::backgroundColourId, Colour(0xff090b0c));
        setColour(ComboBox::outlineColourId, Colour(0xff4b5155));
        setColour(ComboBox::textColourId, Colour(0xffe1dfd6));
        setColour(Slider::trackColourId, Colour(0xff8f2f2f));
        setColour(Slider::thumbColourId, Colour(0xffff3535));
        setColour(Slider::textBoxTextColourId, Colour(0xffe1dfd6));
        setColour(Slider::textBoxBackgroundColourId, Colour(0xff080909));
        setColour(Slider::textBoxOutlineColourId, Colour(0xff4b5155));
        setColour(ToggleButton::textColourId, Colour(0xffe1dfd6));
        setColour(ToggleButton::tickColourId, Colour(0xffff3535));
    }

    void drawButtonBackground(Graphics& g, Button& button, const Colour&, bool over, bool down) override {
        auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
        Colour top = down ? Colour(0xff161819) : Colour(0xff303438);
        Colour bottom = down ? Colour(0xff2f1616) : Colour(0xff101213);
        if (over)
            top = top.brighter(0.18f);
        g.setGradientFill(ColourGradient(top, bounds.getTopLeft(), bottom, bounds.getBottomLeft(), false));
        g.fillRoundedRectangle(bounds, 4.0f);
        g.setColour(Colour(0xff6a7074));
        g.drawRoundedRectangle(bounds, 4.0f, 1.0f);
    }

    void drawLinearSlider(Graphics& g, int x, int y, int width, int height, float sliderPos,
                          float, float, const Slider::SliderStyle, Slider&) override {
        auto track = Rectangle<float>((float) x, (float) y + height * 0.45f, (float) width, 6.0f);
        g.setColour(Colour(0xff080909));
        g.fillRoundedRectangle(track, 3.0f);
        g.setColour(Colour(0xff8f2f2f));
        g.fillRoundedRectangle(track.withWidth(sliderPos - x), 3.0f);
        g.setColour(Colour(0xffff3535));
        g.fillRoundedRectangle(Rectangle<float>(sliderPos - 5.0f, (float) y + 3.0f, 10.0f, (float) height - 6.0f), 3.0f);
    }

    void drawToggleButton(Graphics& g, ToggleButton& button, bool over, bool down) override {
        drawButtonBackground(g, button, Colours::black, over, down);
        g.setColour(button.getToggleState() ? Colour(0xffff3535) : Colour(0xffb8b8b0));
        g.setFont(Font(12.0f, Font::bold));
        g.drawFittedText(button.getButtonText(), button.getLocalBounds().reduced(7, 2), Justification::centred, 1);
    }

    void drawButtonText(Graphics& g, TextButton& button, bool, bool) override {
        g.setColour(button.getToggleState() ? Colour(0xffff3535) : Colour(0xffe1dfd6));
        g.setFont(Font(12.0f, Font::bold));
        g.drawFittedText(button.getButtonText(), button.getLocalBounds().reduced(7, 2), Justification::centred, 1);
    }
};

struct DexedAudioProcessorEditor::Tx816ModulePanel : public Component {
    void paint(Graphics& g) override {
        auto bounds = getLocalBounds().toFloat();
        g.setGradientFill(ColourGradient(Colour(0xff272b2e), bounds.getTopLeft(),
                                         Colour(0xff101214), bounds.getBottomLeft(), false));
        g.fillRoundedRectangle(bounds, 6.0f);
        g.setColour(Colour(0xff050606));
        g.drawRoundedRectangle(bounds.reduced(1.0f), 6.0f, 2.0f);
        g.setColour(Colour(0x22000000));
        for (int y = 10; y < getHeight(); y += 7)
            g.drawHorizontalLine(y, 14.0f, (float) getWidth() - 14.0f);
        g.setColour(Colour(0x33ffffff));
        g.drawLine(16.0f, 44.0f, (float) getWidth() - 16.0f, 44.0f);
    }
};

struct Tx816HelpPanel : public Component
{
    explicit Tx816HelpPanel(const juce::String& body)
    {
        addAndMakeVisible(text);
        text.setMultiLine(true, true);
        text.setReadOnly(true);
        text.setScrollbarsShown(true);
        text.setText(body, false);
        text.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff17191b));
        text.setColour(juce::TextEditor::textColourId, juce::Colour(0xffe1dfd6));
        text.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff4b5155));
        text.setFont(juce::Font(14.0f));

        for (auto* link : { &dexedLink, &miniDexedLink, &msfaLink, &mixomoLink }) {
            addAndMakeVisible(link);
            link->setColour(juce::HyperlinkButton::textColourId, juce::Colour(0xff6dc8c1));
        }

        addAndMakeVisible(close);
        close.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff202326));
        close.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffe1dfd6));
        close.onClick = [this] {
            if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
                window->setVisible(false);
        };
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff101214));
        auto header = getLocalBounds().removeFromTop(44).toFloat();
        g.setGradientFill({ juce::Colour(0xff303235), header.getTopLeft(), juce::Colour(0xff17191b), header.getBottomLeft(), false });
        g.fillRect(header);
        g.setColour(juce::Colour(0xffd8d8d2));
        g.setFont(juce::Font(20.0f, juce::Font::bold));
        g.drawFittedText("Dexed TX816  HELP", header.toNearestInt().reduced(18, 0), juce::Justification::centredLeft, 1);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(18);
        area.removeFromTop(30);
        auto footer = area.removeFromBottom(66);
        auto links = footer.removeFromTop(26);
        dexedLink.setBounds(links.removeFromLeft(links.getWidth() / 4));
        miniDexedLink.setBounds(links.removeFromLeft(links.getWidth() / 3));
        msfaLink.setBounds(links.removeFromLeft(links.getWidth() / 2));
        mixomoLink.setBounds(links);
        close.setBounds(footer.removeFromBottom(28).withSizeKeepingCentre(110, 28));
        area.removeFromBottom(8);
        text.setBounds(area);
    }

private:
    juce::TextEditor text;
    juce::HyperlinkButton dexedLink { "Dexed", juce::URL("https://github.com/asb2m10/dexed") };
    juce::HyperlinkButton miniDexedLink { "MiniDexed", juce::URL("https://github.com/probonopd/MiniDexed") };
    juce::HyperlinkButton msfaLink { "msfa", juce::URL("https://github.com/google/music-synthesizer-for-android") };
    juce::HyperlinkButton mixomoLink { "Mixomo/Dexed-TX816", juce::URL("https://github.com/Mixomo/Dexed-TX816") };
    juce::TextButton close { "CLOSE" };
};

//==============================================================================
DexedAudioProcessorEditor::DexedAudioProcessorEditor (DexedAudioProcessor* ownerFilter)
    : AudioProcessorEditor (ownerFilter),
      midiKeyboard (ownerFilter->keyboardState, MidiKeyboardComponent::horizontalKeyboard),
      cartManager(this)
{
    processor = ownerFilter;

    setResizable(false, false);
    setExplicitFocusOrder(1);


    addAndMakeVisible(&frameComponent);
    lookAndFeel->setDefaultLookAndFeel(lookAndFeel);
    background = lookAndFeel->background;
    tx816ControlsLookAndFeel = std::make_unique<Tx816ControlsLookAndFeel>();

    frameComponent.addAndMakeVisible(tx816Rack);
    tx816Rack.setBounds(0, 0, WINDOW_SIZE_X, TX816_RACK_HEIGHT);
    tx816Rack.setState(&processor->tx816Rack);
    tx816Rack.setSlotSelectedCallback([this](int slot) {
        processor->setTx816SelectedSlot(slot);
        updateModuleControls();
    });
    tx816Rack.setSlotMuteCallback([this](int slot, bool muted) {
        processor->tx816Rack.setSlotMuted(slot, muted);
        processor->panic();
        tx816Rack.repaint();
    });
    tx816Rack.setSlotSoloCallback([this](int slot, bool soloed) {
        processor->tx816Rack.setSlotSoloed(slot, soloed);
        processor->panic();
        tx816Rack.repaint();
    });
    frameComponent.addAndMakeVisible(globalVolumeLabel);
    globalVolumeLabel.setText("GLOBAL VOL", dontSendNotification);
    globalVolumeLabel.setColour(Label::textColourId, Colour(0xffd8d8d2));
    globalVolumeLabel.setJustificationType(Justification::centred);

    frameComponent.addAndMakeVisible(globalVolumeSlider);
    globalVolumeSlider.setLookAndFeel(tx816ControlsLookAndFeel.get());
    globalVolumeSlider.setSliderStyle(Slider::LinearHorizontal);
    globalVolumeSlider.setTextBoxStyle(Slider::TextBoxRight, false, 58, 20);
    globalVolumeSlider.setRange(0.0, 1.5, 0.01);
    globalVolumeSlider.setValue(processor->tx816Rack.globalOutputLevel, dontSendNotification);
    globalVolumeSlider.addListener(this);

    frameComponent.addAndMakeVisible(globalLimiterButton);
    globalLimiterButton.setLookAndFeel(tx816ControlsLookAndFeel.get());
    globalLimiterButton.setButtonText("RACK LIMITER");
    globalLimiterButton.setToggleState(processor->tx816Rack.transparentLimiterEnabled, dontSendNotification);
    globalLimiterButton.addListener(this);

    moduleDropdown = std::make_unique<Tx816ModulePanel>();
    frameComponent.addAndMakeVisible(moduleDropdown.get());
    moduleDropdown->setName("TF1 Module Controls");
    moduleDropdown->setLookAndFeel(tx816ControlsLookAndFeel.get());

    auto addLabel = [this](Label& label, const String& text) {
        moduleDropdown->addAndMakeVisible(label);
        label.setText(text, dontSendNotification);
        label.setColour(Label::textColourId, Colour(0xffd8d8d2));
        label.setJustificationType(Justification::centredLeft);
    };

    addLabel(moduleTitleLabel, "TF1");
    moduleTitleLabel.setFont(Font(18.0f, Font::bold));
    addLabel(programLabel, "Program");
    addLabel(panLabel, "Pan");
    addLabel(tuneLabel, "Detune");
    addLabel(volumeLabel, "Volume");
    addLabel(cloneLabel, "Clone to");
    addLabel(modulePresetLabel, "TF1 preset");
    addLabel(uiScaleLabel, "SCALE");

    moduleDropdown->addAndMakeVisible(moduleProgram);
    moduleProgram.addListener(this);
    frameComponent.addAndMakeVisible(masterPresetLabel);
    masterPresetLabel.setText("RACK PRESET", dontSendNotification);
    masterPresetLabel.setColour(Label::textColourId, Colour(0xffd8d8d2));
    masterPresetLabel.setJustificationType(Justification::centredLeft);
    frameComponent.addAndMakeVisible(masterPreset);
    masterPreset.setLookAndFeel(tx816ControlsLookAndFeel.get());
    masterPreset.addListener(this);
    moduleDropdown->addAndMakeVisible(modulePreset);
    modulePreset.addListener(this);

    moduleDropdown->addAndMakeVisible(cloneTarget);
    for (int i = 0; i < Tx816RackState::numSlots; ++i)
        cloneTarget.addItem("TF1-" + String(i + 1), i + 1);
    moduleDropdown->addAndMakeVisible(uiScale);
    uiScale.setLookAndFeel(tx816ControlsLookAndFeel.get());
    for (const auto percent : { 70, 80, 90, 100, 110, 125 })
        uiScale.addItem(String(percent) + "%", percent);
    const int initialScalePercent = juce::jlimit(70, 125, juce::roundToInt(processor->getZoomFactor() * 100.0f));
    processor->setZoomFactor((float) initialScalePercent / 100.0f);
    uiScale.setSelectedId(initialScalePercent, dontSendNotification);
    uiScale.addListener(this);

    auto setupButton = [this](TextButton& button, const String& text) {
        moduleDropdown->addAndMakeVisible(button);
        button.setButtonText(text);
        button.setColour(TextButton::buttonColourId, Colour(0xff202326));
        button.addListener(this);
    };

    setupButton(loadModuleButton, "LOAD");
    setupButton(unloadModuleButton, "Unload");
    setupButton(cloneModuleButton, "Clone");
    setupButton(loadCartButton, "Load Cart");
    setupButton(globalStackButton, "UNISON STACK");
    setupButton(advancedButton, "Advanced Editor");
    setupButton(masterImportButton, "IMPORT");
    setupButton(masterExportButton, "EXPORT");
    setupButton(moduleImportButton, "IMPORT");
    setupButton(moduleExportButton, "EXPORT");
    setupButton(resetModuleButton, "RESET");
    setupButton(helpButton, "HELP");
    moduleDropdown->removeChildComponent(&masterImportButton);
    moduleDropdown->removeChildComponent(&masterExportButton);
    moduleDropdown->removeChildComponent(&helpButton);
    frameComponent.addAndMakeVisible(masterImportButton);
    frameComponent.addAndMakeVisible(masterExportButton);
    frameComponent.addAndMakeVisible(helpButton);
    masterImportButton.setLookAndFeel(tx816ControlsLookAndFeel.get());
    masterExportButton.setLookAndFeel(tx816ControlsLookAndFeel.get());
    helpButton.setLookAndFeel(tx816ControlsLookAndFeel.get());

    auto setupRackButton = [this](TextButton& button, const String& text) {
        frameComponent.addAndMakeVisible(button);
        button.setButtonText(text);
        button.setLookAndFeel(tx816ControlsLookAndFeel.get());
        button.setClickingTogglesState(true);
        button.addListener(this);
    };
    setupRackButton(rackReverbButton, "REVERB ALL");

    frameComponent.addAndMakeVisible(controlsVisibleButton);
    controlsVisibleButton.setButtonText("CONTROLS");
    controlsVisibleButton.setToggleState(true, dontSendNotification);
    controlsVisibleButton.setLookAndFeel(tx816ControlsLookAndFeel.get());
    controlsVisibleButton.addListener(this);
    frameComponent.addAndMakeVisible(keyboardVisibleButton);
    keyboardVisibleButton.setButtonText("KEYBOARD");
    keyboardVisibleButton.setToggleState(true, dontSendNotification);
    keyboardVisibleButton.setLookAndFeel(tx816ControlsLookAndFeel.get());
    keyboardVisibleButton.addListener(this);

    auto setupSlider = [this](Slider& slider, double min, double max, double interval, double value) {
        moduleDropdown->addAndMakeVisible(slider);
        slider.setSliderStyle(Slider::LinearHorizontal);
        slider.setTextBoxStyle(Slider::TextBoxRight, false, 72, 22);
        slider.setRange(min, max, interval);
        slider.setValue(value, dontSendNotification);
        slider.addListener(this);
    };

    setupSlider(panSlider, -1.0, 1.0, 0.01, 0.0);
    setupSlider(tuneSlider, -100.0, 100.0, 0.01, 0.0);
    setupSlider(volumeSlider, 0.0, 1.5, 0.01, 1.0);
    panSlider.setDoubleClickReturnValue(true, 0.0);
    tuneSlider.setDoubleClickReturnValue(true, 0.0);
    volumeSlider.setDoubleClickReturnValue(true, 1.0);
    panSlider.addMouseListener(this, false);
    tuneSlider.addMouseListener(this, false);
    volumeSlider.addMouseListener(this, false);

    // OPERATORS
    advancedPanel.addChildComponent(&(operators[0]));
    operators[0].bind(processor, 0);

    advancedPanel.addChildComponent(&(operators[1]));
    operators[1].bind(processor, 1);

    advancedPanel.addChildComponent(&(operators[2]));
    operators[2].bind(processor, 2);

    advancedPanel.addChildComponent(&(operators[3]));
    operators[3].bind(processor, 3);

    advancedPanel.addChildComponent(&(operators[4]));
    operators[4].bind(processor, 4);

    advancedPanel.addChildComponent(&(operators[5]));
    operators[5].bind(processor, 5);

    // add the midi keyboard component..
    frameComponent.addAndMakeVisible (&midiKeyboard);

    // The DX7 is a badass on the bass, keep it that way
    midiKeyboard.setLowestVisibleKey(24);
    midiKeyboard.setTitle("Keyboard keys");

    advancedPanel.addChildComponent(&global);
    global.bind(this);

    global.setMonoState(processor->isMonoMode());

    rebuildProgramCombobox();
    global.programs->addListener(this);

    frameComponent.addChildComponent(&cartManagerCover);
    cartManagerCover.addChildComponent(&cartManager);
    cartManager.setVisible(true);

    advancedPanel.setSize(880, ADVANCED_EDITOR_HEIGHT);

    resetSize();
    addKeyListener(this);
    updateUI();
    startTimer(100);
}

DexedAudioProcessorEditor::~DexedAudioProcessorEditor() {
    stopTimer();
    if (advancedEditorWindow != nullptr)
        advancedEditorWindow->clearContentComponent();
    if (dexedParameterDialog != nullptr)
        dexedParameterDialog->clearContentComponent();
    processor->unbindUI();
    moduleDropdown->setLookAndFeel(nullptr);
    masterPreset.setLookAndFeel(nullptr);
    masterImportButton.setLookAndFeel(nullptr);
    masterExportButton.setLookAndFeel(nullptr);
    uiScale.setLookAndFeel(nullptr);
    controlsVisibleButton.setLookAndFeel(nullptr);
    keyboardVisibleButton.setLookAndFeel(nullptr);
    rackReverbButton.setLookAndFeel(nullptr);
    helpButton.setLookAndFeel(nullptr);
    setLookAndFeel(nullptr);
    if (&LookAndFeel::getDefaultLookAndFeel() == static_cast<DXLookNFeel*> (lookAndFeel))
        LookAndFeel::setDefaultLookAndFeel(nullptr);
}

//==============================================================================
void DexedAudioProcessorEditor::paint (Graphics& g) {
    g.setColour(Colour(0xff0b0d0e));
    g.fillRect(getLocalBounds());
    g.setGradientFill(ColourGradient(Colour(0xff181b1d), 0.0f, 0.0f, Colour(0xff090a0b), 0.0f, (float) getHeight(), false));
    g.fillRect(getLocalBounds());
}

void DexedAudioProcessorEditor::resized() {
    if (moduleDropdown == nullptr)
        return;

    const float scale = juce::jlimit(0.70f, 1.25f, processor->getZoomFactor());
    const int logicalHeight = currentLogicalHeight();
    frameComponent.setTransform({});
    frameComponent.setBounds(0, 0, WINDOW_SIZE_X, logicalHeight);
    frameComponent.setTransform(AffineTransform::scale(scale));

    auto area = frameComponent.getLocalBounds().reduced(18, 16);
    auto rackArea = area.removeFromTop(jmin(TX816_RACK_HEIGHT, area.getHeight()));
    tx816Rack.setBounds(rackArea);

    auto masterControls = rackArea.reduced(34, 0).withWidth(250);
    masterPresetLabel.setBounds(masterControls.withY(rackArea.getY() + 140).withHeight(16));
    masterPreset.setBounds(masterControls.withY(rackArea.getY() + 156).withHeight(26));
    masterImportButton.setBounds(masterControls.withY(rackArea.getY() + 186).withWidth(120).withHeight(24));
    masterExportButton.setBounds(masterControls.withX(masterControls.getX() + 128).withY(rackArea.getY() + 186).withWidth(120).withHeight(24));
    globalVolumeLabel.setBounds(masterControls.withY(rackArea.getY() + 216).withHeight(16));
    globalVolumeSlider.setBounds(masterControls.withY(rackArea.getY() + 232).withHeight(22));
    globalLimiterButton.setBounds(masterControls.withY(rackArea.getY() + 260).withHeight(22));
    rackReverbButton.setBounds(masterControls.withY(rackArea.getY() + 284).withHeight(22));
    helpButton.setBounds(masterControls.withY(rackArea.getY() + 310).withWidth(78).withHeight(22));
    controlsVisibleButton.setBounds(masterControls.withX(masterControls.getX() + 86).withY(rackArea.getY() + 310).withWidth(78).withHeight(22));
    keyboardVisibleButton.setBounds(masterControls.withX(masterControls.getX() + 172).withY(rackArea.getY() + 310).withWidth(78).withHeight(22));

    if (showRackControls)
        moduleDropdown->setBounds(area.removeFromTop(TX816_DROPDOWN_HEIGHT).reduced(0, 14));
    moduleDropdown->setVisible(showRackControls);

    auto d = moduleDropdown->getLocalBounds().reduced(24, 18);
    auto top = d.removeFromTop(44);
    moduleTitleLabel.setBounds(top.removeFromLeft(230));
    loadModuleButton.setBounds(top.removeFromLeft(86).reduced(5, 4));
    unloadModuleButton.setBounds(top.removeFromLeft(90).reduced(5, 4));
    loadCartButton.setBounds(top.removeFromLeft(112).reduced(5, 4));
    globalStackButton.setBounds(top.removeFromLeft(140).reduced(5, 4));
    advancedButton.setBounds(top.removeFromLeft(150).reduced(5, 4));
    uiScaleLabel.setBounds(top.removeFromLeft(44));
    uiScale.setBounds(top.removeFromLeft(84).reduced(5, 4));

    auto presetRow = d.removeFromTop(44);
    modulePresetLabel.setBounds(presetRow.removeFromLeft(92));
    modulePreset.setBounds(presetRow.removeFromLeft(700).reduced(5, 4));
    moduleImportButton.setBounds(presetRow.removeFromLeft(110).reduced(5, 4));
    moduleExportButton.setBounds(presetRow.removeFromLeft(110).reduced(5, 4));

    auto row = d.removeFromTop(64).reduced(0, 8);
    programLabel.setBounds(row.removeFromLeft(64));
    moduleProgram.setBounds(row.removeFromLeft(360).reduced(5, 2));
    volumeLabel.setBounds(row.removeFromLeft(54));
    volumeSlider.setBounds(row.removeFromLeft(260).reduced(5, 2));
    panLabel.setBounds(row.removeFromLeft(38));
    panSlider.setBounds(row.removeFromLeft(240).reduced(5, 2));
    tuneLabel.setBounds(row.removeFromLeft(58));
    tuneSlider.setBounds(row.removeFromLeft(260).reduced(5, 2));

    row = d.removeFromTop(64).reduced(0, 8);
    cloneLabel.setBounds(row.removeFromLeft(72));
    cloneTarget.setBounds(row.removeFromLeft(96).reduced(4, 2));
    cloneModuleButton.setBounds(row.removeFromLeft(90).reduced(5, 2));
    row.removeFromLeft(330);
    resetModuleButton.setBounds(row.removeFromLeft(140).reduced(5, 2));

    if (showRackKeyboard) {
        auto keyboardArea = area.removeFromBottom(TX816_KEYBOARD_HEIGHT).reduced(0, 8);
        midiKeyboard.setBounds(keyboardArea.withSizeKeepingCentre(jmin(1200, keyboardArea.getWidth()), keyboardArea.getHeight()));
    }
    midiKeyboard.setVisible(showRackKeyboard);

    advancedPanel.setSize(880, ADVANCED_EDITOR_HEIGHT);
    operators[0].setBounds(2, 1, 287, 218);
    operators[1].setBounds(290, 1, 287, 218);
    operators[2].setBounds(578, 1, 287, 218);
    operators[3].setBounds(2, 219, 287, 218);
    operators[4].setBounds(290, 219, 287, 218);
    operators[5].setBounds(578, 219, 287, 218);
    global.setBounds(2, 436, 864, 144);
}

void DexedAudioProcessorEditor::cartShow() {
    stopTimer();
    cartManager.resetActiveSysex();
    cartManagerCover.setBounds(0, 0, WINDOW_SIZE_X , WINDOW_SIZE_Y - 94);
    cartManager.setBounds(16, 16, cartManagerCover.getWidth() - 32, cartManagerCover.getHeight() - 32);
    cartManager.updateCartFilename();
    cartManagerCover.setVisible(true);
    cartManager.initialFocus();
}

std::unique_ptr<ComponentTraverser> DexedAudioProcessorEditor::createFocusTraverser() {
    return std::make_unique<FocusTraverser>();
}

void DexedAudioProcessorEditor::loadCart(File file) {
    Cartridge cart;

    int rc = cart.load(file);

    if ( rc < 0 ) {
        AlertWindow::showMessageBoxAsync (AlertWindow::WarningIcon,
                                          "Error",
                                          "Unable to open: " + file.getFullPathName());
        return;
    }

    if ( rc != 0 ) {
        rc = AlertWindow::showOkCancelBox(AlertWindow::QuestionIcon, "Unable to find DX7 sysex cartridge in file",
                                          "This sysex file is not for the DX7 or it is corrupted. "
                                          "Do you still want to load this file as random data ?");
        if ( rc == 0 )
            return;
    }

    processor->loadCartridge(cart);
    rebuildProgramCombobox();
    processor->setCurrentProgram(0);
    global.programs->setSelectedId(processor->getCurrentProgram()+1, dontSendNotification);
    processor->updateHostDisplay();

    processor->activeFileCartridge = file;
}

void DexedAudioProcessorEditor::saveCart() {
    File startFileName = processor->activeFileCartridge.exists() ? processor->activeFileCartridge : processor->dexedCartDir;

    FileChooser fc ("Export DX sysex...", processor->dexedCartDir, "*.syx;*.SYX", 1);
    if ( fc.browseForFileToSave(true) ) {
        if ( ! processor->currentCart.saveVoice(fc.getResults().getReference(0)) ) {
            AlertWindow::showMessageBoxAsync (AlertWindow::WarningIcon,
                                              "Error",
                                              "Unable to write: " + fc.getResults().getReference(0).getFullPathName());
        }
    }
}

void DexedAudioProcessorEditor::tuningShow() {
    auto te = new TuningShow();
    te->setTuning( processor->synthTuningState->getTuning() );

    DialogWindow::LaunchOptions options;
    options.content.setOwned(te);
    options.dialogTitle = "Current Tuning";
    options.dialogBackgroundColour = Colour(0xFF323E44);
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = false;
    options.resizable = false;

    auto dialogwindow = options.launchAsync();
}

// I don't know why closeButtonPressed is not implemented in the standard DialogWindow version.
class DexedDialogWindow : public juce::DialogWindow {
public:
    DexedDialogWindow(const juce::String& title, juce::Colour backgroundColour)
        : juce::DialogWindow(title, backgroundColour, true, false) {

    }
    void closeButtonPressed() override {
        setVisible(false);
    }
};

void DexedAudioProcessorEditor::parmShow() {
    int tp = processor->getEngineType();
    auto param = new ParamDialog();
    param->setColour(AlertWindow::backgroundColourId, Colour(0xFF323E44));
    param->setDialogValues(processor->controllers, processor->sysexComm, tp, processor->showKeyboard, processor->getZoomFactor());
    param->setIsStandardTuning(processor->synthTuningState->is_standard_tuning() );
    param->setTuningCallback([this](ParamDialog *p, ParamDialog::TuningAction which) {
                                switch(which)
                                {
                                case ParamDialog::LOAD_SCL:
                                    this->processor->applySCLTuning();
                                    break;
                                case ParamDialog::LOAD_KBM:
                                    this->processor->applyKBMMapping();
                                    break;
                                case ParamDialog::RESET_TUNING:
                                    this->processor->retuneToStandard();
                                    break;
                                case ParamDialog::SHOW_TUNING:
                                    // consider https://forum.juce.com/t/closing-a-modal-dialog-window/2961
                                    this->tuningShow();
                                    break;
                                }
                                p->setIsStandardTuning(this->processor->synthTuningState->is_standard_tuning() );
                            } );

    auto generalCallback = [this](ParamDialog *param)
                               {
                                   int tpo;
                                   float scale = this->processor->getZoomFactor();
                                   bool ret = param->getDialogValues(this->processor->controllers, this->processor->sysexComm, &tpo, &this->processor->showKeyboard, &scale);
                                   this->processor->setZoomFactor(scale);
                                   this->processor->setEngineType(tpo);
                                   this->processor->savePreference();

                                   uiScale.setSelectedId(juce::roundToInt(this->processor->getZoomFactor() * 100.0f), dontSendNotification);
                                   resetSize();

                                   if ( ret == false ) {
                                       AlertWindow::showMessageBoxAsync(AlertWindow::WarningIcon, "Midi Interface", "Error opening midi ports");
                                   }
                               };
    param->setGeneralCallback(generalCallback);

    dexedParameterDialog = std::make_unique<DexedDialogWindow>("dexed Parameters", Colour(0xFF323E44));
    dexedParameterDialog->setContentOwned(param, true);
    frameComponent.addAndMakeVisible(dexedParameterDialog.get());
    dexedParameterDialog->centreAroundComponent(&frameComponent, param->getWidth(), param->getHeight() + dexedParameterDialog->getTitleBarHeight());
    dexedParameterDialog->enterModalState(true,{});
}

void DexedAudioProcessorEditor::initProgram() {
    processor->resetToInitVoice();
}

void DexedAudioProcessorEditor::comboBoxChanged (ComboBox* comboBoxThatHasChanged) {
    if (comboBoxThatHasChanged == &uiScale) {
        const int percent = uiScale.getSelectedId() > 0 ? uiScale.getSelectedId() : 100;
        processor->setZoomFactor((float) percent / 100.0f);
        processor->savePreference();
        applyUiScalePreset(processor->getZoomFactor());
        return;
    }

    if (updatingModuleControls)
        return;

    if (comboBoxThatHasChanged == &moduleProgram) {
        const int slot = processor->tx816Rack.selectedSlot;
        processor->setTx816SlotProgram(slot, moduleProgram.getSelectedId() - 1);
        updateModuleControls();
        processor->updateHostDisplay();
        return;
    }

    const bool rackPreset = comboBoxThatHasChanged == &masterPreset;
    if (rackPreset || comboBoxThatHasChanged == &modulePreset) {
        auto& menu = rackPreset ? masterPreset : modulePreset;
        if (menu.getSelectedId() <= 1)
            return;

        if (rackPreset && menu.getSelectedId() <= 4) {
            processor->loadTx816BuiltinRackPreset(menu.getSelectedId() - 2, moduleProgram.getSelectedId() - 1);
            updateModuleControls();
            return;
        }

        Array<File> presets;
        processor->getTx816PresetDirectory(rackPreset).findChildFiles(presets, File::findFiles, false,
                                                                        rackPreset ? "*.tx816rack" : "*.tx816tf1");
        std::sort(presets.begin(), presets.end(), [] (const File& a, const File& b) { return a.getFileName() < b.getFileName(); });
        const int fileIndex = menu.getSelectedId() - (rackPreset ? 5 : 2);
        if (!juce::isPositiveAndBelow(fileIndex, presets.size()))
            return;
        const auto file = presets[fileIndex];
        const bool loaded = rackPreset ? processor->importTx816RackPreset(file)
                                       : processor->importTx816ModulePreset(processor->tx816Rack.selectedSlot, file);
        if (!loaded)
            AlertWindow::showMessageBoxAsync(AlertWindow::WarningIcon, "TX816", "Unable to load " + file.getFileName());
        rebuildCustomPresetMenus();
        updateUI();
        return;
    }

    processor->setCurrentProgram(global.programs->getSelectedId()-1);
    updateModuleControls();
    processor->updateHostDisplay();
}

void DexedAudioProcessorEditor::buttonClicked(Button* button) {
    const int slot = processor->tx816Rack.selectedSlot;

    if (button == &controlsVisibleButton || button == &keyboardVisibleButton) {
        showRackControls = controlsVisibleButton.getToggleState();
        showRackKeyboard = keyboardVisibleButton.getToggleState();
        applyUiScalePreset(processor->getZoomFactor());
        return;
    } else if (button == &loadModuleButton) {
        processor->tx816Rack.setSlotEnabled(slot, true);
    } else if (button == &unloadModuleButton) {
        processor->unloadTx816Slot(slot);
    } else if (button == &cloneModuleButton) {
        processor->cloneTx816Slot(slot, cloneTarget.getSelectedId() - 1);
    } else if (button == &resetModuleButton) {
        processor->setTx816SlotPan(slot, 0.0f);
        processor->setTx816SlotTune(slot, 0.0f);
        processor->setTx816SlotVolume(slot, 1.0f);
    } else if (button == &rackReverbButton) {
        bool allEnabled = true;
        for (const auto& tf1 : processor->tx816Rack.slots)
            allEnabled = allEnabled && tf1.reverbEnabled;
        processor->setTx816RackReverb(!allEnabled);
    } else if (button == &loadCartButton) {
        FileChooser fc("Load DX7 cartridge into TF1-" + String(slot + 1), processor->dexedCartDir, "*.syx;*.SYX;*.*", 1);
        if (fc.browseForFileToOpen())
            processor->loadTx816SlotCartridge(slot, fc.getResult());
    } else if (button == &globalStackButton) {
        processor->loadTx816GlobalStack(moduleProgram.getSelectedId() - 1);
    } else if (button == &advancedButton) {
        openAdvancedEditor();
    } else if (button == &helpButton) {
        showTx816Help();
    } else if (button == &masterImportButton || button == &moduleImportButton) {
        const bool rackPreset = button == &masterImportButton;
        FileChooser chooser(rackPreset ? "Import TX816 Rack Preset" : "Import TF1 Module Preset",
                            processor->getTx816PresetDirectory(rackPreset), rackPreset ? "*.tx816rack" : "*.tx816tf1", 1);
        if (chooser.browseForFileToOpen()) {
            const bool loaded = rackPreset ? processor->importTx816RackPreset(chooser.getResult())
                                           : processor->importTx816ModulePreset(slot, chooser.getResult());
            if (!loaded)
                AlertWindow::showMessageBoxAsync(AlertWindow::WarningIcon, "TX816", "The selected preset is not valid.");
        }
        rebuildCustomPresetMenus();
    } else if (button == &masterExportButton || button == &moduleExportButton) {
        const bool rackPreset = button == &masterExportButton;
        const String extension = rackPreset ? ".tx816rack" : ".tx816tf1";
        FileChooser chooser(rackPreset ? "Export TX816 Rack Preset" : "Export TF1 Module Preset",
                            processor->getTx816PresetDirectory(rackPreset), "*" + extension, 1);
        if (chooser.browseForFileToSave(true)) {
            auto file = chooser.getResult();
            if (!file.hasFileExtension(extension))
                file = file.withFileExtension(extension);
            const bool saved = rackPreset ? processor->exportTx816RackPreset(file)
                                          : processor->exportTx816ModulePreset(slot, file);
            if (!saved)
                AlertWindow::showMessageBoxAsync(AlertWindow::WarningIcon, "TX816", "Unable to write " + file.getFullPathName());
        }
        rebuildCustomPresetMenus();
    } else if (button == &globalLimiterButton) {
        processor->tx816Rack.setTransparentLimiterEnabled(globalLimiterButton.getToggleState());
    }

    updateModuleControls();
    resized();
}

void DexedAudioProcessorEditor::sliderValueChanged(Slider* slider) {
    if (updatingModuleControls)
        return;

    const int slot = processor->tx816Rack.selectedSlot;

    if (slider == &panSlider)
        processor->setTx816SlotPan(slot, (float) panSlider.getValue());
    else if (slider == &tuneSlider)
        processor->setTx816SlotTune(slot, (float) tuneSlider.getValue());
    else if (slider == &volumeSlider)
        processor->setTx816SlotVolume(slot, (float) volumeSlider.getValue());
    else if (slider == &globalVolumeSlider)
        processor->tx816Rack.setGlobalOutputLevel((float) globalVolumeSlider.getValue());

    tx816Rack.repaint();
}

void DexedAudioProcessorEditor::mouseDown(const MouseEvent& event) {
    if (!event.mods.isRightButtonDown())
        return;

    const int slot = processor->tx816Rack.selectedSlot;
    if (event.eventComponent == &panSlider)
        processor->setTx816SlotPan(slot, 0.0f);
    else if (event.eventComponent == &tuneSlider)
        processor->setTx816SlotTune(slot, 0.0f);
    else if (event.eventComponent == &volumeSlider)
        processor->setTx816SlotVolume(slot, 1.0f);
    else
        return;

    updateModuleControls();
}

void DexedAudioProcessorEditor::timerCallback() {
    if ( processor->forceRefreshUI ) {
        processor->forceRefreshUI = false;
        updateUI();
    }

    if ( ! processor->peekVoiceStatus() )
        return;

    for(int i=0;i<6;i++) {
        //operators[i].updateGain(sqrt(processor->voiceStatus.amp[5 - i]) / 8196);        // TODO: FUGLY !!!! change this sqrt nonsense

        const int amp_min = 1036152;
        const float one_per_amp_diff = (float)(1.0 / (259037922 - amp_min));
        // Note, that minimum and maximum values of ``amp`` are different and depend on the engines. 
        // These two constants were determined from the results produced by the OPL engine,
        // because its minimum is smaller, its maximum is higher than in the other cases. 

        int amp = processor->voiceStatus.amp[5 - i] - amp_min;
        if (amp <= 0) amp = 0;
        operators[i].updateGain(amp * one_per_amp_diff);


        operators[i].updateEnvPos(processor->voiceStatus.ampStep[5 - i]);
    }
    global.updatePitchPos(processor->voiceStatus.pitchStep);
    global.updateVu(processor->vuSignal);
    tx816Rack.repaint();
}

void DexedAudioProcessorEditor::updateUI() {
    for(int i=0;i<processor->ctrl.size();i++) {
        processor->ctrl[i]->updateComponent();
    }
    for(int i=0;i<6;i++) {
        operators[i].updateDisplay();
    }
    rebuildProgramCombobox();
    rebuildCustomPresetMenus();
    global.updateDisplay();
    tx816Rack.repaint();
    updateModuleControls();
    cartManager.updateCartFilename();
}

void DexedAudioProcessorEditor::updateModuleControls() {
    updatingModuleControls = true;

    const int slot = processor->tx816Rack.selectedSlot;
    const auto& tf1 = processor->tx816Rack.slots[(size_t) slot];

    moduleTitleLabel.setText("TF1-" + String(slot + 1) + "  " + tf1.name, dontSendNotification);
    loadModuleButton.setButtonText(tf1.enabled ? "Loaded" : "Load Module");
    loadModuleButton.setEnabled(!tf1.enabled);
    unloadModuleButton.setEnabled(tf1.enabled);

    moduleProgram.clear(dontSendNotification);
    for (int i = 0; i < processor->getNumPrograms(); ++i) {
        const auto edited = i == tf1.program && tf1.parameterChanged ? " *" : "";
        moduleProgram.addItem(String(i + 1).paddedLeft('0', 2) + "  " + processor->getProgramName(i) + edited, i + 1);
    }
    moduleProgram.setSelectedId(tf1.program + 1, dontSendNotification);

    cloneTarget.setSelectedId(((slot + 1) % Tx816RackState::numSlots) + 1, dontSendNotification);
    panSlider.setValue(tf1.pan, dontSendNotification);
    tuneSlider.setValue(tf1.tuneCents, dontSendNotification);
    volumeSlider.setValue(tf1.outputLevel, dontSendNotification);
    globalVolumeSlider.setValue(processor->tx816Rack.globalOutputLevel, dontSendNotification);
    globalLimiterButton.setToggleState(processor->tx816Rack.transparentLimiterEnabled, dontSendNotification);
    bool allReverb = true;
    for (const auto& rackTf1 : processor->tx816Rack.slots) {
        allReverb = allReverb && rackTf1.reverbEnabled;
    }
    rackReverbButton.setToggleState(allReverb, dontSendNotification);

    updatingModuleControls = false;
}

void DexedAudioProcessorEditor::rebuildCustomPresetMenus()
{
    const auto rebuild = [this](ComboBox& menu, bool rackPreset) {
        menu.clear(dontSendNotification);
        menu.addItem(rackPreset ? "Custom rack presets..." : "Custom TF1 presets...", 1);
        if (rackPreset) {
            menu.addItem("TX816 RAW", 2);
            menu.addItem("Wide Sound", 3);
        }
        Array<File> presets;
        processor->getTx816PresetDirectory(rackPreset).findChildFiles(presets, File::findFiles, false,
                                                                        rackPreset ? "*.tx816rack" : "*.tx816tf1");
        std::sort(presets.begin(), presets.end(), [] (const File& a, const File& b) { return a.getFileName() < b.getFileName(); });
        for (int i = 0; i < presets.size(); ++i)
            menu.addItem(presets.getReference(i).getFileNameWithoutExtension(), i + (rackPreset ? 5 : 2));
        menu.setSelectedId(1, dontSendNotification);
    };
    rebuild(masterPreset, true);
    rebuild(modulePreset, false);
}

void DexedAudioProcessorEditor::showTx816Help()
{
    const String text = "RACK FRAME\n"
        "The upper rack is eight TF1 FM tone generators. Click a TF1 to select it. OUT identifies the selected module; the short bar below it is the summed rack output meter. Each TF1 has LOAD, LOCK, ACT and ERR indicators plus MUTE/SOLO controls.\n\n"
        "SOUND ENGINE\n"
        "Every TF1 is an isolated Synth_Dexed/MiniDexed MKI engine running in a fixed 49.096354 kHz domain derived from the documented 9.4265 MHz TF1 master clock. Host-rate conversion happens after the raw module path, so envelope, LFO, portamento and oscillator timing no longer change with the DAW sample rate. Poly mode is not capped to the original sixteen hardware voices; mono mode uses last-note priority. Each program owns its Yamaha-quantized Function state, including 1.2-cent master tune and the eight-step TF1 output attenuator. Volume, constant-power pan and the rack master remain modern external mixer controls. RACK LIMITER and REVERB are optional post-engine additions.\n\n"
        "MODULE CONTROLS\n"
        "LOAD installs the selected TF1 in the mix; UNLOAD returns it to NO VOICE. LOAD CART imports a DX7 32-voice cartridge. PROGRAM selects P01-P32 in that cartridge. VOLUME, PAN and DETUNE are the selected TF1 rack-mixer controls. DETUNE is a continuous modern post-Function pitch offset and never edits the Yamaha master-tune memory. RESET returns Volume, Pan and Detune to their neutral defaults. Double-click or right-click any of those sliders to reset that slider. CLONE copies its cartridge, voice and front-panel state to the chosen destination.\n\n"
        "UNISON AND LEVEL\n"
        "UNISON STACK copies the selected cartridge, program and complete Function bank into all eight independent TF1s, enables COMMON routing and sets every TF1 mixer level to the safe stacking value. It preserves the current rack preset's pan, detune, reverb and RACK LIMITER settings. RACK LIMITER is an independent modern post-sum option with a peak ceiling at 0.98. Muting or soloing excludes a TF1 from the mix without stopping its internal clock, envelopes or phase. CLONE TO defaults to the next TF1 on the right, wrapping TF1-8 back to TF1-1.\n\n"
        "EFFECTS\n"
        "REVERB ALL in RACK FRAME enables or disables the optional post-engine ambience across all eight TF1s. The per-module reverb GUI control has been removed. HELP is global and lives in RACK FRAME beside CONTROLS and KEYBOARD.\n\n"
        "PRESETS, DISPLAY AND SCALE\n"
        "TX816 RAW centres the rack Pan and modern Detune controls without changing loaded TF1 content, reverb state, limiter state or internal master tune. The 0.14 per-module level used by UNISON STACK is external mixer headroom for combining eight mono outputs without clipping; it does not alter the internal TF1 engine. Wide Sound uses Pan -0.25, -0.50, -0.75, -1.00, +0.25, +0.50, +0.75, +1.00 and Detune 0.0, -0.5, -1.0, -1.5, 0.0, +0.5, +1.0, +1.5 cents. RACK PRESET IMPORT/EXPORT stores rack/mixer state only and never changes voices, cartridges, banks or TF1 Function Memories. TF1 PRESET IMPORT/EXPORT stores cartridge, voice and all 32 Function Memories. The red P01-P32 display is the active voice number. CONTROLS and KEYBOARD hide/show their sections. SCALE changes the fixed complete-interface scale; there is no free resize handle. ADVANCED EDITOR is bidirectional: its program, cartridge and parameter edits immediately update the selected TF1 rack display and controls; a temporary asterisk marks an edited selected program.\n\nPROJECT LINKS\nUse the links below for the upstream projects that informed TX816: Dexed, MiniDexed, msfa and Mixomo/Dexed-TX816.\n\nCREDITS\nDevelopment and TX816 integration: Mixomo\nhttps://github.com/Mixomo/Dexed-TX816\n\nLICENSES\nTX816 and the inherited Dexed/MiniDexed GPL components: GNU General Public License v3.0 or later; see the repository LICENSE.\nSynth_Dexed/MiniDexed and msfa files retain their upstream GPL-3.0 and Apache-2.0 notices where marked in source.\nJUCE 7: JUCE End User Licence Agreement, with AGPLv3 or commercial licensing; some JUCE modules are ISC-licensed as marked.\nVST3 SDK: Steinberg VST3 License or GPLv3, according to libs/vst3sdk/LICENSE.txt.\nMTS-ESP Client: permissive MIT-style license, copyright ODDSound Ltd.\nC++/CMake/MSVC: build language and toolchain credits; their respective compiler/build-system licenses apply.";

    DialogWindow::LaunchOptions options;
    options.content.setOwned(new Tx816HelpPanel(text));
    options.dialogTitle = "TX816 Help";
    options.dialogBackgroundColour = Colour(0xff101214);
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = false;
    options.resizable = false;
    options.content->setSize(760, 650);
    options.launchAsync();
}

void DexedAudioProcessorEditor::openAdvancedEditor() {
    processor->setTx816SelectedSlot(processor->tx816Rack.selectedSlot);
    advancedPanel.setSize(880, ADVANCED_EDITOR_HEIGHT);
    for (auto& op : operators)
        op.setVisible(true);
    global.setVisible(true);

    if (advancedEditorWindow == nullptr) {
        advancedEditorWindow = std::make_unique<DexedDialogWindow>("TF1-" + String(processor->tx816Rack.selectedSlot + 1) + " Advanced Dexed Editor", Colour(0xff202326));
        advancedEditorWindow->setContentNonOwned(&advancedPanel, true);
        advancedEditorWindow->setResizable(false, false);
        advancedEditorWindow->setAlwaysOnTop(true);
        advancedEditorWindow->addToDesktop(juce::ComponentPeer::windowHasTitleBar
                                           | juce::ComponentPeer::windowHasCloseButton
                                           | juce::ComponentPeer::windowAppearsOnTaskbar);
    }

    advancedEditorWindow->setName("TF1-" + String(processor->tx816Rack.selectedSlot + 1) + " Advanced Dexed Editor");
    advancedEditorWindow->centreAroundComponent(this, advancedPanel.getWidth(), advancedPanel.getHeight() + advancedEditorWindow->getTitleBarHeight());
    advancedEditorWindow->setVisible(true);
    advancedEditorWindow->toFront(true);
    updateUI();
}

void DexedAudioProcessorEditor::hideAdvancedEditor() {
    if (advancedEditorWindow != nullptr)
        advancedEditorWindow->setVisible(false);

    updateModuleControls();
}

void DexedAudioProcessorEditor::rebuildProgramCombobox() {
    global.programs->clear(dontSendNotification);

    processor->currentCart.getProgramNames(processor->programNames);

    for(int i=0;i<processor->getNumPrograms();i++) {
        String id;
        id << (i+1) << ". " << processor->getProgramName(i);
        global.programs->addItem(id, i+1);
    }

    global.programs->setSelectedId(processor->getCurrentProgram()+1, dontSendNotification);

    String name = Cartridge::normalizePgmName((const char *) processor->data+145);
    cartManager.setActiveProgram(processor->getCurrentProgram(), name);
    if ( name != processor->getProgramName(processor->getCurrentProgram()) )
        global.programs->setText("**. " + name, dontSendNotification);

    cartManager.resetActiveSysex();
}

void DexedAudioProcessorEditor::storeProgram() {
    String currentName = Cartridge::normalizePgmName((const char *) processor->data+145);
    Cartridge destSysex = processor->currentCart;
    File *externalFile = NULL;

    bool activeCartridgeFound = processor->activeFileCartridge.exists();

    while (true) {
        String msg;

        if ( externalFile == NULL ) {
            if ( activeCartridgeFound )
                msg = "Store program to current (" + processor->activeFileCartridge.getFileName() + ") / new cartridge";
            else
                msg = "Store program to current / new cartridge";
        } else {
            msg = "Store program to " + externalFile->getFileName();
        }

        AlertWindow dialog("Store Program", msg, AlertWindow::NoIcon, this);
        dialog.addTextEditor("Name", currentName, String("Name"), false);
        // TODO: fix the name length to 10

        StringArray programs;
        destSysex.getProgramNames(programs);
        dialog.addComboBox("Dest", programs, "Program Destination");

        if ( externalFile == NULL ) {
            StringArray saveAction;
            saveAction.add("Store program to DAW plugin song state");
            saveAction.add("Store program and create a new copy of the .syx cartridge");
            if ( activeCartridgeFound )
                saveAction.add("Store program and overwrite current .syx cartridge");

            dialog.addComboBox("SaveAction", saveAction, "Store Action");
        }

        dialog.addButton("OK", 0, KeyPress(KeyPress::returnKey));
        dialog.addButton("CANCEL", 1, KeyPress(KeyPress::escapeKey));
        dialog.addButton("EXTERNAL FILE", 2, KeyPress());
        int response = dialog.runModalLoop();

        if ( response == 2 ) {
            FileChooser fc("Destination Sysex", processor->dexedCartDir, "*.syx;*.SYX;*.*", 1);

            if ( fc.browseForFileToOpen() ) {
                if ( externalFile != NULL ) 
                    delete externalFile;

                externalFile = new File(fc.getResults().getReference(0));
                if ( destSysex.load(*externalFile) == 0 )
                    continue;
                AlertWindow::showMessageBoxAsync(AlertWindow::WarningIcon, "Read error", "Unable to read file");
            }
        }

        if ( response == 0 ) {
            TextEditor *name = dialog.getTextEditor("Name");
            ComboBox *dest = dialog.getComboBoxComponent("Dest");

            int programNum = dest->getSelectedItemIndex();
            String programName(name->getText());
            if ( programName.length() > 10 ) {
                int toStrip = programName.length() - 10;
                programName = programName.dropLastCharacters(toStrip);
            }

            if ( externalFile == NULL ) {
                processor->currentCart.packProgram((uint8_t *) processor->data, programNum, programName, processor->controllers.opSwitch);
                rebuildProgramCombobox();
                processor->setCurrentProgram(programNum);
                processor->updateHostDisplay();

                int action = dialog.getComboBoxComponent("SaveAction")->getSelectedItemIndex();
                if ( action > 0 ) {
                    File destination = processor->activeFileCartridge;
                    if ( action == 1 ) {
                        FileChooser fc("Destination Sysex", processor->dexedCartDir, "*.syx;*.SYX", 1);
                        if ( ! fc.browseForFileToSave(true) )
                            break;
                        destination = fc.getResult();
                    }

                    processor->currentCart.saveVoice(destination);
                    processor->activeFileCartridge = destination;
                }
            } else {
                destSysex.packProgram((uint8_t *) processor->data, programNum, programName, processor->controllers.opSwitch);
                if ( ! destSysex.saveVoice(*externalFile)) {
                    AlertWindow::showMessageBoxAsync(AlertWindow::WarningIcon, "Write error", "Unable to write file");
                }
            }
        }
        break;
    }

    if ( externalFile != NULL )
        delete externalFile;
    cartManager.resetActiveSysex();
}

class MidiCCListener: public AlertWindow, Value::Listener {
    DexedAudioProcessorEditor *editor;
    Ctrl *target;
public :
    MidiCCListener(DexedAudioProcessorEditor *editor, Ctrl *target) : AlertWindow("","", AlertWindow::InfoIcon, editor) {
        this->editor = editor;
        this->target = target;
        setMessage("Mapping: " + String(target->label) + ", waiting for midi controller change (CC) message...");
        addButton("CANCEL", -1);
        editor->processor->lastCCUsed.setValue(-1);
        editor->processor->lastCCUsed.addListener(this);
    }

    ~MidiCCListener() {
        editor->processor->lastCCUsed.removeListener(this);
    }

    void valueChanged(Value &value) {
        int cc = value.getValue();
        editor->processor->mappedMidiCC.remove(cc);
        editor->processor->mappedMidiCC.set(cc, target);
        editor->processor->savePreference();
        exitModalState(0);
    }
};

void DexedAudioProcessorEditor::discoverMidiCC(Ctrl *ctrl) {
    MidiCCListener ccListener(this, ctrl);
    ccListener.runModalLoop();
}

float DexedAudioProcessorEditor::getLargestScaleFactor() {
    // constexpr float TESTING_SCALE_FACTOR[] = { 4.0f, 3.0f, 2.0f, 1.5f, 1.0f };
    //
    // for (float factor: TESTING_SCALE_FACTOR) {
    //     const juce::Rectangle<int> rect(WINDOW_SIZE_X * factor, WINDOW_SIZE_Y * factor);
    //
    //     // validate if there is really a display that can show the complete plugin size
    //     for (auto& display : Desktop::getInstance().getDisplays().displays) {
    //         int height = display.userArea.getHeight();
    //         int width = display.userArea.getWidth();
    //
    //         TRACE("Testing size %d x %d < Dexed Window %d x %d", height, width, rect.getWidth(), rect.getHeight() );
    //         if ( height > rect.getHeight() && width > rect.getWidth() ) {
    //             TRACE("Found factor %f for display %s with size %d x %d", factor, display.userArea.toString().toRawUTF8(), height, width );
    //             return factor;
    //         }
    //     }
    // }
    //
    // TRACE("No suitable display found, returning default scale factor 1.0");

    // For now, always return 4.0f as the maximum scale factor.
    return 4.0f;
}

void DexedAudioProcessorEditor::resetZoomFactor() {
    TRACE("Resetting zoom factor to 1.0");
    processor->setZoomFactor(1.0);
    processor->savePreference();
    uiScale.setSelectedId(100, dontSendNotification);
    resetSize();
}

bool DexedAudioProcessorEditor::isInterestedInFileDrag (const StringArray &files)
{
    if( files.size() != 1 ) return false;

    for( auto i = files.begin(); i != files.end(); ++i )
    {
        if( i->endsWithIgnoreCase( ".scl" ) || i->endsWithIgnoreCase( ".kbm" ) )
            return true;
    }
    return false;
}

void DexedAudioProcessorEditor::filesDropped (const StringArray &files, int x, int y )
{
    if( files.size() != 1 ) return;
    auto fn = files[0];
    try {
        std::ifstream in(fn.toStdString(), std::ifstream::ate | std::ifstream::binary);
        std::ifstream::pos_type filesize = in.tellg();
        if (fn.endsWithIgnoreCase(".scl"))
        {
            if (filesize == 0) {
                AlertWindow::showMessageBox(
                    AlertWindow::WarningIcon,
                    "File size error!",
                    "File \'" + fn.toStdString() + "\' is empty."
                );
            }
            else if (filesize > MAX_SCL_KBM_FILE_SIZE) {
                AlertWindow::showMessageBox(
                    AlertWindow::WarningIcon,
                    "File size error!",
                    "File \'" + fn.toStdString() + "\' has " + std::to_string(filesize) + " bytes, exceeding the maximum limit ("+std::to_string(MAX_SCL_KBM_FILE_SIZE)+")."
                );
            }
            else {
                processor->applySCLTuning(File(fn));
            }
        }
        if (fn.endsWithIgnoreCase(".kbm"))
        {
            if (filesize == 0) {
                AlertWindow::showMessageBox(
                    AlertWindow::WarningIcon,
                    "File size error!",
                    "File \'" + fn.toStdString() + "\' is empty."
                );
            }
            else if (filesize > MAX_SCL_KBM_FILE_SIZE) {
                AlertWindow::showMessageBox(
                    AlertWindow::WarningIcon,
                    "File size error!",
                    "File \'" + fn.toStdString() + "\' has " + std::to_string(filesize) + " bytes, exceeding the maximum limit (" + std::to_string(MAX_SCL_KBM_FILE_SIZE) + ")."
                );
            }
            else {
                processor->applyKBMMapping(File(fn));
            }
        }
    }
    catch (const std::ios_base::failure& ex) {
        AlertWindow::showMessageBox(
            AlertWindow::WarningIcon, 
            "I/O error!", 
            "Related to file \'" + fn.toStdString() + "\', an exception (std::ios_base::failure) occured: " + ex.what()
        );
    }
    catch (std::bad_alloc& ex) {
        AlertWindow::showMessageBox(
            AlertWindow::WarningIcon, 
            "I/O error!", 
            "Related to file \'" + fn.toStdString() + "\', an exception (std::bad_alloc) occured: " + ex.what());
    }
    catch (...) {
        AlertWindow::showMessageBox(
            AlertWindow::WarningIcon, 
            "I/O error!", 
            "Related to file \'"+fn.toStdString()+"\', an unknown exception occured.");
    };
}

bool DexedAudioProcessorEditor::keyPressed(const KeyPress& key, Component* originatingComponent) {
    int keycode = key.getKeyCode();
    ModifierKeys mods = key.getModifiers();

    #ifdef DEXED_EVENT_DEBUG
        TRACE("key pressed: %d\n", keycode);
    #endif

    if ( (keycode >= '1' && keycode <= '6') && mods.isCtrlDown() ) {
        int op = keycode - '1';

        if ( mods.isShiftDown() ) {
            operators[op].toggleOpSwitch();
            return true;
        }

        operators[op].grabKeyboardFocus();
        return true;
    }

    if ( keycode == 'G' && mods.isCtrlDown() ) {
        global.grabKeyboardFocus();
        return true;
    }

    if ( keycode == 'L' && mods.isCtrlDown() ) {
        cartShow();
        return true;
    }

    if ( keycode == 'P' && mods.isCtrlDown() ) {
        parmShow();
        return true;
    }

    if ( key.getKeyCode() == KeyPress::escapeKey ) {
        cartManager.hideCartridgeManager();
        return true;
    }

    return false;
}

void DexedAudioProcessorEditor::resetSize() {
    applyUiScalePreset(processor->getZoomFactor());
    resized();
}

int DexedAudioProcessorEditor::currentLogicalHeight() const
{
    return TX816_RACK_HEIGHT + (showRackControls ? TX816_DROPDOWN_HEIGHT : 0)
           + (showRackKeyboard ? TX816_KEYBOARD_HEIGHT : 0) + 36;
}

void DexedAudioProcessorEditor::applyUiScalePreset(float scale)
{
    scale = juce::jlimit(0.70f, 1.25f, scale);
    setSize(juce::roundToInt(WINDOW_SIZE_X * scale), juce::roundToInt(currentLogicalHeight() * scale));
}
