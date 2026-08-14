#pragma once

#include "analysis/types.h"

namespace rpos {

void fill_harmony_from_midi(SourceAnalysisResult* result);
void fill_harmony_from_audio(const float* samples, int sample_count, int sample_rate,
                             SourceAnalysisResult* result);

}  // namespace rpos
