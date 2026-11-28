#include "MiniDexedCore.h"

#include "minidexed/dexed.h"

#include <algorithm>
#include <cstring>

namespace
{
class Adapter final : public MiniDexedDexed
{
public:
    Adapter(std::uint8_t polyphony, double sampleRate)
        : MiniDexedDexed(polyphony, sampleRate)
    {
    }

    void render(float* output) { getSamples(output, 64); }

    bool peek(MiniDexedVoiceStatus& status)
    {
        for (std::uint8_t i = 0; i < getMaxNotes(); ++i)
        {
            if (voices[i].live)
            {
                voices[i].dx7_note->peekVoiceStatus(status);
                return true;
            }
        }
        return false;
    }
};
}

struct MiniDexedCore::Impl
{
    Impl(int polyphony, double sampleRate)
        : synth(static_cast<std::uint8_t>(std::clamp(polyphony, 1, 128)),
                std::max(1.0, sampleRate))
    {
        synth.setEngineType(MKI);
        synth.setGain(1.0f);
        synth.setFirstNotePriority(true);
        synth.activate();
    }

    Adapter synth;
};

MiniDexedCore::MiniDexedCore(int polyphony, double sampleRate)
    : impl(std::make_unique<Impl>(polyphony, sampleRate))
{
}

MiniDexedCore::~MiniDexedCore() = default;

void MiniDexedCore::render64(float* output) { impl->synth.render(output); }
void MiniDexedCore::loadVoice(const std::uint8_t* data)
{
    std::uint8_t copy[156];
    std::memcpy(copy, data, sizeof(copy));
    impl->synth.loadVoiceParameters(copy);
}
void MiniDexedCore::setVoiceElement(int offset, int value)
{
    if (offset >= 0 && offset < 156) {
        impl->synth.setVoiceDataElement(static_cast<std::uint8_t>(offset), static_cast<std::uint8_t>(value));
    }
}
void MiniDexedCore::setOperatorMask(std::uint8_t mask) { impl->synth.setOPAll(mask); }
void MiniDexedCore::setMasterTune(double cents) { impl->synth.setMasterTunePrecise(std::clamp(cents, -99.0, 99.0)); }
void MiniDexedCore::setRackDetune(double cents) { impl->synth.setRackDetunePrecise(std::clamp(cents, -100.0, 100.0)); }
void MiniDexedCore::setMono(bool enabled) { impl->synth.setMonoMode(enabled); }
void MiniDexedCore::setVelocityScale(bool dx7Scale)
{
    impl->synth.setVelocityScale(dx7Scale ? MIDI_VELOCITY_SCALING_DX7 : MIDI_VELOCITY_SCALING_OFF);
}
void MiniDexedCore::setPortamento(bool enabled, bool glissando, int time)
{
    impl->synth.setPortamentoMode(enabled ? 1 : 0);
    impl->synth.setPortamentoGlissando(glissando ? 1 : 0);
    impl->synth.setPortamentoTime(static_cast<std::uint8_t>(std::clamp(time, 0, 99)));
}
void MiniDexedCore::setPitchBendRange(int range, int step)
{
    impl->synth.setPBController(static_cast<std::uint8_t>(std::clamp(range, 0, 12)),
                                static_cast<std::uint8_t>(std::clamp(step, 0, 12)));
}
void MiniDexedCore::setModulation(int controller, int range, int target)
{
    const auto r = static_cast<std::uint8_t>(std::clamp(range, 0, 99));
    const auto t = static_cast<std::uint8_t>(std::clamp(target, 0, 7));
    if (controller == 1) impl->synth.setMWController(r, t, 0);
    if (controller == 2) impl->synth.setBCController(r, t, 0);
    if (controller == 4) impl->synth.setFCController(r, t, 0);
    if (controller == 128) impl->synth.setATController(r, t, 0);
}
void MiniDexedCore::noteOn(int note, int velocity)
{
    impl->synth.keydown(static_cast<std::uint8_t>(std::clamp(note, 0, 127)),
                        static_cast<std::uint8_t>(std::clamp(velocity, 0, 127)));
}
void MiniDexedCore::noteOff(int note) { impl->synth.keyup(static_cast<std::uint8_t>(std::clamp(note, 0, 127))); }
void MiniDexedCore::sustain(bool enabled) { impl->synth.setSustain(enabled); }
void MiniDexedCore::control(int controller, int value)
{
    const auto v = static_cast<std::uint8_t>(std::clamp(value, 0, 127));
    if (controller == 1) impl->synth.setModWheel(v);
    if (controller == 2) impl->synth.setBreathController(v);
    if (controller == 4) impl->synth.setFootController(v);
    if (controller == 128) impl->synth.setAftertouch(v);
}
void MiniDexedCore::pitchBend(int value) { impl->synth.setPitchbend(static_cast<std::uint16_t>(std::clamp(value, 0, 16383))); }
void MiniDexedCore::panic() { impl->synth.panic(); }
void MiniDexedCore::allNotesOff() { impl->synth.releaseAllNotes(); }
void MiniDexedCore::setFirstNotePriority(bool enabled) { impl->synth.setFirstNotePriority(enabled); }
void MiniDexedCore::setHardwareModel(bool enabled) { impl->synth.setHardwareModel(enabled); }
void MiniDexedCore::setModuleSeed(unsigned int seed) { impl->synth.setHardwareModuleSeed(seed); }
void MiniDexedCore::setHardwareDacMode(int mode) { impl->synth.setHardwareDacMode(mode); }
void MiniDexedCore::setHardwareCompanderError(float amount) { impl->synth.setHardwareCompanderError(amount); }
void MiniDexedCore::setHardwareTdmMix(bool enabled) { impl->synth.setHardwareTdmMix(enabled); }
bool MiniDexedCore::peekStatus(Status& status) const
{
    MiniDexedVoiceStatus mini {};
    if (!impl->synth.peek(mini))
        return false;
    std::memcpy(status.amp, mini.amp, sizeof(status.amp));
    std::memcpy(status.ampStep, mini.ampStep, sizeof(status.ampStep));
    status.pitchStep = mini.pitchStep;
    return true;
}
