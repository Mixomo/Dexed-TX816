set(BaseTargetName TX816)

set(DEXED_JUCE_FORMATS VST3)

message(STATUS "Building TX816 in formats: ${DEXED_JUCE_FORMATS}")

set(TX816_SOURCES
	AlgoDisplay.cpp
	CartManager.cpp
	DXComponents.cpp
	DXLookNFeel.cpp
	EngineMkI.cpp
	EngineOpl.cpp
	GlobalEditor.cpp
	OperatorEditor.cpp
	ParamDialog.cpp
	PluginData.cpp
	PluginEditor.cpp
	PluginFx.cpp
	PluginParam.cpp
	PluginProcessor.cpp
	ProgramListBox.cpp
	SysexComm.cpp
	TuningShow.cpp
	Tx816RackComponent.cpp
	Tx816RackState.cpp
	Tx816Tf1Engine.cpp
	VUMeter.cpp
        msfa/dx7note.cc
        msfa/env.cc
        msfa/exp2.cc
        msfa/fm_core.cc
        msfa/fm_op_kernel.cc
        msfa/freqlut.cc
        msfa/lfo.cc
        msfa/pitchenv.cc
        msfa/sin.cc
        msfa/tuning.cc
        msfa/porta.cpp

    # until MTS-ESP has is own cmake project
    ../libs/MTS-ESP/Client/libMTSClient.cpp
)

set(MINIDEXED_SOURCES
    minidexed/PluginFx.cpp
    minidexed/dexed.cpp
    minidexed/dx7note.cpp
    minidexed/env.cpp
    minidexed/exp2.cpp
    minidexed/fm_core.cpp
    minidexed/fm_op_kernel.cpp
    minidexed/freqlut.cpp
    minidexed/lfo.cpp
    minidexed/pitchenv.cpp
    minidexed/porta.cpp
    minidexed/sin.cpp
    minidexed/EngineMkI.cpp
    minidexed/EngineOpl.cpp
    minidexed/EngineMsfa.cpp
    MiniDexedCore.cpp
)

list(APPEND TX816_SOURCES ${MINIDEXED_SOURCES})

set(MINIDEXED_SYMBOL_RENAMES
    "AlignedBuf=MiniDexedAlignedBuf"
    "Compressor=MiniDexedCompressor"
    "Controllers=MiniDexedControllers"
    "Dexed=MiniDexedDexed"
    "Dx7Note=MiniDexedDx7Note"
    "EngineMkI=MiniDexedEngineMkI"
    "EngineMsfa=MiniDexedEngineMsfa"
    "EngineOpl=MiniDexedEngineOpl"
    "Env=MiniDexedEnv"
    "Exp2=MiniDexedExp2"
    "FmAlgorithm=MiniDexedFmAlgorithm"
    "FmCore=MiniDexedFmCore"
    "FmMod=MiniDexedFmMod"
    "FmOperatorInfo=MiniDexedFmOperatorInfo"
    "FmOpKernel=MiniDexedFmOpKernel"
    "FmOpParams=MiniDexedFmOpParams"
    "Freqlut=MiniDexedFreqlut"
    "Lfo=MiniDexedLfo"
    "PitchEnv=MiniDexedPitchEnv"
    "PluginFx=MiniDexedPluginFx"
    "Porta=MiniDexedPorta"
    "ProcessorVoice=MiniDexedProcessorVoice"
    "Sin=MiniDexedSin"
    "Tanh=MiniDexedTanh"
    "VoiceStatus=MiniDexedVoiceStatus"
    "ScaleCurve=MiniDexedScaleCurve"
    "ScaleLevel=MiniDexedScaleLevel"
    "ScaleRate=MiniDexedScaleRate"
    "ScaleVelocity=MiniDexedScaleVelocity"
    "SignBit=MiniDexedSignBit"
    "exp2tab=MiniDexedExp2Table"
    "logfreq_round2semi=MiniDexedLogFreqRoundToSemitone"
    "lut=MiniDexedFrequencyTable"
    "pitchenv_rate=MiniDexedPitchEnvelopeRates"
    "pitchenv_tab=MiniDexedPitchEnvelopeTable"
    "sinExpTable=MiniDexedOplSineExpTable"
    "sinLogTable=MiniDexedOplSineLogTable"
    "sintab=MiniDexedSineTable"
    "tanhtab=MiniDexedTanhTable"
)
set_source_files_properties(${MINIDEXED_SOURCES} PROPERTIES
    COMPILE_DEFINITIONS "${MINIDEXED_SYMBOL_RENAMES}"
)

juce_add_plugin("${BaseTargetName}"
        VERSION "2.0.0"
        ICON_BIG "../assets/ui/dexedIcon.png"
        ICON_SMALL "../assets/ui/dexedIcon.png"
        COMPANY_NAME "Mixomo"
        COMPANY_WEBSITE "https://github.com/Mixomo/Dexed-TX816"
        COMPANY_COPYRIGHT "Copyright 2026 Mixomo"
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        PLUGIN_MANUFACTURER_CODE TXDS
        PLUGIN_CODE T816
        FORMATS ${DEXED_JUCE_FORMATS}
        PRODUCT_NAME "Dexed-TX816"
        PLUGIN_NAME "Dexed-TX816"
        DESCRIPTION "Dexed-TX816 virtual FM rack"
        BUNDLE_ID "com.mixomo.DexedTX816"  # To avoid CMake Warning at libs/JUCE/extras/Build/CMake/JUCEUtils.cmake
        COPY_PLUGIN_AFTER_BUILD FALSE
)

juce_generate_juce_header(${PROJECT_NAME})

include_directories(../libs/MTS-ESP/Client)
include_directories(minidexed)

target_sources(${BaseTargetName} PRIVATE ${TX816_SOURCES})

if(DEXED_NO_ALSA)
    set(DEXED_ALSA FALSE)
    message(STATUS "Building Dexed without ALSA support")
else()
    set(DEXED_ALSA TRUE)
endif()

target_compile_definitions(${BaseTargetName} PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_JACK=1
    JUCE_ALSA=$<IF:$<BOOL:${DEXED_ALSA}>,1,0>
    JUCE_MODAL_LOOPS_PERMITTED=1 # needed for FileBrowser in CartManager
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0
    # JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1     # REVERT BACK SINCE THERE IS AN ISSUE WITH JUCE 7.0.0
)

target_link_libraries(${BaseTargetName} 
PRIVATE
    juce::juce_audio_basics
    juce::juce_audio_devices
    juce::juce_audio_formats
    juce::juce_audio_plugin_client
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_core
    juce::juce_data_structures
    juce::juce_events
    juce::juce_graphics
    juce::juce_gui_basics
    juce::juce_gui_extra
    surgesynthteam_tuningui
    tuning-library
    DexedResources
PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
)

juce_add_console_app(TX816SmokeTest PRODUCT_NAME "TX816SmokeTest")
juce_generate_juce_header(TX816SmokeTest)

target_sources(TX816SmokeTest PRIVATE
    SmokeTest.cpp
    ${TX816_SOURCES}
)

target_compile_definitions(TX816SmokeTest PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_JACK=1
    JUCE_ALSA=$<IF:$<BOOL:${DEXED_ALSA}>,1,0>
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0
    TX816_SMOKE_TEST=1
    JucePlugin_Name="Dexed-TX816"
)

target_include_directories(TX816SmokeTest PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/TX816SmokeTest_artefacts/JuceLibraryCode"
    "${CMAKE_CURRENT_BINARY_DIR}/TX816_artefacts/Source"
)

target_link_libraries(TX816SmokeTest
PRIVATE
    juce::juce_audio_basics
    juce::juce_audio_devices
    juce::juce_audio_formats
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_core
    juce::juce_data_structures
    juce::juce_events
    juce::juce_graphics
    juce::juce_gui_basics
    juce::juce_gui_extra
    surgesynthteam_tuningui
    tuning-library
    DexedResources
PUBLIC
    juce::juce_recommended_config_flags
)

juce_add_console_app(TX816ParityRender PRODUCT_NAME "TX816ParityRender")
juce_generate_juce_header(TX816ParityRender)
target_sources(TX816ParityRender PRIVATE ParityRender.cpp ${TX816_SOURCES})
target_compile_definitions(TX816ParityRender PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_JACK=1 JUCE_ALSA=$<IF:$<BOOL:${DEXED_ALSA}>,1,0>
    JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_REPORT_APP_USAGE=0
    JucePlugin_Name="Dexed-TX816")
target_include_directories(TX816ParityRender PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/TX816ParityRender_artefacts/JuceLibraryCode"
    "${CMAKE_CURRENT_BINARY_DIR}/TX816_artefacts/Source")
target_link_libraries(TX816ParityRender PRIVATE
    juce::juce_audio_basics juce::juce_audio_devices juce::juce_audio_formats
    juce::juce_audio_processors juce::juce_audio_utils juce::juce_core
    juce::juce_data_structures juce::juce_events juce::juce_graphics
    juce::juce_gui_basics juce::juce_gui_extra surgesynthteam_tuningui
    tuning-library DexedResources PUBLIC juce::juce_recommended_config_flags)
