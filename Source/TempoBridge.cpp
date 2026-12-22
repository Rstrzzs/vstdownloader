#include "TempoBridge.h"
#include <cmath>
namespace bh {
namespace { int val(const uint8* b){return b[0]+128*b[1];}
void put(uint8* b,int x){b[0]=(uint8)(x&127);b[1]=(uint8)((x>>7)&127);}
String show(int t){return String(t/10.0,1);} }
void TempoBridge::disconnect(){
    if(output && sid>0 && seq<16383){
        std::array<uint8,17> b{0xf0,0x7d,0x42,0x48,1,4}; put(&b[6],sid);b[8]=(uint8)((sid>>14)&127);put(&b[9],seq+1);b[16]=0xf7;
        output->sendMessageNow(MidiMessage(b.data(),(int)b.size()));
    }
    if(input)input->stop();input.reset();output.reset();
    {const ScopedLock l(inboxLock);hasResponse=false;sid=0;seq=0;pending=0;}
    prior=0;observed=0;connected=false;text=juce::String::fromUTF8("Мост отключён • ручной BPM");
}
void TempoBridge::connect(String outId,String inId){
    disconnect();
    if(inId.isEmpty()||outId.isEmpty()){text=juce::String::fromUTF8("Выбери два выделенных порта");return;}
    input=MidiInput::openDevice(inId,this); output=MidiOutput::openDevice(outId);
    if(!input||!output){disconnect();text=juce::String::fromUTF8("Порт занят или недоступен. Проверь настройки MIDI.");return;}
    {const ScopedLock l(inboxLock); sid=1+Random::getSystemRandom().nextInt(0x1ffffe);}
    input->start();send(1,0,0);
}
bool TempoBridge::send(int op,int expected,int desired){
    if(!input||!output||pending!=0)return false;
    if(seq>=16382){disconnect();text=juce::String::fromUTF8("Переподключи мост");return false;}
    std::array<uint8,17> b{0xf0,0x7d,0x42,0x48,1,(uint8)op};
    {const ScopedLock l(inboxLock);++seq;pending=op;hasResponse=false;
      put(&b[6],sid);b[8]=(uint8)((sid>>14)&127);put(&b[9],seq);}
    put(&b[11],expected);put(&b[13],desired);b[15]=(uint8)(op==1?0:1);b[16]=0xf7;
    wanted=desired; expires=Time::getMillisecondCounterHiRes()+2300;
    text=op==1?juce::String::fromUTF8("Ищу скрипт FL Studio…"):juce::String::fromUTF8("Проверяю темп в FL Studio…");
    output->sendMessageNow(MidiMessage(b.data(),(int)b.size()));return true;
}
bool TempoBridge::set(double bpm){
    if(!ready()||!std::isfinite(bpm)||bpm<20||bpm>400)return false;
    return send(2,observed,(int)std::lround(bpm*10));
}
bool TempoBridge::restore(){return canRestore()&&send(3,observed,prior);}
void TempoBridge::handleIncomingMidiMessage(MidiInput*,const MidiMessage& msg){
    if(msg.getRawDataSize()!=17) return;auto* b=msg.getRawData();
    if(b[0]!=0xf0||b[1]!=0x7d||b[2]!=0x42||b[3]!=0x48||b[4]!=1||b[16]!=0xf7)return;
    for(int i=1;i<16;++i) if(b[i]&128)return;
    const ScopedLock l(inboxLock);
    if(!pending||hasResponse||b[5]!=pending+64||val(b+6)+((int)b[8]<<14)!=sid||val(b+9)!=seq)return;
    std::copy_n(b,17,response.begin());hasResponse=true;
}
void TempoBridge::poll(){
    auto now=Time::getMillisecondCounterHiRes(); std::array<uint8,17> b{};int op=0;
    {const ScopedLock l(inboxLock);if(hasResponse){b=response;op=pending;pending=0;hasResponse=false;}}
    if(op){
        auto status=b[15];const int before=val(b.data()+11),after=val(b.data()+13);
        if(status==0 && before>=200 && before<=4000 && after>=200 && after<=4000 && (op==1 || after==wanted)){
            connected=true; observed=after;lease=now+292000;
            if(op==2 && before!=after)prior=before; if(op==3)prior=0;
            text=op==1?juce::String::fromUTF8("Мост готов • FL: ")+show(after)+" BPM":juce::String::fromUTF8("Темп проекта: ")+show(before)+juce::String::fromUTF8(" → ")+show(after)+" BPM";
        } else {
            static const String errors[]={juce::String::fromUTF8("Некорректный ответ"),juce::String::fromUTF8("Скрипт FL несовместим"),juce::String::fromUTF8("Сессия истекла"),juce::String::fromUTF8("Останови воспроизведение"),juce::String::fromUTF8("Нужно подтверждение"),juce::String::fromUTF8("Темп изменился"),juce::String::fromUTF8("Нет подтверждённого темпа"),juce::String::fromUTF8("Мост занят")};
            const String reason=errors[status<=7?status:0];disconnect();text=reason+juce::String::fromUTF8(". Переподключи мост.");
        }
    } else if((pending&&now>=expires)||(connected&&now>=lease)){
        disconnect();text=juce::String::fromUTF8("Нет свежего подтверждения FL. Переподключи мост.");
    }
}
}
