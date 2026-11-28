#pragma once

#include <cstdint>
#include <memory>

class MiniDexedCore
{
public:
    struct Status
    {
        std::uint32_t amp[6] {};
        char ampStep[6] {};
        char pitchStep = 0;
    };

    MiniDexedCore(int polyphony, double sampleRate);
    ~MiniDexedCore();

    void render64(float* output);
    void loadVoice(const std::uint8_t* voiceData);
    void setVoiceElement(int offset, int value);
    void setOperatorMask(std::uint8_t mask);
    void setMasterTune(double cents);
    void setRackDetune(double cents);
    void setMono(bool enabled);
    void setVelocityScale(bool dx7Scale);
    void setPortamento(bool enabled, bool glissando, int time);
    void setPitchBendRange(int range, int step);
    void setModulation(int controller, int range, int target);

    void noteOn(int note, int velocity);
    void noteOff(int note);
    void sustain(bool enabled);
    void control(int controller, int value);
    void pitchBend(int value);
    void panic();
    void allNotesOff();
    void setFirstNotePriority(bool enabled);
    void setHardwareModel(bool enabled);
    void setModuleSeed(unsigned int seed);
    void setHardwareDacMode(int mode);
    void setHardwareCompanderError(float amount);
    void setHardwareTdmMix(bool enabled);
    bool peekStatus(Status& status) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
