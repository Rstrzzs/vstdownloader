#pragma once
#include "PluginProcessor.h"
#include "TempoBridge.h"
namespace bh {
class Editor final : public AudioProcessorEditor, public FileDragAndDropTarget, private Timer {
public:
    explicit Editor(Processor&); ~Editor() override;
    void paint(Graphics&) override; void resized() override;
    bool isInterestedInFileDrag(const StringArray&) override;
    void filesDropped(const StringArray&,int,int) override;
private:
    class Landscape; class DragHandle; class Skin;
    Processor& p;TempoBridge bridge;std::unique_ptr<Skin> skin;
    std::unique_ptr<Landscape> wave;std::unique_ptr<DragHandle> drag;
    TextEditor url;
    TextButton loadURL{juce::String::fromUTF8("Открыть ссылку")},file{juce::String::fromUTF8("Открыть файл")},cancel{juce::String::fromUTF8("Отмена")},play{juce::String::fromUTF8("Слушать")},tap{"Tap"},half{juce::String::fromUTF8("÷2")},twice{juce::String::fromUTF8("×2")},
        copyB{juce::String::fromUTF8("Копировать BPM")},copyK{juce::String::fromUTF8("Копировать тон.")},sync{juce::String::fromUTF8("Импорт и синхронизация")},folder{juce::String::fromUTF8("Показать WAV")},
        cfg{juce::String::fromUTF8("MIDI-мост")},connect{juce::String::fromUTF8("Соединить")},undo{juce::String::fromUTF8("Вернуть BPM")};
    ToggleButton metro{juce::String::fromUTF8("Клик")},motion{juce::String::fromUTF8("Без анимации")},autoTempo{juce::String::fromUTF8("Автотемп")};
    Slider tempoDial, keyDial; ComboBox keys,outPort,inPort; Label bpm,status,bridgeStatus,help;
    std::unique_ptr<FileChooser> chooser;
    Array<MidiDeviceInfo> outs,ins;
    bool panel=false,armed=false,wasPlaying=false; double paintedBpm=-1,paintedOffset=-1; String paintedStatus,paintedTitle;
    int paintedKey=-99; bool paintedBridge=false; int seen=0,pendingSync=-1; double lastTap=0; std::vector<double> taps;
    String hint;double hintUntil=0;
    void timerCallback() override;void browse(bool syncAfter=false);void submitURL(bool syncAfter=false);void makeSync();void setupPorts();
    void say(String);void ask(String,String,std::function<void()>);
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Editor)
};
}
