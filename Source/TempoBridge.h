#pragma once
#include <JuceHeader.h>
namespace bh {
using namespace juce;
// UI-thread control; input callback only validates and parks the exact matching reply.
class TempoBridge final : private MidiInputCallback {
public:
    ~TempoBridge() override { disconnect(); }
    void connect(String outId,String inId); void disconnect();
    void poll(); bool set(double bpm); bool restore();
    bool ready() const { return connected && pending==0; }
    bool canRestore() const { return ready() && prior>0; }
    bool connected=false; String text=juce::String::fromUTF8("Мост не подключён • ручной BPM");
private:
    void handleIncomingMidiMessage(MidiInput*,const MidiMessage&) override;
    bool send(int op,int expected,int desired);
    std::unique_ptr<MidiInput> input;std::unique_ptr<MidiOutput> output;
    CriticalSection inboxLock; std::array<uint8,17> response{}; bool hasResponse=false;
    int sid=0,seq=0,pending=0,observed=0,prior=0,wanted=0;double expires=0,lease=0;
};
}
