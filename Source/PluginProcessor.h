#pragma once
#include "Media.h"
namespace bh {
struct ViewState {
    std::shared_ptr<const Media> media;
    Reference ref;
    String status=juce::String::fromUTF8("Открой аудиофайл или вставь ссылку YouTube"), path, title, sourcePath;
    double progress=-1, bpm=0, offset=0;
    int key=-1, revision=0, request=0;
    bool busy=false, fresh=false, missing=false, reducedMotion=false;
};
class Processor final : public AudioProcessor {
public:
    Processor(); explicit Processor(const File& storagePrefs); ~Processor() override;
    const String getName() const override { return "BIT HOP"; }
    void prepareToPlay(double,int) override; void releaseResources() override { stopPreview(); }
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(AudioBuffer<float>&,MidiBuffer&) override;
    AudioProcessorEditor* createEditor() override; bool hasEditor() const override {return true;}
    double getTailLengthSeconds() const override {return 0;}
    bool acceptsMidi() const override {return false;} bool producesMidi() const override {return false;}
    int getNumPrograms() override {return 1;} int getCurrentProgram() override {return 0;}
    void setCurrentProgram(int) override {} const String getProgramName(int) override {return {};}
    void changeProgramName(int,const String&) override {}
    void getStateInformation(MemoryBlock&) override; void setStateInformation(const void*,int) override;
    ViewState snapshot() const;
    File downloadFolder() const; Result setDownloadFolder(const File& selected);
    void openFile(File, bool relink=false); void openURL(String); void cancel();
    void correctBPM(double); void correctKey(int); void correctOffset(double); void setReducedMotion(bool);
    void preview(); void stopPreview() { playing.store(false); }
    std::atomic<bool> playing{false}, click{false}, transportRunning{false};
    std::atomic<double> playSeconds{0};
private:
    struct Saved { double bpm=0,offset=0; int key=-1; bool restore=false; String title; bool existingPreparedWav=false; String sourcePath; };
    mutable CriticalSection cs; ViewState view;
    const File prefs;
    ThreadPool jobs{1}; std::atomic<int> epoch{0}; Network net;
    SpinLock mediaLock; const Media* onAudio=nullptr;
    double hostRate=44100, cursor=0; std::atomic<bool> rewind{false};
    std::atomic<double> liveBpm{0},liveOffset{0};
    void start(File,String,Saved);
    void clearMediaLocked();
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Processor)
};
}
