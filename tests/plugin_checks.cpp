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
struct PrivateFolder {
    File path;
    PrivateFolder() : path(File::getSpecialLocation(File::tempDirectory).getChildFile("bit-hop-qa-" + Uuid().toString())) {
        require(!path.exists() && path.createDirectory().wasOk(), "unique scratch directory");
    }
    ~PrivateFolder() { path.deleteRecursively(); } // only this previously nonexistent UUID tree
};
void testSettingsUi(bh::Processor& p, const File& expected){
    std::unique_ptr<AudioProcessorEditor> editor(p.createEditor());
    require(bool(editor), "real editor can be constructed");
    Button *toggle=nullptr,*choose=nullptr,*open=nullptr; TextEditor* path=nullptr;
    for(int i=0;i<editor->getNumChildComponents();++i){
        auto* c=editor->getChildComponent(i);
        if(auto* b=dynamic_cast<Button*>(c)){
            const auto t=b->getButtonText();
            if(t==String::fromUTF8("Настройки"))toggle=b;
            if(t.startsWith(String::fromUTF8("Выбрать")))choose=b;
            if(t==String::fromUTF8("Открыть папку"))open=b;
        }
        if(auto* e=dynamic_cast<TextEditor*>(c); e && e->getTitle()==String::fromUTF8("Папка загрузок"))path=e;
    }
    require(toggle && choose && open && path, "settings drawer has real controls");
    require(!path->isVisible(),"folder panel is initially closed");
    toggle->onClick();
    require(path->isVisible() && choose->isVisible() && open->isVisible()
            && path->getText()==expected.getFullPathName(), "drawer shows selected exact folder and user actions");
    for(auto bounds: {Rectangle<int>{0,0,896,518},Rectangle<int>{0,0,1136,552}}){
        editor->setSize(bounds.getWidth(),bounds.getHeight());
        for(Component* c: {static_cast<Component*>(path),static_cast<Component*>(choose),static_cast<Component*>(open),static_cast<Component*>(toggle)})
            require(c->getWidth()>30 && c->getHeight()>12 && bounds.contains(c->getBounds()),"settings controls inside supported window");
        require(!path->getBounds().intersects(choose->getBounds())&&!choose->getBounds().intersects(open->getBounds()),
                "folder path and actions must not overlap");
    }
    toggle->onClick();
    require(!path->isVisible() && !choose->isVisible() && !open->isVisible(),"settings close cleanly");
}
void testCreatorMetadata() {
    const auto description=String::fromUTF8("Official downloads:\nhttps://audio.example.org/beat.mp3?edition=2\nhttps://audio.example.org/beat.mp3?edition=2\nhttps://records.example.org/mix.FLAC\n")
        + "http://audio.example.org/no.wav\nhttps://youtu.be/abcdefghijk\nhttps://127.0.0.1/missing.mp3\nhttps://example.org/art.jpg";
    const auto links=bh::creatorAudioLinks(description);
    require(links.size()==2 && links.contains("https://audio.example.org/beat.mp3?edition=2")
        && links.contains("https://records.example.org/mix.FLAC"), "recognize only distinct explicit public HTTPS audio links");
    bh::Reference ref;
    bh::applyVideoSnippet(JSON::parse(R"({"items":[{"snippet":{"title":"Published beat","description":"No direct download here"}}]})"),ref);
    require(ref.title=="Published beat" && ref.audioLinks.isEmpty(), "official snippet without a creator audio URL");
    bh::Reference with;
    bh::applyVideoSnippet(JSON::parse(R"({"items":[{"snippet":{"title":"Beat","description":"Creator file: https://audio.example.org/loop.wav"}}]})"),with);
    require(with.audioLinks.size()==1 && with.audioLinks[0]=="https://audio.example.org/loop.wav", "official snippet creator download");
    bh::Reference unavailable;
    bh::applyVideoSnippet(JSON::parse(R"({"items":[]})"),unavailable);
    require(unavailable.audioLinks.isEmpty(),"missing snippet is not permission or an audio file");
    with.videoId="requestedID";
    require(!bh::applyVideoSnippet(JSON::parse(R"({"items":[{"id":"otherID","snippet":{"title":"Other video","description":"https://audio.example.org/wrong.mp3"}}]})"),with) &&
            with.audioLinks.isEmpty(), "wrong-video metadata invalidates old candidates");
    String many; for(int i=0;i<15;++i)many+="https://audio.example.org/"+String(i)+".mp3 ";
    require(bh::creatorAudioLinks(many).size()==8, "limit the number of untrusted suggested audio links");
}
void testOwnedMp3(const File& scratch, const File& output) {
    auto encoded=File::createFileWithoutCheckingPath(String::fromUTF8(BITHOP_QA_FIXTURES_DIR))
        .getChildFile("c_major_120.mpeg3.b64").loadFileAsString().removeCharacters(" \t\r\n");
    MemoryOutputStream bytes;
    require(encoded.isNotEmpty() && Base64::convertFromBase64(bytes,encoded),"decode synthetic fixture bytes");
    const auto stage=scratch.getChildFile("staged-author-download.tmp"); // downloaded bytes have no useful filename
    require(stage.replaceWithData(bytes.getData(),bytes.getDataSize()),"write owned staging fixture");
    auto no=[](){return false;}; auto update=[](String,double){};
    auto m=bh::prepare(stage,"Fixture 120",no,update,output,false,"mp3");
    require(m && m->sourceFile.isAChildOf(output) && m->sourceFile.hasFileExtension("mp3") && same(stage,m->sourceFile),
            "downloaded MP3 bytes retained unmodified in chosen folder");
    require(m->wav.isAChildOf(output) && m->wav.hasFileExtension("wav") && m->wav!=m->sourceFile,
            "separate durable PCM WAV in configured folder");
    require(m->rate==16000. && std::abs(m->duration()-16.)<.08 && m->pcm.getNumChannels()==1,
            "encoded fixture's duration, rate and channel count");
    require(std::abs(m->analysis.bpm-120.)<.9 && m->analysis.key==0, "MP3 audio analysis should identify C major, 120 BPM");
    auto m2=bh::prepare(stage,"Fixture 120",no,update,output,false,"mp3");
    require(m2->wav==m->wav && m2->sourceFile==m->sourceFile, "same source not duplicated");
    // A filename collision must never overwrite another file in the user's selected folder.
    require(m->wav.replaceWithText("simulated unrelated file with the same filename"), "create test-owned collision");
    auto alternate=bh::prepare(stage,"Fixture 120",no,update,output,false,"mp3");
    require(alternate->wav!=m->wav && m->wav.loadFileAsString()=="simulated unrelated file with the same filename",
            "collision chose a new WAV without replacing external bytes");
    auto childCount=output.getNumberOfChildFiles(File::findFiles);
    bool mismatched=false;
    try{(void)bh::prepare(stage,"Wrong type",no,update,output,false,"flac");}
    catch(const bh::Failure&){mismatched=true;}
    require(mismatched && output.getNumberOfChildFiles(File::findFiles)==childCount,
            "mislabeled downloadable media does not create an original or a WAV");
    bool cancelled=false;
    try{(void)bh::prepare(stage,"Cancelled job",[]{return true;},update,output,false,"mp3");}
    catch(const bh::Failure&){cancelled=true;}
    require(cancelled && output.getNumberOfChildFiles(File::findFiles)==childCount, "cancel leaves no new output or partial file");
    std::cout<<"Synthetic MP3: measured "<<m->analysis.bpm<<" BPM, key="<<m->analysis.key<<", source MP3 and PCM WAV retained\n";
}
void run() {
    testCreatorMetadata();
    require(bh::youtubeID("https://www.youtube.com/watch?v=AbC_ef12-45")=="AbC_ef12-45","watch URL");
    require(bh::youtubeID("https://youtu.be/AbC_ef12-45?t=9")=="AbC_ef12-45","share URL");
    require(bh::youtubeID("https://example.org/watch?v=AbC_ef12-45").isEmpty(),"not a YT URL");
    require(!bh::directURL("file:///local.wav")&&!bh::directURL("https://example.org/index.html")&&
            !bh::directURL("https://www.youtube.com/test.wav")&&!bh::directURL("https://media.googlevideo.com/track.mp3"),
            "invalid/stream references must not be downloadable audio");
    require(bh::directURL("https://example.org/my-beat.FLAC?download=1"),"signed creator file URL with query");
    PrivateFolder dir;
    const auto src=dir.path.getChildFile("source.wav"); fixture(src);
    const auto pref=dir.path.getChildFile("test-preferences.xml");
    const auto destA=dir.path.getChildFile("Output A"), destB=dir.path.getChildFile("Output B");
    require(destA.createDirectory().wasOk() && destB.createDirectory().wasOk(),"create both private destinations");
    const auto sentinel=destA.getChildFile("unrelated-user-file.txt");
    require(sentinel.replaceWithText("preserve"),"write unrelated file sentinel");
    bh::Processor p(pref);
    require(p.setDownloadFolder(destA).wasOk() && p.downloadFolder()==destA, "select writable folder");
    require(p.setDownloadFolder(src).failed() && p.downloadFolder()==destA,"invalid destination must preserve last valid choice");
    { bh::Processor reopened(pref); require(reopened.downloadFolder()==destA,"folder preference survives independent instance"); }
    testSettingsUi(p,destA);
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
    require(wav.isAChildOf(destA),"first prepared clip lands in first chosen folder");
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
    bh::Processor restored(pref); restored.setStateInformation(saved.getData(),int(saved.getSize()));
    auto other=waitForResult(restored);
    require(other.media && other.media->wav==wav && std::abs(other.bpm-148.2)<.01 &&
            other.key==18&&std::abs(other.offset-.37)<.001&&other.reducedMotion,
            "state restoration lost media or manual overrides");
    p.openFile(src); state=waitForResult(p); require(state.media&&state.media->wav==wav,"duplicate cache path");
    p.openFile(src); p.cancel(); state=waitForResult(p); require(!state.busy&&!state.media,"cancelled source replaced media");
    require(wav.deleteFile()&&!wav.exists(),"could not remove private fixture for relink test");
    bh::Processor missing(pref); missing.setStateInformation(saved.getData(),int(saved.getSize()));
    other=waitForResult(missing); require(other.missing&&!other.media,"missing media was not reported");
    missing.openFile(src,true); other=waitForResult(missing);
    require(other.media&&other.key==18&&std::abs(other.bpm-148.2)<.01&&std::abs(other.offset-.37)<.001,
            "relink discarded manual overrides");
    require(p.setDownloadFolder(destB).wasOk(),"select second folder");
    { bh::Processor next(pref);require(next.downloadFolder()==destB,"updated location persists");
      next.setStateInformation(saved.getData(),int(saved.getSize()));auto state2=waitForResult(next);
      require(state2.media && state2.media->wav==wav && wav.existsAsFile(),"old project still links original clip"); }
    testOwnedMp3(dir.path,destB);
    require(sentinel.loadFileAsString()=="preserve", "unrelated output-folder file untouched");
    std::cout << "WAV identity, progress completion, silent idle, preview, fallback without bridge, invalid/offline/cancel, state and relink passed\n";
}
}
int main() {
    ScopedJuceInitialiser_GUI init;
    try { run(); return 0; }
    catch (const std::exception& e) {std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
