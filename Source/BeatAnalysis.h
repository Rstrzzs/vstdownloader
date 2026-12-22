#pragma once

#include <functional>
#include <span>
#include <string>

namespace bithop
{
struct BeatAnalysis
{
    // Zero = undetermined. Alternatives express the unavoidable metrical ambiguity.
    double bpm = 0, bpmConfidence = 0, halfBpm = 0, doubleBpm = 0;
    // Phase of a plausible beat relative to sample 0, not a measure downbeat.
    double beatOffsetSeconds = 0;
    // Initial editable marker: first grid-aligned audible onset in the intro
    // analysis window when available, otherwise the beat phase.
    double firstBeatSeconds = 0;
    bool variableTempo = false;
    // C major..B major = 0..11, C minor..B minor = 12..23. -1 = unknown.
    int key = -1, alternateKey = -1;
    double keyConfidence = 0;
    std::string keyName, alternateKeyName;
};

// Offline only. Borrowed audio must remain alive; no call from the audio thread.
// The callback is polled during analysis. Cancellation yields an empty result.
BeatAnalysis analyzeBeat(std::span<const float> mono, double sampleRate,
                         const std::function<bool()>& shouldCancel = {});
} // namespace bithop
