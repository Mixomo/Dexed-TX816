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

namespace Tx816Theme {
const Colour silk(0xffe9e7e0);
const Colour silkDim(0xffa3a19a);
const Colour panel(0xff1d1f21);
const Colour panelHi(0xff2a2d30);
const Colour inset(0xff0c0d0e);
const Colour outline(0xff60666c);
const Colour outlineHi(0xff9aa0a6);
const Colour led(0xffff3b30);
const Colour amber(0xffffb02e);
}

// Front-panel style controls: key-cap buttons, LED toggles, recessed
// selectors and fader-cap sliders, high-contrast silk-screen text.
struct DexedAudioProcessorEditor::Tx816ControlsLookAndFeel : public LookAndFeel_V4 {
    Tx816ControlsLookAndFeel() {
        using namespace Tx816Theme;
        setColour(TextButton::buttonColourId, panelHi);
        setColour(TextButton::buttonOnColourId, panelHi);
        setColour(TextButton::textColourOffId, silk);
        setColour(TextButton::textColourOnId, silk);
        setColour(ComboBox::backgroundColourId, inset);
        setColour(ComboBox::outlineColourId, outline);
        setColour(ComboBox::textColourId, silk);
        setColour(ComboBox::arrowColourId, silk);
        setColour(PopupMenu::backgroundColourId, Colour(0xff17191b));
        setColour(PopupMenu::textColourId, silk);
        setColour(PopupMenu::headerTextColourId, amber);
        setColour(PopupMenu::highlightedBackgroundColourId, Colour(0xff4a3418));
        setColour(PopupMenu::highlightedTextColourId, Colours::white);
        setColour(Slider::trackColourId, amber);
        setColour(Slider::thumbColourId, silk);
        setColour(Slider::textBoxTextColourId, silk);
        setColour(Slider::textBoxBackgroundColourId, inset);
        setColour(Slider::textBoxOutlineColourId, outline);
        setColour(Slider::textBoxHighlightColourId, Colour(0xff4a3418));
        setColour(TextEditor::backgroundColourId, inset);
        setColour(TextEditor::textColourId, silk);
        setColour(TextEditor::outlineColourId, outline);
        setColour(TextEditor::focusedOutlineColourId, amber);
        setColour(Label::textColourId, silk);
        setColour(ToggleButton::textColourId, silk);
        setColour(ToggleButton::tickColourId, led);
        setColour(TooltipWindow::backgroundColourId, Colour(0xff17191b));
        setColour(TooltipWindow::textColourId, silk);
        setColour(TooltipWindow::outlineColourId, outline);
    }

    static Font labelFont(float size = 12.5f) {
        Font f(size, Font::bold);
        f.setExtraKerningFactor(0.04f);
        return f;
    }

    void drawKeyCap(Graphics& g, Rectangle<float> r, bool over, bool down, bool latched) {
        using namespace Tx816Theme;
        g.setColour(Colour(0xff050606));
        g.fillRoundedRectangle(r.expanded(0.5f), 4.0f);
        auto cap = r.reduced(1.0f).translated(0.0f, down ? 1.0f : 0.0f);
        const Colour top = down ? Colour(0xff26292c) : (over ? Colour(0xff474c51) : Colour(0xff3b3f43));
        const Colour bottom = down ? Colour(0xff1a1c1e) : Colour(0xff222528);
        g.setGradientFill(ColourGradient(top, cap.getTopLeft(), bottom, cap.getBottomLeft(), false));
        g.fillRoundedRectangle(cap, 3.0f);
        g.setColour(Colours::white.withAlpha(down ? 0.04f : 0.12f));
        g.drawLine(cap.getX() + 3.0f, cap.getY() + 1.0f, cap.getRight() - 3.0f, cap.getY() + 1.0f, 1.0f);
        g.setColour(latched ? amber : (over ? outlineHi : outline));
        g.drawRoundedRectangle(cap, 3.0f, latched ? 1.4f : 1.0f);
    }

    void drawButtonBackground(Graphics& g, Button& button, const Colour&, bool over, bool down) override {
        drawKeyCap(g, button.getLocalBounds().toFloat(), over && button.isEnabled(), down, button.getToggleState());
    }

    void drawButtonText(Graphics& g, TextButton& button, bool, bool down) override {
        using namespace Tx816Theme;
        auto area = button.getLocalBounds().reduced(8, 2).translated(0, down ? 1 : 0);
        const bool latched = button.getToggleState();
        if (latched) {
            // LED in the key, like the lit switches of the rack frame.
            auto ledArea = area.removeFromLeft(12).toFloat().withSizeKeepingCentre(7.0f, 7.0f);
            g.setColour(led.withAlpha(0.25f));
            g.fillEllipse(ledArea.expanded(3.0f));
            g.setColour(led);
            g.fillEllipse(ledArea);
        }
        g.setColour(button.isEnabled() ? (latched ? Colours::white : silk) : silkDim.withAlpha(0.5f));
        g.setFont(labelFont(12.0f));
        g.drawFittedText(button.getButtonText(), area, Justification::centred, 1, 0.8f);
    }

    void drawToggleButton(Graphics& g, ToggleButton& button, bool over, bool down) override {
        using namespace Tx816Theme;
        auto bounds = button.getLocalBounds().toFloat();
        const bool on = button.getToggleState();
        drawKeyCap(g, bounds, over && button.isEnabled(), down, false);
        auto ledArea = Rectangle<float>(bounds.getX() + 9.0f, bounds.getCentreY() - 4.0f, 8.0f, 8.0f);
        g.setColour(Colour(0xff050606));
        g.fillEllipse(ledArea.expanded(1.5f));
        if (on) {
            g.setColour(led.withAlpha(0.28f));
            g.fillEllipse(ledArea.expanded(4.0f));
            g.setColour(led);
        } else {
            g.setColour(led.withMultipliedBrightness(0.25f).withMultipliedSaturation(0.6f));
        }
        g.fillEllipse(ledArea);
        g.setColour(button.isEnabled() ? (on ? Colours::white : silk) : silkDim.withAlpha(0.5f));
        g.setFont(labelFont(12.0f));
        g.drawFittedText(button.getButtonText(), button.getLocalBounds().withTrimmedLeft(24).reduced(4, 2),
                         Justification::centredLeft, 1, 0.8f);
    }

    void drawComboBox(Graphics& g, int width, int height, bool, int, int, int, int, ComboBox& box) override {
        using namespace Tx816Theme;
        auto r = Rectangle<float>(0.0f, 0.0f, (float) width, (float) height).reduced(0.5f);
        g.setColour(inset);
        g.fillRoundedRectangle(r, 3.0f);
        g.setColour(Colours::black.withAlpha(0.6f));
        g.drawLine(r.getX() + 2.0f, r.getY() + 1.0f, r.getRight() - 2.0f, r.getY() + 1.0f, 1.0f);
        g.setColour(box.hasKeyboardFocus(true) ? amber : (box.isMouseOver(true) ? outlineHi : outline));
        g.drawRoundedRectangle(r, 3.0f, 1.0f);
        const float cx = (float) width - 14.0f, cy = (float) height * 0.5f;
        Path arrow;
        arrow.startNewSubPath(cx - 4.5f, cy - 2.0f);
        arrow.lineTo(cx, cy + 2.5f);
        arrow.lineTo(cx + 4.5f, cy - 2.0f);
        g.setColour(box.isEnabled() ? silk : silkDim.withAlpha(0.4f));
        g.strokePath(arrow, PathStrokeType(1.6f));
    }

    Font getComboBoxFont(ComboBox&) override { return Font(13.5f); }
    Font getPopupMenuFont() override { return Font(14.0f); }
    Font getLabelFont(Label& label) override { return label.getFont(); }

    void positionComboBoxText(ComboBox& box, Label& label) override {
        label.setBounds(8, 1, box.getWidth() - 30, box.getHeight() - 2);
        label.setFont(getComboBoxFont(box));
    }

    void drawLinearSlider(Graphics& g, int x, int y, int width, int height, float sliderPos,
                          float, float, const Slider::SliderStyle style, Slider& slider) override {
        using namespace Tx816Theme;
        if (style == Slider::LinearVertical) {
            const float cx = (float) x + (float) width * 0.5f;
            auto groove = Rectangle<float>(cx - 2.5f, (float) y, 5.0f, (float) height);
            g.setColour(inset);
            g.fillRoundedRectangle(groove.expanded(1.0f), 3.0f);
            g.setColour(Colours::black);
            g.drawRoundedRectangle(groove.expanded(1.0f), 3.0f, 1.0f);
            g.setColour(amber.withAlpha(0.9f));
            g.fillRoundedRectangle(Rectangle<float>(cx - 2.0f, sliderPos, 4.0f, jmax(0.0f, (float) (y + height) - sliderPos)), 2.0f);
            g.setColour(silkDim.withAlpha(0.45f));
            for (int i = 0; i <= 4; ++i) {
                const float ty = (float) y + (float) height * (float) i / 4.0f;
                g.drawLine(cx + 8.0f, ty, cx + 12.0f, ty, 1.0f);
                g.drawLine(cx - 12.0f, ty, cx - 8.0f, ty, 1.0f);
            }
            auto cap = Rectangle<float>(cx - 11.0f, sliderPos - 5.0f, 22.0f, 10.0f);
            g.setColour(Colours::black.withAlpha(0.5f));
            g.fillRoundedRectangle(cap.translated(0.0f, 1.5f), 2.5f);
            g.setGradientFill(ColourGradient(Colour(0xffd9d7d0), cap.getTopLeft(), Colour(0xff8c8a84), cap.getBottomLeft(), false));
            g.fillRoundedRectangle(cap, 2.5f);
            g.setColour(Colour(0xff1b1c1d));
            g.drawRoundedRectangle(cap, 2.5f, 1.0f);
            g.drawLine(cap.getX() + 3.0f, cap.getCentreY(), cap.getRight() - 3.0f, cap.getCentreY(), 1.6f);
            return;
        }
        const float cy = (float) y + (float) height * 0.5f;
        auto groove = Rectangle<float>((float) x, cy - 2.5f, (float) width, 5.0f);
        g.setColour(inset);
        g.fillRoundedRectangle(groove.expanded(1.0f), 3.0f);
        g.setColour(Colours::black);
        g.drawRoundedRectangle(groove.expanded(1.0f), 3.0f, 1.0f);

        // Bipolar controls (pan, detune) fill from their centre detent.
        const bool bipolar = slider.getMinimum() < 0.0 && slider.getMaximum() > 0.0;
        const float originX = bipolar ? (float) x + (float) (slider.valueToProportionOfLength(0.0) * width) : (float) x;
        const float from = jmin(originX, sliderPos), to = jmax(originX, sliderPos);
        g.setColour(amber.withAlpha(slider.isEnabled() ? 0.9f : 0.3f));
        g.fillRoundedRectangle(Rectangle<float>(from, cy - 2.0f, jmax(0.0f, to - from), 4.0f), 2.0f);

        // Scale ticks: ends, quarters and the centre detent.
        g.setColour(silkDim.withAlpha(0.45f));
        for (int i = 0; i <= 4; ++i) {
            const float tx = (float) x + (float) width * (float) i / 4.0f;
            g.drawLine(tx, cy + 6.0f, tx, cy + (i == 2 ? 10.0f : 8.0f), 1.0f);
        }

        // Fader cap.
        auto cap = Rectangle<float>(sliderPos - 6.0f, cy - 9.0f, 12.0f, 18.0f);
        g.setColour(Colours::black.withAlpha(0.5f));
        g.fillRoundedRectangle(cap.translated(0.0f, 1.5f), 2.5f);
        g.setGradientFill(ColourGradient(Colour(0xffd9d7d0), cap.getTopLeft(), Colour(0xff8c8a84), cap.getBottomLeft(), false));
        g.fillRoundedRectangle(cap, 2.5f);
        g.setColour(Colour(0xff1b1c1d));
        g.drawRoundedRectangle(cap, 2.5f, 1.0f);
        g.drawLine(cap.getCentreX(), cap.getY() + 3.0f, cap.getCentreX(), cap.getBottom() - 3.0f, 1.6f);
    }

    Label* createSliderTextBox(Slider& slider) override {
        auto* label = LookAndFeel_V4::createSliderTextBox(slider);
        label->setFont(Font(13.0f, Font::bold));
        label->setJustificationType(Justification::centred);
        return label;
    }
};

// Recessed panel below the rack: one brushed plate split into titled sections.
struct DexedAudioProcessorEditor::Tx816ModulePanel : public Component {
    struct Section { Rectangle<int> area; String title; };
    Array<Section> sections;

    void paint(Graphics& g) override {
        using namespace Tx816Theme;
        auto bounds = getLocalBounds().toFloat();
        g.setGradientFill(ColourGradient(Colour(0xff26292c), bounds.getTopLeft(), Colour(0xff141617), bounds.getBottomLeft(), false));
        g.fillRoundedRectangle(bounds, 5.0f);
        g.setColour(Colour(0xff050606));
        g.drawRoundedRectangle(bounds.reduced(0.5f), 5.0f, 1.5f);
        g.setColour(Colours::white.withAlpha(0.06f));
        g.drawLine(8.0f, 1.5f, bounds.getRight() - 8.0f, 1.5f, 1.0f);

        for (const auto& section : sections) {
            auto r = section.area.toFloat();
            g.setColour(Colour(0xff141516));
            g.fillRoundedRectangle(r, 4.0f);
            g.setColour(Colour(0xff050606));
            g.drawRoundedRectangle(r, 4.0f, 1.2f);
            g.setColour(Colours::white.withAlpha(0.05f));
            g.drawLine(r.getX() + 4.0f, r.getBottom() + 0.5f, r.getRight() - 4.0f, r.getBottom() + 0.5f, 1.0f);

            auto title = r.reduced(12.0f, 0.0f).withHeight(22.0f);
            Font f(11.5f, Font::bold);
            f.setExtraKerningFactor(0.14f);
            g.setFont(f);
            g.setColour(amber);
            g.fillRect(Rectangle<float>(title.getX(), title.getCentreY() - 4.0f, 3.0f, 8.0f));
            g.setColour(silk);
            g.drawText(section.title, title.withTrimmedLeft(9.0f), Justification::centredLeft, false);
            g.setColour(Colours::white.withAlpha(0.08f));
            g.drawLine(title.getX(), title.getBottom(), title.getRight(), title.getBottom(), 1.0f);
        }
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
    tx816Rack.setSlotActionCallback([this](int slot, int action) {
        // TF1 front-panel switches: SW1/SW2 step the program, SW3 toggles
        // COMMON/INDIVIDUAL, the MEMORY PROTECT LED toggles protection.
        if (action == Tx816RackComponent::actionProgramUp || action == Tx816RackComponent::actionProgramDown) {
            if (slot != processor->tx816Rack.selectedSlot)
                processor->setTx816SelectedSlot(slot);
            const int step = action == Tx816RackComponent::actionProgramUp ? 1 : -1;
            const int program = (processor->tx816Rack.slots[(size_t) slot].program + step + 32) % 32;
            processor->setTx816SlotProgram(slot, program);
        } else {
            processor->handleTx816SlotAction(slot, action);
        }
        updateModuleControls();
        updateUI();
        tx816Rack.repaint();
    });
    frameComponent.addAndMakeVisible(globalVolumeLabel);
    globalVolumeLabel.setText("MASTER VOLUME", dontSendNotification);
    globalVolumeLabel.setColour(Label::textColourId, Tx816Theme::silk);
    globalVolumeLabel.setFont(Tx816ControlsLookAndFeel::labelFont(11.5f));
    globalVolumeLabel.setJustificationType(Justification::centredLeft);

    frameComponent.addAndMakeVisible(globalVolumeSlider);
    globalVolumeSlider.setLookAndFeel(tx816ControlsLookAndFeel.get());
    globalVolumeSlider.setSliderStyle(Slider::LinearHorizontal);
    globalVolumeSlider.setTextBoxStyle(Slider::TextBoxRight, false, 52, 20);
    globalVolumeSlider.setRange(0.0, 1.0, 0.01); // the processor clamps the rack master to 0..1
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
        label.setColour(Label::textColourId, Tx816Theme::silkDim);
        label.setFont(Tx816ControlsLookAndFeel::labelFont(11.5f));
        label.setJustificationType(Justification::centredLeft);
    };

    addLabel(moduleTitleLabel, "TF1");
    moduleTitleLabel.setFont(Font(21.0f, Font::bold));
    moduleTitleLabel.setColour(Label::textColourId, Tx816Theme::silk);
    addLabel(programLabel, "PROGRAM");
    addLabel(panLabel, "PAN");
    addLabel(tuneLabel, "DETUNE");
    addLabel(volumeLabel, "VOLUME");
    addLabel(cloneLabel, "CLONE TO");
    addLabel(modulePresetLabel, "TF1 PRESET");
    frameComponent.addAndMakeVisible(uiScaleLabel);
    uiScaleLabel.setText("SCALE", dontSendNotification);
    uiScaleLabel.setColour(Label::textColourId, Tx816Theme::silk);
    uiScaleLabel.setFont(Tx816ControlsLookAndFeel::labelFont(11.5f));
    uiScaleLabel.setJustificationType(Justification::centredRight);

    moduleDropdown->addAndMakeVisible(moduleProgram);
    moduleProgram.addListener(this);
    frameComponent.addAndMakeVisible(masterPresetLabel);
    masterPresetLabel.setText("MASTER PRESET", dontSendNotification);
    masterPresetLabel.setColour(Label::textColourId, Tx816Theme::silk);
    masterPresetLabel.setFont(Tx816ControlsLookAndFeel::labelFont(11.5f));
    masterPresetLabel.setJustificationType(Justification::centredLeft);
    frameComponent.addAndMakeVisible(masterPreset);
    masterPreset.setLookAndFeel(tx816ControlsLookAndFeel.get());
    masterPreset.addListener(this);
    moduleDropdown->addAndMakeVisible(modulePreset);
    modulePreset.addListener(this);

    moduleDropdown->addAndMakeVisible(cloneTarget);
    for (int i = 0; i < Tx816RackState::numSlots; ++i)
        cloneTarget.addItem("TF1-" + String(i + 1), i + 1);

    moduleDropdown->addAndMakeVisible(hwStageLabel);
    hwStageLabel.setText("OUTPUT STAGE (ALL TF1)", dontSendNotification);
    hwStageLabel.setColour(Label::textColourId, Tx816Theme::silkDim);
    hwStageLabel.setFont(Tx816ControlsLookAndFeel::labelFont(11.0f));
    hwStageLabel.setJustificationType(Justification::centredLeft);
    moduleDropdown->addAndMakeVisible(hwDacMode);
    hwDacMode.addItem("DAC 12-bit + scaler", 1);
    hwDacMode.addItem("DAC ideal 15-bit", 2);
    moduleDropdown->addAndMakeVisible(hwCompander);
    hwCompander.addItem("Scaler: perfect", 1);
    hwCompander.addItem("Scaler: 1% parts", 2);
    hwCompander.addItem("Scaler: worn unit", 3);
    moduleDropdown->addAndMakeVisible(hwNoise);
    hwNoise.addItem("Noise off", 1);
    hwNoise.addItem("Noise -96 dB", 2);
    hwNoise.addItem("Noise -90 dB", 3);
    hwNoise.addItem("Noise -84 dB", 4);
    hwNoise.addItem("Noise -78 dB", 5);
    moduleDropdown->addAndMakeVisible(hwTdmButton);
    hwTdmButton.setButtonText("TDM MIX");
    hwDacMode.setTooltip("BA9221 12-bit DAC with the 2-bit analog scaler (original), or an ideal 15-bit converter");
    hwCompander.setTooltip("Gain mismatch of the /2 /4 /8 scaler taps: the subtle DX7 'fizz' on decays");
    hwNoise.setTooltip("Analog noise floor of each TF1 output, independent per module");
    hwTdmButton.setTooltip("Voices latched in their own 1/16-sample slot of the OPS time multiplex");
    hwDacMode.onChange = [this] { applyHardwareOptionsFromControls(); };
    hwCompander.onChange = [this] { applyHardwareOptionsFromControls(); };
    hwNoise.onChange = [this] { applyHardwareOptionsFromControls(); };
    hwTdmButton.onClick = [this] { applyHardwareOptionsFromControls(); };
    frameComponent.addAndMakeVisible(uiScale);
    uiScale.setLookAndFeel(tx816ControlsLookAndFeel.get());
    uiScale.setTooltip("Interface scale");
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
    setupButton(unloadModuleButton, "UNLOAD");
    setupButton(cloneModuleButton, "CLONE");
    setupButton(loadCartButton, "LOAD CART");
    setupButton(globalStackButton, "UNISON STACK (ALL 8)");
    setupButton(advancedButton, "ADVANCED EDITOR");
    loadModuleButton.setTooltip("Install this TF1 in the mix");
    unloadModuleButton.setTooltip("Remove this TF1 from the mix (NO VOICE)");
    loadCartButton.setTooltip("Load a DX7 32-voice cartridge (.syx) into this TF1");
    globalStackButton.setTooltip("Copy this TF1's cartridge, program and Function bank to all eight modules");
    resetModuleButton.setTooltip("Volume 1.00, Pan centre, Detune 0");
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
    rackReverbButton.setTooltip("Optional post-engine ambience on all eight TF1s");
    globalLimiterButton.setTooltip("Sample-accurate stereo peak limiter at 0.98 on the rack sum");

    moduleDropdown->addAndMakeVisible(moduleReverbButton);
    moduleReverbButton.setButtonText("REVERB");
    moduleReverbButton.setTooltip("Optional post-engine ambience on this TF1 only");
    moduleReverbButton.onClick = [this] {
        if (updatingModuleControls)
            return;
        processor->setTx816SlotReverb(processor->tx816Rack.selectedSlot, moduleReverbButton.getToggleState());
        updateModuleControls();
        tx816Rack.repaint();
    };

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
    tuneSlider.setTextValueSuffix(" c");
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

    // Velocity for the on-screen keyboard: fixed value, or TOUCH = from where
    // the key is clicked (top of the key soft, bottom loud).
    frameComponent.addAndMakeVisible(keyboardVelocityLabel);
    keyboardVelocityLabel.setText("VELOCITY", dontSendNotification);
    keyboardVelocityLabel.setFont(Tx816ControlsLookAndFeel::labelFont(11.0f));
    keyboardVelocityLabel.setColour(Label::textColourId, Tx816Theme::silk);
    keyboardVelocityLabel.setJustificationType(Justification::centred);
    frameComponent.addAndMakeVisible(keyboardVelocitySlider);
    keyboardVelocitySlider.setLookAndFeel(tx816ControlsLookAndFeel.get());
    keyboardVelocitySlider.setSliderStyle(Slider::LinearVertical);
    keyboardVelocitySlider.setTextBoxStyle(Slider::TextBoxRight, false, 44, 20);
    keyboardVelocitySlider.setRange(1.0, 127.0, 1.0);
    keyboardVelocitySlider.setDoubleClickReturnValue(true, 100.0);
    keyboardVelocitySlider.setValue(processor->tx816KeyboardVelocity, dontSendNotification);
    keyboardVelocitySlider.setTooltip("MIDI velocity sent by the on-screen keyboard (double-click: 100)");
    keyboardVelocitySlider.onValueChange = [this] { applyKeyboardVelocity(); };
    frameComponent.addAndMakeVisible(keyboardTouchButton);
    keyboardTouchButton.setLookAndFeel(tx816ControlsLookAndFeel.get());
    keyboardTouchButton.setButtonText("TOUCH");
    keyboardTouchButton.setToggleState(processor->tx816KeyboardTouch, dontSendNotification);
    keyboardTouchButton.setTooltip("Velocity from the click position on the key: top soft, bottom loud");
    keyboardTouchButton.onClick = [this] { applyKeyboardVelocity(); };
    applyKeyboardVelocity();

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

    // MASTER plate in the rack frame (x 34..284, y 140..330 of the rack).
    auto masterControls = rackArea.reduced(34, 0).withWidth(250);
    auto masterRow = [&](int y, int h) { return masterControls.withY(rackArea.getY() + y).withHeight(h); };
    masterPresetLabel.setBounds(masterRow(140, 14));
    masterPreset.setBounds(masterRow(155, 26));
    {
        auto r = masterRow(185, 22);
        masterImportButton.setBounds(r.removeFromLeft(121));
        masterExportButton.setBounds(r.withTrimmedLeft(8));
    }
    globalVolumeLabel.setBounds(masterRow(212, 14));
    globalVolumeSlider.setBounds(masterRow(226, 24));
    {
        auto r = masterRow(255, 22);
        globalLimiterButton.setBounds(r.removeFromLeft(121));
        rackReverbButton.setBounds(r.withTrimmedLeft(8));
    }
    {
        auto r = masterRow(282, 22);
        helpButton.setBounds(r.removeFromLeft(121));
        r.removeFromLeft(8);
        uiScaleLabel.setBounds(r.removeFromLeft(46));
        uiScale.setBounds(r.withTrimmedLeft(6));
    }
    {
        auto r = masterRow(309, 22);
        controlsVisibleButton.setBounds(r.removeFromLeft(121));
        keyboardVisibleButton.setBounds(r.withTrimmedLeft(8));
    }

    if (showRackControls)
        moduleDropdown->setBounds(area.removeFromTop(TX816_DROPDOWN_HEIGHT).reduced(0, 12));
    moduleDropdown->setVisible(showRackControls);

    // Module panel: title strip, then VOICE | MIXER | RACK sections.
    auto d = moduleDropdown->getLocalBounds().reduced(18, 12);
    moduleTitleLabel.setBounds(d.removeFromTop(30).withTrimmedLeft(4));
    d.removeFromTop(6);

    auto voice = d.removeFromLeft(500);
    d.removeFromLeft(16);
    auto mixer = d.removeFromLeft(450);
    d.removeFromLeft(16);
    auto rack = d;
    moduleDropdown->sections.clearQuick();
    moduleDropdown->sections.add({ voice, "VOICE" });
    moduleDropdown->sections.add({ mixer, "MIXER" });
    moduleDropdown->sections.add({ rack, "RACK" });
    moduleDropdown->repaint();

    const int rowH = 28;
    {
        auto c = voice.reduced(14, 0).withTrimmedTop(30);
        programLabel.setBounds(c.removeFromTop(14));
        moduleProgram.setBounds(c.removeFromTop(rowH));
        c.removeFromTop(8);
        modulePresetLabel.setBounds(c.removeFromTop(14));
        auto presetRow = c.removeFromTop(rowH);
        moduleExportButton.setBounds(presetRow.removeFromRight(78));
        presetRow.removeFromRight(6);
        moduleImportButton.setBounds(presetRow.removeFromRight(78));
        presetRow.removeFromRight(6);
        modulePreset.setBounds(presetRow);
        c.removeFromTop(12);
        auto r = c.removeFromTop(rowH);
        const int w = (r.getWidth() - 3 * 6) / 4;
        loadCartButton.setBounds(r.removeFromLeft(w)); r.removeFromLeft(6);
        advancedButton.setBounds(r.removeFromLeft(w + 20)); r.removeFromLeft(6);
        loadModuleButton.setBounds(r.removeFromLeft(w - 10)); r.removeFromLeft(6);
        unloadModuleButton.setBounds(r);
    }
    {
        auto c = mixer.reduced(14, 0).withTrimmedTop(32);
        auto sliderRow = [&](Label& label, Slider& slider) {
            auto r = c.removeFromTop(32);
            label.setBounds(r.removeFromLeft(66));
            slider.setBounds(r);
            c.removeFromTop(4);
        };
        sliderRow(volumeLabel, volumeSlider);
        sliderRow(panLabel, panSlider);
        sliderRow(tuneLabel, tuneSlider);
        c.removeFromTop(6);
        auto r = c.removeFromTop(rowH);
        moduleReverbButton.setBounds(r.removeFromLeft(150));
        resetModuleButton.setBounds(r.removeFromRight(150));
    }
    {
        auto c = rack.reduced(14, 0).withTrimmedTop(30);
        globalStackButton.setBounds(c.removeFromTop(rowH));
        c.removeFromTop(8);
        auto r = c.removeFromTop(rowH);
        cloneLabel.setBounds(r.removeFromLeft(70));
        cloneModuleButton.setBounds(r.removeFromRight(90));
        r.removeFromRight(6);
        cloneTarget.setBounds(r);
        c.removeFromTop(8);
        hwStageLabel.setBounds(c.removeFromTop(14));
        r = c.removeFromTop(26);
        hwTdmButton.setBounds(r.removeFromRight(112));
        r.removeFromRight(6);
        hwDacMode.setBounds(r);
        c.removeFromTop(6);
        r = c.removeFromTop(26);
        const int half = (r.getWidth() - 6) / 2;
        hwCompander.setBounds(r.removeFromLeft(half));
        hwNoise.setBounds(r.withTrimmedLeft(6));
    }

    if (showRackKeyboard) {
        auto keyboardArea = area.removeFromBottom(TX816_KEYBOARD_HEIGHT).reduced(0, 8);
        midiKeyboard.setBounds(keyboardArea.withSizeKeepingCentre(jmin(1200, keyboardArea.getWidth()), keyboardArea.getHeight()));
        auto left = keyboardArea.withWidth(midiKeyboard.getX() - keyboardArea.getX() - 8);
        keyboardVelocityLabel.setBounds(left.removeFromTop(16));
        keyboardVelocitySlider.setBounds(left.reduced(0, 2));
        auto right = keyboardArea.withLeft(midiKeyboard.getRight() + 8);
        keyboardTouchButton.setBounds(right.withSizeKeepingCentre(right.getWidth(), 26).withY(right.getY() + 16));
    }
    midiKeyboard.setVisible(showRackKeyboard);
    keyboardVelocityLabel.setVisible(showRackKeyboard);
    keyboardVelocitySlider.setVisible(showRackKeyboard);
    keyboardTouchButton.setVisible(showRackKeyboard);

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

        if (rackPreset && menu.getSelectedId() < DexedAudioProcessor::getNumTx816BuiltinRackPresets() + 2) {
            processor->loadTx816BuiltinRackPreset(menu.getSelectedId() - 2, moduleProgram.getSelectedId() - 1);
            updateModuleControls();
            return;
        }

        Array<File> presets;
        processor->getTx816PresetDirectory(rackPreset).findChildFiles(presets, File::findFiles, false,
                                                                        rackPreset ? "*.tx816rack" : "*.tx816tf1");
        std::sort(presets.begin(), presets.end(), [] (const File& a, const File& b) { return a.getFileName() < b.getFileName(); });
        const int fileIndex = menu.getSelectedId() - (rackPreset ? DexedAudioProcessor::getNumTx816BuiltinRackPresets() + 2 : 2);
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

    moduleTitleLabel.setText("TF1-" + String(slot + 1) + "   " + String(tf1.program + 1).paddedLeft('0', 2) + "  " + tf1.name.toUpperCase()
                             + (tf1.enabled ? String() : String("   (NOT LOADED)")), dontSendNotification);
    loadModuleButton.setButtonText(tf1.enabled ? "LOADED" : "LOAD");
    if (advancedEditorWindow != nullptr)
        advancedEditorWindow->setName("TF1-" + String(slot + 1) + " Advanced Dexed Editor");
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
    moduleReverbButton.setToggleState(tf1.reverbEnabled, dontSendNotification);

    const auto& hw = processor->tx816Rack.hardwareOptions;
    hwDacMode.setSelectedId(hw.dacMode == 1 ? 2 : 1, dontSendNotification);
    hwCompander.setSelectedId(hw.companderError <= 0.0f ? 1 : (hw.companderError <= 1.0f ? 2 : 3), dontSendNotification);
    const int noiseId = hw.noiseFloorDb <= -120.0f ? 1 : hw.noiseFloorDb <= -93.0f ? 2 : hw.noiseFloorDb <= -87.0f ? 3 : hw.noiseFloorDb <= -81.0f ? 4 : 5;
    hwNoise.setSelectedId(noiseId, dontSendNotification);
    hwTdmButton.setToggleState(hw.tdmMix, dontSendNotification);
    hwCompander.setEnabled(hw.dacMode == 0);

    updatingModuleControls = false;
}

void DexedAudioProcessorEditor::applyKeyboardVelocity()
{
    processor->tx816KeyboardVelocity = juce::jlimit(1, 127, (int) keyboardVelocitySlider.getValue());
    processor->tx816KeyboardTouch = keyboardTouchButton.getToggleState();
    // JUCE maps the velocity to 1..127 when the note is sent; in touch mode the
    // vertical position on the key scales it (top soft, bottom = this value).
    midiKeyboard.setVelocity((float) processor->tx816KeyboardVelocity / 127.0f, processor->tx816KeyboardTouch);
    keyboardVelocitySlider.setEnabled(true);
}

void DexedAudioProcessorEditor::applyHardwareOptionsFromControls()
{
    if (updatingModuleControls)
        return;
    // The audio thread pushes these rack-wide options into every TF1 engine at
    // the start of each block (only changes are applied).
    Tx816HardwareOptions hw = processor->tx816Rack.hardwareOptions;
    hw.dacMode = hwDacMode.getSelectedId() == 2 ? 1 : 0;
    static const float compander[] = { 0.0f, 1.0f, 2.0f };
    hw.companderError = compander[juce::jlimit(0, 2, hwCompander.getSelectedId() - 1)];
    static const float noise[] = { -120.0f, -96.0f, -90.0f, -84.0f, -78.0f };
    hw.noiseFloorDb = noise[juce::jlimit(0, 4, hwNoise.getSelectedId() - 1)];
    hw.tdmMix = hwTdmButton.getToggleState();
    processor->tx816Rack.hardwareOptions = hw;
    hwCompander.setEnabled(hw.dacMode == 0);
}

void DexedAudioProcessorEditor::rebuildCustomPresetMenus()
{
    const auto rebuild = [this](ComboBox& menu, bool rackPreset) {
        menu.clear(dontSendNotification);
        menu.addItem(rackPreset ? "Select master preset..." : "Select TF1 preset...", 1);
        if (rackPreset) {
            const int count = DexedAudioProcessor::getNumTx816BuiltinRackPresets();
            for (const char* category : { "Accurate", "Raw", "Neutral", "Creative" }) {
                menu.addSectionHeading(String(category).toUpperCase());
                for (int i = 0; i < count; ++i)
                    if (DexedAudioProcessor::getTx816BuiltinRackPresetCategory(i) == category)
                        menu.addItem(DexedAudioProcessor::getTx816BuiltinRackPresetName(i), i + 2);
            }
            menu.addSectionHeading("CUSTOM");
        }
        Array<File> presets;
        processor->getTx816PresetDirectory(rackPreset).findChildFiles(presets, File::findFiles, false,
                                                                        rackPreset ? "*.tx816rack" : "*.tx816tf1");
        std::sort(presets.begin(), presets.end(), [] (const File& a, const File& b) { return a.getFileName() < b.getFileName(); });
        for (int i = 0; i < presets.size(); ++i)
            menu.addItem(presets.getReference(i).getFileNameWithoutExtension(), i + (rackPreset ? DexedAudioProcessor::getNumTx816BuiltinRackPresets() + 2 : 2));
        // Keep the loaded preset visible in the field ("*" = edited since).
        const String loaded = rackPreset ? processor->tx816MasterPresetName
                                         : processor->tx816ModulePresetNames[(size_t) processor->tx816Rack.selectedSlot];
        int loadedId = 1;
        for (int i = 0; i < menu.getNumItems(); ++i)
            if (loaded.isNotEmpty() && menu.getItemText(i) == loaded)
                loadedId = menu.getItemId(i);
        menu.setSelectedId(loadedId, dontSendNotification);
        if (rackPreset && loadedId != 1 && processor->tx816MasterPresetEdited)
            menu.setText(loaded + "  *", dontSendNotification);
    };
    rebuild(masterPreset, true);
    rebuild(modulePreset, false);
}

void DexedAudioProcessorEditor::showTx816Help()
{
    const String text = "RACK FRAME\n"
        "The upper rack is eight TF1 FM tone generators in a TX816-style frame. Click a TF1 to select it. OUT SLOT shows the selected module; OUTPUT is the summed rack meter and MIDI IN lights on COMMON MIDI activity. Each TF1 shows its program on a 2-digit LED display (\"--\" when not loaded, \"Er\" on error) and has COMMON, INDIVIDUAL, MEMORY PROTECT and PARAMETER CHANGE LEDs. SW1 and SW2 step the program up and down, SW3 switches COMMON/INDIVIDUAL MIDI reception, and clicking MEM PROTECT toggles memory protection. MUTE/SOLO and the per-module OUTPUT meter are mixer conveniences.\n\n"
        "SOUND ENGINE\n"
        "Every TF1 is an isolated Synth_Dexed/MiniDexed MKI engine running in a fixed 49.096354 kHz domain derived from the documented 9.4265 MHz TF1 master clock. Host-rate conversion happens after the raw module path, so envelope, LFO, portamento and oscillator timing no longer change with the DAW sample rate. Poly mode is the TF1's 16 voices with first-note priority; mono mode uses last-note priority. Each program owns its Function state (including the eight-step output attenuator); TUNE MASTER PITCH (1.2-cent steps) is module-wide, as on the hardware. Volume, constant-power pan and the rack master remain modern external mixer controls. RACK LIMITER and REVERB are optional post-engine additions.\n\n"
        "MODULE CONTROLS\n"
        "LOAD installs the selected TF1 in the mix; UNLOAD returns it to NO VOICE. LOAD CART imports a DX7 32-voice cartridge. PROGRAM selects P01-P32 in that cartridge. VOLUME, PAN and DETUNE are the selected TF1 rack-mixer controls. DETUNE is a continuous modern post-Function pitch offset and never edits the Yamaha master-tune memory. RESET returns Volume, Pan and Detune to their neutral defaults. Double-click or right-click any of those sliders to reset that slider. CLONE copies its cartridge, voice and front-panel state to the chosen destination.\n\n"
        "UNISON AND LEVEL\n"
        "UNISON STACK copies the selected cartridge, program and complete Function bank into all eight independent TF1s, enables COMMON routing and sets every TF1 mixer level to the safe stacking value. It preserves the current rack preset's pan, detune, reverb and RACK LIMITER settings. RACK LIMITER is an independent modern post-sum option: a sample-accurate, stereo-linked peak limiter with instant attack and an 80 ms release, ceiling 0.98, bit-transparent below the ceiling. Muting or soloing excludes a TF1 from the mix without stopping its internal clock, envelopes or phase. CLONE TO defaults to the next TF1 on the right, wrapping TF1-8 back to TF1-1.\n\n"
        "EFFECTS\n"
        "REVERB ALL in the MASTER section switches the optional post-engine ambience on all eight TF1s; REVERB in the MIXER section switches it for the selected TF1 only (its REVERB LED on the rack shows the state). HELP, SCALE, CONTROLS and KEYBOARD live in the MASTER section.\n\n"
        "PRESETS, DISPLAY AND SCALE\n"
        "MASTER PRESET built-ins are grouped as ACCURATE (period studio stacks on the TF1's own 1.2-cent tune steps, symmetric around concert pitch, with the original output stage), RAW (no pan or detune, or a clean converter), NEUTRAL (stereo placement only, no detune) and CREATIVE (wide mirrors, ensemble detune, reverb, a worn unit). Detunes are kept small and centred (no two modules more than 15 cents apart) so stacks thicken without turning honky-tonk; in the hardware model each TF1 also has its own crystal, so even 0-cent stacks drift slowly like real modules. The field shows the loaded preset, with * once the mixer is edited. They change pan, detune and in some cases reverb and the output stage - never voices, cartridges or Function memories. "
        "TX816 RAW centres the rack Pan and modern Detune controls without changing loaded TF1 content, reverb state, limiter state or internal master tune. The 0.14 per-module level used by UNISON STACK is external mixer headroom for combining eight mono outputs without clipping; it does not alter the internal TF1 engine. Wide Sound uses Pan -0.25, -0.50, -0.75, -1.00, +0.25, +0.50, +0.75, +1.00 with every Detune at 0.0: the width comes from pan and from each module's own oscillator phase, so it stays solid in mono without beating. TX816 Manual Chorus applies Yamaha's own owner's-manual recipe: module 1 at concert pitch and modules 2-8 at 3, 6, 9, 12, 15, 18 and 21 tuning steps of 1.2 cents, panned from left (module 1) to right (module 8). Stereo Pairs sends odd modules hard left and even modules hard right, and Console Spread fans modules 1-8 evenly across the stereo field, both with every Detune at 0 - the two classic ways the eight mono XLR outputs were patched into a desk. Every TF1 runs the hardware model: 16-voice first-note-priority polyphony, YM21280 carrier (COM) compensation, per-voice floating 12-bit DAC word, sample-and-hold plus 16 kHz reconstruction filter, free-running oscillator phase from each module's own power-on, an independent LFO per module, and a per-module analog output stage (coupling high-pass, smooth asymmetric op-amp curve, component tolerances). Modules start notes sample-aligned, so stacks sum coherently and fat in the bass - no comb filtering, flanging or chorus unless you detune them yourself. OUTPUT STAGE (module panel) sets the rack-wide converter model, based on Ken Shirriff's reverse-engineering of the DX7 output circuitry: \"DAC 12-bit + scaler\" is the original BA9221 12-bit DAC whose 2-bit analog scaler (/1, /2, /4, /8) adds resolution to quiet signals; \"Scaler\" sets the resistor mismatch between those ranges (each TF1 gets its own), heard as the faint fizz on decays; TDM mix latches every voice in its own 1/16-sample slot of the OPS multiplex (order 1,13,5,11,3,15,7,10,2,14,6,12,4,16,8,9) instead of summing them digitally; Noise adds an independent analog noise floor to each module output. ATTENUATE OUTPUT LEVEL uses the manual's 5 dB steps. RACK PRESET IMPORT/EXPORT stores rack/mixer state only and never changes voices, cartridges, banks or TF1 Function Memories. TF1 PRESET IMPORT/EXPORT stores cartridge, voice and all 32 Function Memories. The red P01-P32 display is the active voice number. CONTROLS and KEYBOARD hide/show their sections. VELOCITY (left of the on-screen keyboard) sets the MIDI velocity the keyboard sends; with TOUCH on, the click position on the key sets it (top of the key soft, bottom at the VELOCITY value). As on the hardware, velocity only changes the sound of operators whose KEY VELOCITY SENSITIVITY is above 0, through the DX7 velocity curve. In the hardware model the TF1 output stage adds +6 dB make-up gain after COM carrier compensation, so two-carrier voices sit at Dexed level and multi-carrier algorithms keep the hardware balance. SCALE (MASTER section) changes the fixed complete-interface scale; there is no free resize handle. ADVANCED EDITOR is bidirectional: its program, cartridge and parameter edits immediately update the selected TF1 rack display and controls; a temporary asterisk marks an edited selected program.\n\nPROJECT LINKS\nUse the links below for the upstream projects that informed TX816: Dexed, MiniDexed, msfa and Mixomo/Dexed-TX816.\n\nCREDITS\nDevelopment and TX816 integration: Mixomo\nhttps://github.com/Mixomo/Dexed-TX816\n\nLICENSES\nTX816 and the inherited Dexed/MiniDexed GPL components: GNU General Public License v3.0 or later; see the repository LICENSE.\nSynth_Dexed/MiniDexed and msfa files retain their upstream GPL-3.0 and Apache-2.0 notices where marked in source.\nJUCE 7: JUCE End User Licence Agreement, with AGPLv3 or commercial licensing; some JUCE modules are ISC-licensed as marked.\nVST3 SDK: Steinberg VST3 License or GPLv3, according to libs/vst3sdk/LICENSE.txt.\nMTS-ESP Client: permissive MIT-style license, copyright ODDSound Ltd.\nC++/CMake/MSVC: build language and toolchain credits; their respective compiler/build-system licenses apply.";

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
