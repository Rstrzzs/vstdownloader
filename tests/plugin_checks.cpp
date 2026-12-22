// Exercise production classes at their public interfaces without pretending this is an FL test.
#include "PluginProcessor.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace juce;
namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
bh::ViewState waitForResult(bh::Processor& p) {
    auto until=std::chrono::steady_clock::now()+std::chrono::seconds(11);
    for (;;) {
        auto s=p.snapshot();
        if (!s.busy) return s;
        require(std::chrono::steady_clock::now()<until,"worker did not return");
        std::this_thread::sleep_for(std::chrono::milliseconds(12));
    }
}
void fixture(File target) {
    auto o=target.createOutputStream();
    require(o!=nullptr, "failed to create private fixture");
    constexpr int frames=16000*3, dataSize=frames*2;
    o->write("RIFF",4); o->writeInt(36+dataSize); o->write("WAVEfmt ",8);
    o->writeInt(16); o->writeShort(1); o->writeShort(1); o->writeInt(16000);
    o->writeInt(32000); o->writeShort(2); o->writeShort(16);
    o->write("data",4); o->writeInt(dataSize);
    for(int i=0;i<frames;++i) o->writeShort(short(std::lround(16000*std::sin(i * .0723))));
    o->flush(); require(o->getStatus().wasOk(),"could not write fixture");
}
bool same(const File& a,const File& b) {
    MemoryBlock x,y; return a.loadFileAsData(x)&&b.loadFileAsData(y)&&x==y;
}
void passthrough(bh::Processor& p) {
    AudioBuffer<float> in(2,240); MidiBuffer midi;
    for(int i=0;i<240;++i){in.setSample(0,i,float(i)*.001f);in.setSample(1,i,-float(i)*.002f);}
    p.processBlock(in,midi);
    for(int i=0;i<240;++i) require(in.getSample(0,i)==float(i)*.001f && in.getSample(1,i)==-float(i)*.002f,
                                   "preview-off dry signal was modified");
}
struct FakePlayHead final : AudioPlayHead {
    Optional<PositionInfo> getPosition() const override {
        PositionInfo info; info.setIsPlaying(true); return info;
    }
};
void run() {
    require(bh::youtubeID("https://www.youtube.com/watch?v=AbC_ef12-45")=="AbC_ef12-45","watch URL");
    require(bh::youtubeID("https://youtu.be/AbC_ef12-45?t=9")=="AbC_ef12-45","share URL");
    require(bh::youtubeID("https://example.org/watch?v=AbC_ef12-45").isEmpty(),"not a YT URL");
    require(!bh::directURL("file:///local.wav")&&!bh::directURL("https://example.org/index.html")&&
            !bh::directURL("https://www.youtube.com/test.wav")&&!bh::directURL("https://media.googlevideo.com/track.mp3"),
            "invalid/stream references must not be downloadable audio");
    require(bh::directURL("https://example.org/my-beat.FLAC?download=1"),"signed creator file URL with query");
    auto id=Uuid().toString();
    TemporaryFile source(File::getSpecialLocation(File::tempDirectory).getChildFile("bit-hop-qa-"+id+".wav"));
    // TemporaryFile creates its own unique path, so use getFile, not the target.
    const auto src=source.getFile(); fixture(src);
    bh::Processor p;
    p.prepareToPlay(48000,240);
    passthrough(p);
    p.openURL("not a url");
    auto state=waitForResult(p);
    require(!state.media&&!state.busy&&state.status.isNotEmpty(),"invalid URL should leave no media");
    p.openURL("https://127.0.0.1:1/offline-fixture.wav");  // closed loopback, never contacts an online provider
    state=waitForResult(p);
    require(!state.media && !state.status.isEmpty(),"offline download incorrectly succeeded");
    p.openFile(src);
    state=waitForResult(p);
    require(bool(state.media),"valid PCM file did not import");
    const auto wav=state.media->wav;
    // The source is a freshly generated temp file. Only remove the exact output produced for this case.
    struct Clean { File f; ~Clean(){ f.deleteFile(); } } clean{wav};
    require(wav!=src && wav.existsAsFile()&&same(wav,src),"durable WAV from PCM must be byte-identical");
    require(std::abs(state.media->duration()-3.0)<1e-8,"sample count/rate changed");
    passthrough(p);
    p.preview(); AudioBuffer<float> buffer(2,240); buffer.clear(); MidiBuffer midi; p.processBlock(buffer,midi);
    require(buffer.getMagnitude(0,240)>.01f,"explicit preview produced no audio");
    FakePlayHead head;
    p.setPlayHead(&head); passthrough(p); require(!p.playing,"host playback did not stop preview");
    p.setPlayHead(nullptr); p.stopPreview(); passthrough(p);
    p.correctBPM(148.2); p.correctKey(18); p.correctOffset(.37); p.setReducedMotion(true);
    MemoryBlock saved; p.getStateInformation(saved);
    bh::Processor restored; restored.setStateInformation(saved.getData(),int(saved.getSize()));
    auto other=waitForResult(restored);
    require(other.media && other.media->wav==wav && std::abs(other.bpm-148.2)<.01 &&
            other.key==18&&std::abs(other.offset-.37)<.001&&other.reducedMotion,
            "state restoration lost media or manual overrides");
    p.openFile(src); state=waitForResult(p); require(state.media&&state.media->wav==wav,"duplicate cache path");
    p.openFile(src); p.cancel(); state=waitForResult(p); require(!state.busy&&!state.media,"cancelled source replaced media");
    require(wav.deleteFile()&&!wav.exists(),"could not remove private fixture for relink test");
    bh::Processor missing; missing.setStateInformation(saved.getData(),int(saved.getSize()));
    other=waitForResult(missing); require(other.missing&&!other.media,"missing media was not reported");
    missing.openFile(src,true); other=waitForResult(missing);
    require(other.media&&other.key==18&&std::abs(other.bpm-148.2)<.01&&std::abs(other.offset-.37)<.001,
            "relink discarded manual overrides");
    std::cout << "WAV identity, progress completion, silent idle, preview, fallback without bridge, invalid/offline/cancel, state and relink passed\n";
}
}
int main() {
    ScopedJuceInitialiser_GUI init;
    try { run(); return 0; }
    catch (const std::exception& e) {std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
