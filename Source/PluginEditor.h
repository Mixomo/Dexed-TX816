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
 */

#ifndef PLUGINEDITOR_H_INCLUDED
#define PLUGINEDITOR_H_INCLUDED

#include "JuceHeader.h"
#include "PluginProcessor.h"
#include "OperatorEditor.h"
#include "GlobalEditor.h"
#include "DXComponents.h"
#include "DXLookNFeel.h"
#include "CartManager.h"
#include "Tx816RackComponent.h"

//==============================================================================
/**
*/
class DexedAudioProcessorEditor  : public AudioProcessorEditor, public ComboBox::Listener, public Button::Listener,
                                   public Slider::Listener, public Timer,
                                   public FileDragAndDropTarget, public KeyListener, public MouseListener {
    MidiKeyboardComponent midiKeyboard;
    OperatorEditor operators[6];
    Colour background;
    CartManager cartManager;
    // This cover is used to disable main window when cart manager is shown
    Component cartManagerCover;

    SharedResourcePointer<DXLookNFeel> lookAndFeel;
    struct Tx816ControlsLookAndFeel;
    struct Tx816ModulePanel;
    std::unique_ptr<Tx816ControlsLookAndFeel> tx816ControlsLookAndFeel;
    std::unique_ptr<Tx816ModulePanel> moduleDropdown;
    std::unique_ptr<juce::DialogWindow> dexedParameterDialog;
    #ifdef DEXED_EVENT_DEBUG
        FocusLogger focusLogger;
    #endif

    void resetSize();
    void resized() override;
    void buttonClicked(Button* button) override;
    void sliderValueChanged(Slider* slider) override;
    void mouseDown(const MouseEvent& event) override;
    void updateModuleControls();
    void rebuildCustomPresetMenus();
    void showTx816Help();
    void openAdvancedEditor();
    void hideAdvancedEditor();
    int currentLogicalHeight() const;
    void applyUiScalePreset(float scale);

    Component frameComponent;
    Tx816RackComponent tx816Rack;
    Component advancedPanel;
    std::unique_ptr<juce::DialogWindow> advancedEditorWindow;

    Label moduleTitleLabel;
    Label programLabel;
    Label panLabel;
    Label tuneLabel;
    Label volumeLabel;
    Label cloneLabel;
    Label globalVolumeLabel;
    Label masterPresetLabel;
    Label modulePresetLabel;
    Label uiScaleLabel;
    ComboBox moduleProgram;
    ComboBox masterPreset;
    ComboBox modulePreset;
    ComboBox cloneTarget;
    // TF1 output-stage emulation (rack-wide).
    Label hwStageLabel;
    ComboBox hwDacMode;
    ComboBox hwCompander;
    ComboBox hwNoise;
    ToggleButton hwTdmButton;
    ToggleButton moduleReverbButton;
    Label keyboardVelocityLabel;
    Slider keyboardVelocitySlider;
    ToggleButton keyboardTouchButton;
    void applyKeyboardVelocity();
    void applyHardwareOptionsFromControls();
    ComboBox uiScale;
    TextButton loadModuleButton;
    TextButton unloadModuleButton;
    TextButton cloneModuleButton;
    TextButton loadCartButton;
    TextButton globalStackButton;
    TextButton advancedButton;
    TextButton masterImportButton;
    TextButton masterExportButton;
    TextButton moduleImportButton;
    TextButton moduleExportButton;
    TextButton helpButton;
    TextButton rackReverbButton;
    TextButton resetModuleButton;
    ToggleButton controlsVisibleButton;
    ToggleButton keyboardVisibleButton;
    ToggleButton globalLimiterButton;
    Slider panSlider;
    Slider tuneSlider;
    Slider volumeSlider;
    Slider globalVolumeSlider;
    bool updatingModuleControls = false;
    bool showRackControls = true;
    bool showRackKeyboard = true;
public:
    DexedAudioProcessor *processor;
    GlobalEditor global;
    
    DexedAudioProcessorEditor (DexedAudioProcessor* ownerFilter);
    ~DexedAudioProcessorEditor();
    virtual void timerCallback() override;

    virtual void paint (Graphics& g) override;
    virtual void comboBoxChanged (ComboBox* comboBoxThatHasChanged) override;
    void updateUI();
    void rebuildProgramCombobox();
    void loadCart(File file);
    void saveCart();
    void initProgram();
    void storeProgram();
    void cartShow();
    void parmShow();
    void tuningShow();
    void discoverMidiCC(Ctrl *ctrl);

    static float getLargestScaleFactor();
    void resetZoomFactor();

    virtual bool isInterestedInFileDrag (const StringArray &files) override;
    virtual void filesDropped (const StringArray &files, int x, int y ) override;
    std::unique_ptr<ComponentTraverser> createFocusTraverser() override;

    bool keyPressed(const KeyPress& key, Component* originatingComponent) override;

    static const int WINDOW_SIZE_X = 1440;
    static const int TX816_RACK_HEIGHT = 390;
    static const int TX816_DROPDOWN_HEIGHT = 270;
    static const int TX816_KEYBOARD_HEIGHT = 124;
    static const int ADVANCED_EDITOR_HEIGHT = 674;
    static const int WINDOW_SIZE_Y = TX816_RACK_HEIGHT + TX816_DROPDOWN_HEIGHT + TX816_KEYBOARD_HEIGHT + 36;
};


#endif  // PLUGINEDITOR_H_INCLUDED
