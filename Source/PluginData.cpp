/**
 *
 * Copyright (c) 2014-2025 Pascal Gauthier.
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

#include <time.h>

#include "PluginParam.h"
#include "PluginProcessor.h"
#include "PluginData.h"
#include "Dexed.h"

#include <fstream>

namespace
{
bool engineStateContainsFunctionKeyLimits(juce::XmlElement& engineXml)
{
    auto* bankXml = engineXml.getChildByName("functionBank");
    if (bankXml == nullptr)
        return false;

    const int currentProgram = juce::jlimit(0, 31, engineXml.getIntAttribute("currentProgram", 0));
    for (auto* functionXml = bankXml->getChildByName("function"); functionXml != nullptr;
         functionXml = functionXml->getNextElementWithTagName("function"))
    {
        if (functionXml->getIntAttribute("index", -1) == currentProgram)
            return functionXml->hasAttribute("keyLow") && functionXml->hasAttribute("keyHigh");
    }
    return false;
}

void migrateLegacyRackKeyLimits(Tx816Tf1Engine& engine, juce::XmlElement& engineXml,
                                const Tx816Tf1SlotState& slotState)
{
    if (!engineStateContainsFunctionKeyLimits(engineXml))
        engine.setKeyLimits(slotState.keyLow, slotState.keyHigh);
}
}

uint8_t sysexChecksum(const uint8_t *sysex, int size) {
    int sum = 0;
    int i;
    
    for (i = 0; i < size; sum -= sysex[i++]);
    return sum & 0x7F;
}

void exportSysexPgm(uint8_t *dest, uint8_t *src) {
    uint8_t header[] = { 0xF0, 0x43, 0x00, 0x00, 0x01, 0x1B };
   
    memcpy(dest, header, 6);
    
    // copy 1 unpacked voices
    memcpy(dest+6, src, 155);
        
    // make checksum for dump
    uint8_t footer[] = { sysexChecksum(src, 155), 0xF7 };
    
    memcpy(dest+161, footer, 2);
}

/**
 * Pack a program into a 32 packed sysex
 */
void Cartridge::packProgram(uint8_t *src, int idx, String name, char *opSwitch) {
    uint8_t *bulk = voiceData + 6 + (idx * 128);
    
    for(int op = 0; op < 6; op++) {
        // eg rate and level, brk pt, depth, scaling
        memcpy(bulk + op * 17, src + op * 21, 11);
        int pp = op*17;
        int up = op*21;
        
        // left curves
        bulk[pp+11] = (src[up+11]&0x03) | ((src[up+12]&0x03) << 2);
        bulk[pp+12] = (src[up+13]&0x07) | ((src[up+20]&0x0f) << 3);
        // kvs_ams
        bulk[pp+13] = (src[up+14]&0x03) | ((src[up+15]&0x07) << 2);
        // output lvl
        if ( opSwitch[op] == '0' )
            bulk[pp+14] = 0;
        else
            bulk[pp+14] = src[up+16];
        // fcoarse_mode
        bulk[pp+15] = (src[up+17]&0x01) | ((src[up+18]&0x1f) << 1);
        // fine freq
        bulk[pp+16] = src[up+19];
    }
    memcpy(bulk + 102, src + 126, 9);      // pitch env, algo
    bulk[111] = (src[135]&0x07) | ((src[136]&0x01) << 3);
    memcpy(bulk + 112, src + 137, 4);      // lfo
    bulk[116] = (src[141]&0x01) | (((src[142]&0x07) << 1) | ((src[143]&0x07) << 4));
    bulk[117] = src[144];
        
    int eos = 0;

    for(int i=0; i < 10; i++) {
        char c = (char) name[i];
        if ( c == 0 )
            eos = 1;
        if ( eos ) {
            bulk[118+i] = ' ';
            continue;
        }
        c = c < 32 ? ' ' : c;
        c = c > 127 ? ' ' : c;
        bulk[118+i] = c;
    }
}

/**
 * This function normalize data that comes from corrupted sysex.
 * It used to avoid engine crashing upon extreme values
 */
uint8_t normparm(uint8_t value, char max, int id) {
    if ( value <= max )
        return value;
    // if this is beyond the max, we expect a 0-255 range, normalize this
    // to the expected return value; and this value as a random data.
    return ((float)value)/255 * max;
}

void Cartridge::unpackProgram(uint8_t *unpackPgm, int idx) {
    // TODO put this in uint8_t :D
    char *bulk = (char *)voiceData + 6 + (idx * 128);
    
    for (int op = 0; op < 6; op++) {
        // eg rate and level, brk pt, depth, scaling
        
        for(int i=0; i<11; i++) {
            uint8_t currparm = bulk[op * 17 + i] & 0x7F; // mask BIT7 (don't care per sysex spec) 
            unpackPgm[op * 21 + i] = normparm(currparm, 99, i);
        }
        
        memcpy(unpackPgm + op * 21, bulk + op * 17, 11);
        char leftrightcurves = bulk[op * 17 + 11]&0xF; // bits 4-7 don't care per sysex spec
        unpackPgm[op * 21 + 11] = leftrightcurves & 3;
        unpackPgm[op * 21 + 12] = (leftrightcurves >> 2) & 3;
        char detune_rs = bulk[op * 17 + 12]&0x7F;
        unpackPgm[op * 21 + 13] = detune_rs & 7;
        char kvs_ams = bulk[op * 17 + 13]&0x1F; // bits 5-7 don't care per sysex spec
        unpackPgm[op * 21 + 14] = kvs_ams & 3;
        unpackPgm[op * 21 + 15] = (kvs_ams >> 2) & 7;
        unpackPgm[op * 21 + 16] = bulk[op * 17 + 14]&0x7F;  // output level
        char fcoarse_mode = bulk[op * 17 + 15]&0x3F; //bits 6-7 don't care per sysex spec
        unpackPgm[op * 21 + 17] = fcoarse_mode & 1;
        unpackPgm[op * 21 + 18] = (fcoarse_mode >> 1)&0x1F;
        unpackPgm[op * 21 + 19] = bulk[op * 17 + 16]&0x7F;  // fine freq
        unpackPgm[op * 21 + 20] = (detune_rs >> 3) &0x7F;
    }
    
    for (int i=0; i<8; i++)  {
        uint8_t currparm = bulk[102 + i] & 0x7F; // mask BIT7 (don't care per sysex spec)
        unpackPgm[126+i] = normparm(currparm, 99, 126+i);
    }
    unpackPgm[134] = normparm(bulk[110]&0x1F, 31, 134); // bits 5-7 are don't care per sysex spec
    
    char oks_fb = bulk[111]&0xF;//bits 4-7 are don't care per spec
    unpackPgm[135] = oks_fb & 7;
    unpackPgm[136] = oks_fb >> 3;
    unpackPgm[137] = bulk[112] & 0x7F; // lfs
    unpackPgm[138] = bulk[113] & 0x7F; // lfd
    unpackPgm[139] = bulk[114] & 0x7F; // lpmd
    unpackPgm[140] = bulk[115] & 0x7F; // lamd
    char lpms_lfw_lks = bulk[116] & 0x7F;
    unpackPgm[141] = lpms_lfw_lks & 1;
    unpackPgm[142] = (lpms_lfw_lks >> 1) & 7;
    unpackPgm[143] = lpms_lfw_lks >> 4;
    unpackPgm[144] = bulk[117] & 0x7F;
    for (int name_idx = 0; name_idx < 10; name_idx++) {
        unpackPgm[145 + name_idx] = bulk[118 + name_idx] & 0x7F;
    } //name_idx
//    memcpy(unpackPgm + 144, bulk + 117, 11);  // transpose, name
}

void DexedAudioProcessor::loadCartridge(Cartridge &sysex) {
    currentCart = sysex;
    currentCart.getProgramNames(programNames);

    const int slot = tx816Rack.selectedSlot;
    tx816Rack.setSlotProgram(slot, currentProgram, getProgramName(currentProgram));
    tx816Rack.noteParameterChange(slot);
    forceRefreshUI = true;

    if (realtimeReady) {
        enqueueCartridgeCommand((uint8_t) slot, sysex);
        triggerAsyncUpdate();
        return;
    }

    auto* engine = tx816Tf1Engines[(size_t) tx816Rack.selectedSlot].get();
    if (engine != nullptr) {
        engine->loadCartridge(sysex);
        engine->setCurrentProgram(currentProgram);
        syncSelectedTf1ToProcessor();
    }

    triggerAsyncUpdate();
}

void DexedAudioProcessor::packOpSwitch() {
    char value = (controllers.opSwitch[5] == '1') << 5;
    value += (controllers.opSwitch[4] == '1') << 4;
    value += (controllers.opSwitch[3] == '1') << 3;
    value += (controllers.opSwitch[2] == '1') << 2;
    value += (controllers.opSwitch[1] == '1') << 1;
    value += (controllers.opSwitch[0] == '1');
    data[155] = value;
}

void DexedAudioProcessor::unpackOpSwitch(char packOpValue) {
    controllers.opSwitch[5] = ((packOpValue >> 5) &1) + 48;
    controllers.opSwitch[4] = ((packOpValue >> 4) &1) + 48;
    controllers.opSwitch[3] = ((packOpValue >> 3) &1) + 48;
    controllers.opSwitch[2] = ((packOpValue >> 2) &1) + 48;
    controllers.opSwitch[1] = ((packOpValue >> 1) &1) + 48;
    controllers.opSwitch[0] = (packOpValue &1) + 48;
}

int DexedAudioProcessor::updateProgramFromSysex(const uint8_t *rawdata) {
    if (rawdata == nullptr || sysexChecksum(rawdata, 155) != rawdata[155])
        return 1;
    return loadVoiceIntoSelectedTf1(rawdata) ? 0 : 1;
}

bool DexedAudioProcessor::loadVoiceIntoSelectedTf1(const uint8_t* voice155) {
    if (voice155 == nullptr)
        return false;
    const auto slot = (size_t) tx816Rack.selectedSlot;
    if (slot >= tx816Tf1Engines.size() || tx816Tf1Engines[slot] == nullptr)
        return false;

    uint8_t sysexVoice[156];
    memcpy(sysexVoice, voice155, 155);
    sysexVoice[155] = sysexChecksum(sysexVoice, 155);

    // Editor copy first so the GUI shows the new voice immediately.
    memcpy(data, sysexVoice, 155);
    unpackOpSwitch(0x3f);

    bool ok;
    if (realtimeReady) {
        ok = enqueueVoiceCommand((uint8_t) slot, sysexVoice);
    } else {
        ok = tx816Tf1Engines[slot]->updateProgramFromSysex(sysexVoice) == 0;
        syncSelectedTf1ToProcessor();
    }
    forceRefreshUI = true;
    triggerAsyncUpdate();
    return ok;
}

void DexedAudioProcessor::setupStartupCart() {
    File startup = dexedCartDir.getChildFile("Dexed_01.syx");

    if ( currentCart.load(startup) != -1 ) {
        loadCartridge(currentCart);
        return;
    }
    
    // The user deleted the file :/, load from the builtin zip file.
    MemoryInputStream *mis = new MemoryInputStream(BinaryData::builtin_pgm_zip, BinaryData::builtin_pgm_zipSize, false);
    ZipFile *builtin_pgm = new ZipFile(mis, true);
    InputStream *is = builtin_pgm->createStreamForEntry(builtin_pgm->getIndexOfFileName(("Dexed_01.syx")));
    Cartridge init;
    
    if ( init.load(*is) != -1 ) {
        loadCartridge(init);
    }

    delete is;
    delete builtin_pgm;
}

void DexedAudioProcessor::resetToInitVoice() {
    loadVoiceIntoSelectedTf1(Tx816Tf1Engine::getInitVoice());
}

void DexedAudioProcessor::copyToClipboard(int srcOp) {
    DexedClipboard clipboard(data + (srcOp *21), 21);
    clipboard.write(String("Program: '") + getProgramName(getCurrentProgram()) + "' operator: " + String(6-srcOp));
}

void DexedAudioProcessor::pasteOpFromClipboard(int destOp) {
    DexedClipboard clipboard;

    jassert(clipboard.isOperatorData());

    memcpy(data+(destOp*21), clipboard.getRawData(), 21);
    syncProcessorToSelectedTf1();
    triggerAsyncUpdate();
}

void DexedAudioProcessor::pasteEnvFromClipboard(int destOp) {
    DexedClipboard clipboard;

    jassert(clipboard.isOperatorData());

    memcpy(data+(destOp*21), clipboard.getRawData(), 8);
    syncProcessorToSelectedTf1();
    triggerAsyncUpdate();
}

void DexedAudioProcessor::sendCurrentSysexProgram() {
    uint8_t raw[163];
    
    packOpSwitch();
    exportSysexPgm(raw, data);
    raw[2] = raw[2] | sysexComm.getChl();
    if ( sysexComm.isOutputActive() ) {
        sysexComm.send(MidiMessage(raw, 163));
    }
}

void DexedAudioProcessor::sendCurrentSysexCartridge() {
    uint8_t raw[4104];

    currentCart.saveVoice(raw);
    raw[2] = raw[2] | sysexComm.getChl();
    if ( sysexComm.isOutputActive() ) {
        sysexComm.send(MidiMessage(raw, 4104));
    }
}

void DexedAudioProcessor::sendSysexCartridge(File cart) {
    if ( ! sysexComm.isOutputActive() )
        return;
    
    std::unique_ptr<juce::FileInputStream> fis = cart.createInputStream();
    if ( fis == NULL ) {
        String f = cart.getFullPathName();
        AlertWindow::showMessageBoxAsync (AlertWindow::WarningIcon,
                                          "Error",
                                          "Unable to open: " + f);
    }
    
    uint8 syx_data[65535];
    int sz = fis->read(syx_data, 65535);
    
    if (syx_data[0] != 0xF0) {
        String f = cart.getFullPathName();
        AlertWindow::showMessageBoxAsync (AlertWindow::WarningIcon,
                                          "Error",
                                          "File: " + f + " doesn't seems to contain any sysex data");
        return;
    }
    sysexComm.send(MidiMessage(syx_data, sz));
}

//==============================================================================
void DexedAudioProcessor::getStateInformation(MemoryBlock& destData) {
    // You should use this method to store your parameters in the memory block.
    // You could do that either as raw data, or use the XML or ValueTree classes
    // as intermediaries to make it easy to save and load complex data.
    
    // used to SAVE plugin state
    
    XmlElement dexedState("dexedState");
    XmlElement *dexedBlob = dexedState.createNewChildElement("dexedBlob");
    
    dexedState.setAttribute("cutoff", fx.uiCutoff);
    dexedState.setAttribute("reso", fx.uiReso);
    dexedState.setAttribute("gain", fx.uiGain);
    dexedState.setAttribute("currentProgram", currentProgram);
    dexedState.setAttribute("engineType", (int) engineType);
    dexedState.setAttribute("masterTune", controllers.masterTune);
    //TRACE("saving opswitch %s", controllers.opSwitch);
    dexedState.setAttribute("opSwitch", controllers.opSwitch);
    dexedState.setAttribute("transpose12AsScale", controllers.transpose12AsScale ? 1 : 0 );
    dexedState.setAttribute("mpeEnabled", controllers.mpeEnabled ? 1 : 0 );
    dexedState.setAttribute("tx816KeyboardVelocity", tx816KeyboardVelocity);
    dexedState.setAttribute("tx816MasterPresetName", tx816MasterPresetName);
    dexedState.setAttribute("tx816MasterPresetEdited", tx816MasterPresetEdited ? 1 : 0);
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot)
        dexedState.setAttribute("tx816ModulePresetName" + String(slot), tx816ModulePresetNames[(size_t) slot]);
    dexedState.setAttribute("tx816KeyboardTouch", tx816KeyboardTouch ? 1 : 0);
    dexedState.setAttribute("mpePitchBendRange", controllers.mpePitchBendRange );
    dexedState.setAttribute("monoMode", monoMode ? 1 : 0);
    dexedState.setAttribute("portamento", controllers.portamento_cc);
    dexedState.setAttribute("glissando", controllers.portamento_gliss_cc ? 1 : 0);
    dexedState.addChildElement(tx816Rack.createXml().release());

    XmlElement *tx816Engines = dexedState.createNewChildElement("tx816Engines");
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        XmlElement *engineXml = tx816Engines->createNewChildElement("tf1Engine");
        engineXml->setAttribute("index", slot);
        if (tx816Tf1Engines[(size_t) slot] != nullptr)
            tx816Tf1Engines[(size_t) slot]->writeStateXml(*engineXml);
    }

    char mod_cfg[15];
    controllers.wheel.setConfig(mod_cfg);
    dexedState.setAttribute("wheelMod", mod_cfg);
    controllers.foot.setConfig(mod_cfg);
    dexedState.setAttribute("footMod", mod_cfg);
    controllers.breath.setConfig(mod_cfg);
    dexedState.setAttribute("breathMod", mod_cfg);
    controllers.at.setConfig(mod_cfg);
    dexedState.setAttribute("aftertouchMod", mod_cfg);

    if( currentSCLData.size() > 1 || currentKBMData.size() > 1 )
    {
        auto tuningx = dexedState.createNewChildElement("dexedTuning" );
        auto sclx = tuningx->createNewChildElement("scl");
        sclx->addTextElement(currentSCLData);
        auto kbmx = tuningx->createNewChildElement("kbm");
        kbmx->addTextElement(currentKBMData);
    }
    
    if ( activeFileCartridge.exists() )
        dexedState.setAttribute("activeFileCartridge", activeFileCartridge.getFullPathName());

    NamedValueSet blobSet;
    blobSet.set("sysex", var((void *) currentCart.getVoiceSysex(), 4104));
    blobSet.set("program", var((void *) &data, 161));
    
    blobSet.copyToXmlAttributes(*dexedBlob);
    
    XmlElement *midiCC = dexedState.createNewChildElement("midiCC");
    HashMap<int, Ctrl *>::Iterator i(mappedMidiCC);
    while(i.next()) {
        XmlElement *ccMapping = midiCC->createNewChildElement("mapping");
        ccMapping->setAttribute("cc", i.getKey());
        Ctrl *ctrl = i.getValue();
        ccMapping->setAttribute("target", ctrl->label);
    }
    
    copyXmlToBinary(dexedState, destData);
}

File DexedAudioProcessor::getTx816PresetDirectory(bool rackPreset) const
{
    auto directory = dexedAppDir.getChildFile("TX816 Presets").getChildFile(rackPreset ? "Racks" : "TF1 Modules");
    directory.createDirectory();
    return directory;
}

bool DexedAudioProcessor::exportTx816RackPreset(const File& file)
{
    XmlElement preset("tx816RackPreset");
    preset.setAttribute("version", 2);
    preset.setAttribute("power", tx816Rack.power ? 1 : 0);
    preset.setAttribute("commonMidiChannel", tx816Rack.commonMidiChannel);
    preset.setAttribute("globalOutputLevel", tx816Rack.globalOutputLevel);
    preset.setAttribute("transparentLimiterEnabled", tx816Rack.transparentLimiterEnabled ? 1 : 0);

    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        const auto& state = tx816Rack.slots[(size_t) slot];
        auto* tf1 = preset.createNewChildElement("tf1");
        tf1->setAttribute("index", slot);
        tf1->setAttribute("installed", state.installed ? 1 : 0);
        tf1->setAttribute("enabled", state.enabled ? 1 : 0);
        tf1->setAttribute("commonMode", state.commonMode ? 1 : 0);
        tf1->setAttribute("memoryProtect", state.memoryProtect ? 1 : 0);
        tf1->setAttribute("muted", state.muted ? 1 : 0);
        tf1->setAttribute("soloed", state.soloed ? 1 : 0);
        tf1->setAttribute("reverbEnabled", state.reverbEnabled ? 1 : 0);
        tf1->setAttribute("midiChannel", state.midiChannel);
        tf1->setAttribute("detuneCents", state.tuneCents);
        tf1->setAttribute("outputLevel", state.outputLevel);
        tf1->setAttribute("pan", state.pan);
    }

    return preset.writeTo(file);
}

bool DexedAudioProcessor::applyTx816RackPresetXml(const XmlElement& preset)
{
    if (!preset.hasTagName("tx816RackPreset"))
        return false;

    tx816Rack.power = preset.getBoolAttribute("power", tx816Rack.power);
    tx816Rack.commonMidiChannel = juce::jlimit(1, 16, preset.getIntAttribute("commonMidiChannel", tx816Rack.commonMidiChannel));
    tx816Rack.setGlobalOutputLevel((float) preset.getDoubleAttribute("globalOutputLevel", tx816Rack.globalOutputLevel));
    tx816Rack.setTransparentLimiterEnabled(preset.getBoolAttribute("transparentLimiterEnabled", tx816Rack.transparentLimiterEnabled));

    for (auto* tf1 = preset.getChildByName("tf1"); tf1 != nullptr; tf1 = tf1->getNextElementWithTagName("tf1")) {
        const int slot = juce::jlimit(0, Tx816RackState::numSlots - 1, tf1->getIntAttribute("index"));
        auto& state = tx816Rack.slots[(size_t) slot];
        state.installed = tf1->getBoolAttribute("installed", state.installed);
        state.enabled = tf1->getBoolAttribute("enabled", state.enabled);
        state.commonMode = tf1->getBoolAttribute("commonMode", state.commonMode);
        state.memoryProtect = tf1->getBoolAttribute("memoryProtect", state.memoryProtect);
        state.muted = tf1->getBoolAttribute("muted", state.muted);
        state.soloed = tf1->getBoolAttribute("soloed", state.soloed);
        state.midiChannel = juce::jlimit(1, 16, tf1->getIntAttribute("midiChannel", state.midiChannel));
        tx816Rack.setSlotOutputLevel(slot, (float) tf1->getDoubleAttribute("outputLevel", state.outputLevel));
        tx816Rack.setSlotPan(slot, (float) tf1->getDoubleAttribute("pan", state.pan));
        setTx816SlotTune(slot, (float) tf1->getDoubleAttribute("detuneCents", state.tuneCents));
        setTx816SlotReverb(slot, tf1->getBoolAttribute("reverbEnabled", state.reverbEnabled));
    }

    forceRefreshUI = true;
    triggerAsyncUpdate();
    return true;
}

bool DexedAudioProcessor::importTx816RackPreset(const File& file)
{
    std::unique_ptr<XmlElement> preset(XmlDocument::parse(file.loadFileAsString()));
    const bool loaded = preset != nullptr && applyTx816RackPresetXml(*preset);
    if (loaded) {
        tx816MasterPresetName = file.getFileNameWithoutExtension();
        tx816MasterPresetEdited = false;
    }
    return loaded;
}

bool DexedAudioProcessor::exportTx816ModulePreset(int slot, const File& file)
{
    slot = juce::jlimit(0, Tx816RackState::numSlots - 1, slot);
    auto preset = std::make_unique<XmlElement>("tx816ModulePreset");
    preset->setAttribute("version", 1);
    preset->setAttribute("slot", slot);

    auto rackXml = tx816Rack.createXml();
    if (auto* slotXml = rackXml->getChildByName("tf1")) {
        for (int i = 0; i < slot; ++i)
            slotXml = slotXml->getNextElementWithTagName("tf1");
        if (slotXml != nullptr)
            preset->addChildElement(new XmlElement(*slotXml));
    }

    if (auto* engine = tx816Tf1Engines[(size_t) slot].get()) {
        auto* engineXml = preset->createNewChildElement("tf1Engine");
        engine->writeStateXml(*engineXml);
    }

    return preset->writeTo(file);
}

bool DexedAudioProcessor::importTx816ModulePreset(int slot, const File& file)
{
    slot = juce::jlimit(0, Tx816RackState::numSlots - 1, slot);
    std::unique_ptr<XmlElement> preset(XmlDocument::parse(file.loadFileAsString()));
    if (preset != nullptr)
        tx816ModulePresetNames[(size_t) slot] = file.getFileNameWithoutExtension();
    if (preset == nullptr || !preset->hasTagName("tx816ModulePreset"))
        return false;

    if (auto* slotXml = preset->getChildByName("tf1")) {
        Tx816RackState restored;
        XmlElement rackXml("tx816Rack");
        auto* copiedSlot = new XmlElement(*slotXml);
        copiedSlot->setAttribute("index", 0);
        rackXml.addChildElement(copiedSlot);
        restored.restoreFromXml(rackXml);
        tx816Rack.slots[(size_t) slot] = restored.slots[0];
    }

    if (auto* engineXml = preset->getChildByName("tf1Engine")) {
        if (realtimeReady) {
            Tx816Tf1Engine restored;
            restored.restoreStateXml(*engineXml);
            migrateLegacyRackKeyLimits(restored, *engineXml, tx816Rack.slots[(size_t) slot]);
            if (!enqueueStateSnapshot((uint8_t) slot, restored))
                return false;
        } else if (auto* engine = tx816Tf1Engines[(size_t) slot].get()) {
            engine->restoreStateXml(*engineXml);
            migrateLegacyRackKeyLimits(*engine, *engineXml, tx816Rack.slots[(size_t) slot]);
        }
    }

    setTx816SlotTune(slot, tx816Rack.slots[(size_t) slot].tuneCents);
    setTx816SlotReverb(slot, tx816Rack.slots[(size_t) slot].reverbEnabled);
    tx816Rack.setSelectedSlot(slot);
    syncSelectedTf1ToProcessor();
    forceRefreshUI = true;
    triggerAsyncUpdate();
    return true;
}

void DexedAudioProcessor::setStateInformation(const void* source, int sizeInBytes) {
    // You should use this method to restore your parameters from this memory block,
    // whose contents will have been created by the getStateInformation() call.

    // used to LOAD plugin state
    std::unique_ptr<XmlElement> root(getXmlFromBinary(source, sizeInBytes));

    if (root == nullptr) {
        TRACE("unknown state format");
        return;
    }
    
    fx.uiCutoff = root->getDoubleAttribute("cutoff");
    fx.uiReso = root->getDoubleAttribute("reso");
    fx.uiGain = root->getDoubleAttribute("gain");
    currentProgram = root->getIntAttribute("currentProgram");
    
    String opSwitchValue = root->getStringAttribute("opSwitch");
    //TRACE("opSwitch value %s", opSwitchValue.toRawUTF8());
    if ( opSwitchValue.length() != 6 ) {
        strcpy(controllers.opSwitch, "111111");
    } else {
        strncpy(controllers.opSwitch, opSwitchValue.toRawUTF8(), 6);
    }
    
    controllers.wheel.parseConfig(root->getStringAttribute("wheelMod").toRawUTF8());
    controllers.foot.parseConfig(root->getStringAttribute("footMod").toRawUTF8());
    controllers.breath.parseConfig(root->getStringAttribute("breathMod").toRawUTF8());
    controllers.at.parseConfig(root->getStringAttribute("aftertouchMod").toRawUTF8());

    setEngineType(root->getIntAttribute("engineType", 1));
    monoMode = root->getIntAttribute("monoMode", 0);
    controllers.masterTune = root->getIntAttribute("masterTune", 0);
    controllers.transpose12AsScale = ( root->getIntAttribute("transpose12AsScale", 1) != 0 );

    controllers.mpePitchBendRange = ( root->getIntAttribute("mpePitchBendRange", 24) );
    controllers.mpeEnabled = ( root->getIntAttribute("mpeEnabled", 0) != 0 );
    tx816KeyboardVelocity = juce::jlimit(1, 127, root->getIntAttribute("tx816KeyboardVelocity", tx816KeyboardVelocity));
    tx816MasterPresetName = root->getStringAttribute("tx816MasterPresetName", tx816MasterPresetName);
    tx816MasterPresetEdited = root->getIntAttribute("tx816MasterPresetEdited", tx816MasterPresetEdited ? 1 : 0) != 0;
    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot)
        tx816ModulePresetNames[(size_t) slot] = root->getStringAttribute("tx816ModulePresetName" + String(slot), tx816ModulePresetNames[(size_t) slot]);
    tx816KeyboardTouch = root->getIntAttribute("tx816KeyboardTouch", tx816KeyboardTouch ? 1 : 0) != 0;

    controllers.portamento_cc = ( root->getIntAttribute("portamento", 0) );
    controllers.portamento_enable_cc = controllers.portamento_cc > 1;
    controllers.portamento_gliss_cc = ( root->getIntAttribute("glissando", 0) );
    controllers.refresh();

    if (auto* tx816Xml = root->getChildByName("tx816Rack"))
        tx816Rack.restoreFromXml(*tx816Xml);

    if (auto* tx816Engines = root->getChildByName("tx816Engines")) {
        for (auto* engineXml = tx816Engines->getChildByName("tf1Engine"); engineXml != nullptr; engineXml = engineXml->getNextElementWithTagName("tf1Engine")) {
            const int slot = juce::jlimit(0, Tx816RackState::numSlots - 1, engineXml->getIntAttribute("index", 0));
            if (tx816Tf1Engines[(size_t) slot] != nullptr) {
                if (realtimeReady) {
                    Tx816Tf1Engine restoredState;
                    restoredState.restoreStateXml(*engineXml);
                    migrateLegacyRackKeyLimits(restoredState, *engineXml, tx816Rack.slots[(size_t) slot]);
                    enqueueStateSnapshot((uint8_t) slot, restoredState);
                } else {
                    tx816Tf1Engines[(size_t) slot]->restoreStateXml(*engineXml);
                    migrateLegacyRackKeyLimits(*tx816Tf1Engines[(size_t) slot], *engineXml,
                                               tx816Rack.slots[(size_t) slot]);
                }
            }
        }
    }

    for (int slot = 0; slot < Tx816RackState::numSlots; ++slot) {
        setTx816SlotTune(slot, tx816Rack.slots[(size_t) slot].tuneCents);
        setTx816SlotReverb(slot, tx816Rack.slots[(size_t) slot].reverbEnabled);
    }

    File possibleCartridge = File(root->getStringAttribute("activeFileCartridge"));
    if ( possibleCartridge.exists() )
        activeFileCartridge = possibleCartridge;

    auto tuningParent = root->getChildByName( "dexedTuning" );
    if( tuningParent )
    {
        auto sclx = tuningParent->getChildByName( "scl" );
        auto kbmx = tuningParent->getChildByName( "kbm" );
        std::string s = "";
        if( sclx && sclx->getFirstChildElement() && sclx->getFirstChildElement()->isTextElement() )
        {
            s = sclx->getFirstChildElement()->getText().toStdString();
            if( s.size() > 1 )
                applySCLTuning(s);
        }

        std::string k = "";
        if( kbmx && kbmx->getFirstChildElement() && kbmx->getFirstChildElement()->isTextElement() )
        {
            k = kbmx->getFirstChildElement()->getText().toStdString();
            if( k.size() > 1 )
                applyKBMMapping(k);
        }
    }
    
    XmlElement *dexedBlob = root->getChildByName("dexedBlob");
    if ( dexedBlob == NULL ) {
        TRACE("dexedBlob element not found");
        return;
    }
    
    NamedValueSet blobSet;
    blobSet.setFromXmlAttributes(*dexedBlob);
    
    var sysex_blob = blobSet["sysex"];
    var program = blobSet["program"];
    
    auto* sysexData = sysex_blob.getBinaryData();
    auto* programData = program.getBinaryData();
    if (sysexData == nullptr || programData == nullptr
        || sysexData->getSize() != 4104 || programData->getSize() != 161) {
        TRACE("unknown serialized blob data");
        return;
    }
    
    Cartridge cart;
    if (cart.load((uint8 *) sysexData->getData(), 4104) < 0) {
        TRACE("invalid cartridge blob");
        return;
    }
    memcpy(data, programData->getData(), 161);

    if (root->getChildByName("tx816Engines") == nullptr) {
        loadCartridge(cart);
        syncProcessorToSelectedTf1();
    } else if (!realtimeReady) {
        syncSelectedTf1ToProcessor();
    }
    
    mappedMidiCC.clear();
    XmlElement *midiCC = root->getChildByName("midiCC");
    if ( midiCC != nullptr ) {
        XmlElement *ccMapping = midiCC->getFirstChildElement();
        while (ccMapping != nullptr) {
            int cc = ccMapping->getIntAttribute("cc", -1);
            String target = ccMapping->getStringAttribute("target", "");
            if ( target.isNotEmpty() && cc != -1 ) {
                for(int i=0;i<ctrl.size();i++) {
                    if ((cc >> 8) == 0) {
                        // Simple migration logic lets old mappings without channel
                        // work on channel 1.
                        cc |= 1 << 8;
                    }
                    if ( ctrl[i]->label == target) {
                        TRACE("mapping CC=%d to %s", cc, target.toRawUTF8());
                        mappedMidiCC.set(cc, ctrl[i]);
                        break;
                    }
                }
            }
            ccMapping = ccMapping->getNextElement();
        }
    }
    
    lastStateSave = (long) time(NULL);    
    TRACE("setting VST STATE");
    panic();
    updateUI();
}

File DexedAudioProcessor::dexedAppDir;
File DexedAudioProcessor::dexedCartDir;

void DexedAudioProcessor::resolvAppDir() {
    #if JUCE_MAC || JUCE_IOS
        File parent = File::getSpecialLocation(File::currentExecutableFile).getParentDirectory().getParentDirectory().getParentDirectory().getSiblingFile("TX816");
    
        if ( parent.isDirectory() ) {
            dexedAppDir = parent;
        } else {
            dexedAppDir = File("~/Library/Application Support/DigitalSuburban/TX816");
        }
    #elif JUCE_WINDOWS
        if ( File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("TX816").isDirectory() ) {
            dexedAppDir = File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("TX816");
        } else {
            dexedAppDir = File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("DigitalSuburban").getChildFile("TX816");
        }
    #else
        if ( File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("TX816").isDirectory() ) {
            dexedAppDir = File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("TX816");
        } else {
            char *xdgHome = getenv("XDG_DATA_HOME");
            if ( xdgHome == nullptr ) {
                dexedAppDir = File("~/.local/share").getChildFile("DigitalSuburban").getChildFile("TX816");
            } else {
                dexedAppDir = File(xdgHome).getChildFile("DigitalSuburban").getChildFile("TX816");
            }
        }
    #endif
    
    if ( ! dexedAppDir.exists() ) {
        dexedAppDir.createDirectory();
        // ==========================================================================
        // For older versions, we move the Dexed.xml config file
        // This code will be removed in 0.9.0
        File cfgFile = dexedAppDir.getParentDirectory().getChildFile("TX816.xml");
        if ( cfgFile.exists() )
            cfgFile.moveFileTo(dexedAppDir.getChildFile("TX816.xml"));
        // *-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-*-
        // ==========================================================================
    }
    
    dexedCartDir = dexedAppDir.getChildFile("Cartridges");

    if ( ! dexedCartDir.exists() ) {
        // Initial setup, we unzip the built-in cartridges
        dexedCartDir.createDirectory();
        File synprezFmDir = dexedCartDir.getChildFile("SynprezFM");
        synprezFmDir.createDirectory();
        
        MemoryInputStream *mis = new MemoryInputStream(BinaryData::builtin_pgm_zip, BinaryData::builtin_pgm_zipSize, false);
        ZipFile *builtin_pgm = new ZipFile(mis, true);
        
        for(int i=0;i<builtin_pgm->getNumEntries();i++) {
            if ( builtin_pgm->getEntry(i)->filename == "Dexed_01.syx" ) {
                builtin_pgm->uncompressEntry(i, dexedCartDir);
            } else {
                builtin_pgm->uncompressEntry(i, synprezFmDir);
            }
        }
        delete builtin_pgm;
    }
}
