#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

using float32_t = float;
using q15_t = std::int16_t;
using boolean = bool;

struct arm_biquad_casd_df1_inst_f32
{
    std::uint8_t numStages = 0;
    float* pState = nullptr;
    const float* pCoeffs = nullptr;
};

inline void arm_fill_f32(float value, float* destination, std::uint32_t count)
{
    std::fill_n(destination, count, value);
}

inline void arm_float_to_q15(const float* source, q15_t* destination, std::uint32_t count)
{
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const float scaled = std::clamp(source[i], -1.0f, 0.999969482421875f) * 32768.0f;
        destination[i] = static_cast<q15_t>(std::lrintf(scaled));
    }
}

inline void arm_scale_f32(const float* source, float scale, float* destination, std::uint32_t count)
{
    for (std::uint32_t i = 0; i < count; ++i)
        destination[i] = source[i] * scale;
}

inline void arm_mult_f32(const float* a, const float* b, float* destination, std::uint32_t count)
{
    for (std::uint32_t i = 0; i < count; ++i)
        destination[i] = a[i] * b[i];
}

inline void arm_sub_f32(const float* a, const float* b, float* destination, std::uint32_t count)
{
    for (std::uint32_t i = 0; i < count; ++i)
        destination[i] = a[i] - b[i];
}

inline void arm_offset_f32(const float* source, float offset, float* destination, std::uint32_t count)
{
    for (std::uint32_t i = 0; i < count; ++i)
        destination[i] = source[i] + offset;
}

inline void arm_biquad_cascade_df1_init_f32(arm_biquad_casd_df1_inst_f32* instance,
                                            std::uint8_t stages,
                                            const float* coefficients,
                                            float* state)
{
    instance->numStages = stages;
    instance->pCoeffs = coefficients;
    instance->pState = state;
    std::fill_n(state, static_cast<std::size_t>(stages) * 4U, 0.0f);
}

inline void arm_biquad_cascade_df1_f32(const arm_biquad_casd_df1_inst_f32* instance,
                                       const float* source,
                                       float* destination,
                                       std::uint32_t count)
{
    for (std::uint32_t sample = 0; sample < count; ++sample)
    {
        float value = source[sample];
        for (std::uint8_t stage = 0; stage < instance->numStages; ++stage)
        {
            const float* c = instance->pCoeffs + stage * 5U;
            float* s = instance->pState + stage * 4U;
            const float output = c[0] * value + c[1] * s[0] + c[2] * s[1]
                               + c[3] * s[2] + c[4] * s[3];
            s[1] = s[0];
            s[0] = value;
            s[3] = s[2];
            s[2] = output;
            value = output;
        }
        destination[sample] = value;
    }
}
