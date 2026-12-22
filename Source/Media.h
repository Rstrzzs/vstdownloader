#pragma once
#include <JuceHeader.h>
#include "BeatAnalysis.h"
#include <array>
namespace bh {
using namespace juce;
struct Media {
    File wav, sourceFile; String title; double rate = 0;
    AudioBuffer<float> pcm; std::array<float, 65536> waveform {};
    bithop::BeatAnalysis analysis;
    [[nodiscard]] double duration() const { return rate > 0 ? pcm.getNumSamples() / rate : 0; }
};
struct Reference { String title; Image image; StringArray audioLinks; String discovery, videoId; };
StringArray creatorAudioLinks(const String& description);
bool applyVideoSnippet(const var& data, Reference&);
using Cancel = std::function<bool()>;
using Update = std::function<void(String, double)>;
struct Network { std::atomic<std::shared_ptr<WebInputStream>> active; void cancel() { if (auto s=active.load()) s->cancel(); } };
struct Failure { String reason; };
String youtubeID(const String& url);
bool directURL(const String& url);
File cacheRoot();
Reference fetchReference(const String& id, const Cancel&, Network&);
void download(const String& url, const File& temp, const Cancel&, const Update&, Network&);
std::shared_ptr<Media> prepare(const File& source, const String& title, const Cancel&, const Update&, File outputFolder={}, bool existingPreparedWav=false, String storeOriginalAs={});
}
