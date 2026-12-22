// Independent deterministic synthetic fixtures: no third-party media, no test answers in file names/metadata.
#include "BeatAnalysis.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>

using Samples = std::vector<float>;
constexpr int sr = 22050;
constexpr double tau = 6.2831853071795864769;
int errors = 0;
void check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; ++errors; }
}
void addDrums(Samples& x, double bpm, double start=0.11, double stop=-1) {
    std::mt19937 rng(2026);
    if(stop < 0) stop = double(x.size()) / sr;
    int beat=0;
    for(double t=start; t<stop; t+=60.0/bpm,++beat) {
        size_t k=size_t(std::llround(t*sr));
        for(size_t j=0; j<1400 && k+j<x.size(); ++j){
            double s=double(j)/sr;
            double noise=double(rng())/double(rng.max())*2-1;
            x[k+j] += float((beat%4==0 ? .8 : .62)*std::exp(-s/.010)*noise);
        }
    }
}
Samples drums(double bpm, int seconds=17) {
    Samples a(sr*seconds); addDrums(a,bpm); return a;
}
Samples cadence(int root, bool minor) {
    // Eight bars i/iv/V/i or I/IV/V/I, repeated; tonic starts and ends the piece.
    const std::array<int, 8> degrees {0,0,5,7,0,5,7,0};
    Samples a(sr*16);
    for(size_t i=0;i<a.size();++i) {
        double seconds=double(i)/sr;
        int bar=int(seconds/2);
        double local=std::fmod(seconds,2.0);
        int d=degrees[size_t(bar)];
        std::array<int,4> offsets{0,12,12+((minor && d!=7)?3:4),19};
        const std::array<double,4> levels{.26,.15,.13,.11};
        for(size_t n=0;n<offsets.size();++n) {
            double f=440*std::pow(2.,double(48+root+d+offsets[n]-69)/12.);
            double phase=tau*f*local;
            a[i] += float(levels[n]*(std::sin(phase)+.17*std::sin(2*phase))
                       *std::min(local/.016,1.)*std::min((2.-local)/.04,1.));
        }
    }
    return a;
}
void describe(const char* type, double target, const bithop::BeatAnalysis& r) {
    std::cout << type << ' ' << target << " -> bpm=" << r.bpm << " confidence=" << r.bpmConfidence
              << " var=" << r.variableTempo << " key=" << r.key << " keyConfidence=" << r.keyConfidence << '\n';
    check(std::isfinite(r.bpmConfidence)&&r.bpmConfidence>=0&&r.bpmConfidence<=1,"valid tempo confidence");
    check(std::isfinite(r.keyConfidence)&&r.keyConfidence>=0&&r.keyConfidence<=1,"valid key confidence");
}
int main() {
    for(double bpm:{74.0,148.0,128.5}) {
        auto r=bithop::analyzeBeat(drums(bpm),sr); describe("drums",bpm,r);
        double err=std::min({std::abs(r.bpm-bpm),std::abs(r.halfBpm-bpm),std::abs(r.doubleBpm-bpm)});
        check(err<0.8,"click tempo appears as primary or reported metrical alternative within 0.8 BPM");
        check(std::abs(bpm-128.5)>.01 || std::abs(r.bpm-bpm)<.8,"fractional 128.5 BPM resolved");
        check(r.key==-1,"unpitched loop must not claim a musical key");
        check(!r.variableTempo && r.bpmConfidence>0,"constant rhythm is stable");
        check(r.bpm>0 && r.beatOffsetSeconds>=0 && r.beatOffsetSeconds<60/r.bpm,"beat marker within one period");
    }
    for(auto c : {std::pair<int,bool>{0,false},{6,true}}) {
        auto x=cadence(c.first,c.second);
        addDrums(x,120.0);
        auto r=bithop::analyzeBeat(x,sr); describe("progression",c.first+(c.second?12:0),r);
        check(r.key==c.first+(c.second?12:0),"primary key of cadence");
        check(r.keyConfidence>0,"tonal cadence has positive confidence");
    }
    Samples change(sr*48); addDrums(change,91,.12,24); addDrums(change,134,24.13,48);
    auto vr=bithop::analyzeBeat(change,sr); describe("tempo-change",0,vr);
    check(vr.variableTempo, "strong change across sections must be flagged");
    Samples zero(sr*8);
    auto z=bithop::analyzeBeat(zero,sr); describe("silence",0,z);
    check(z.bpm==0&&z.key==-1,"silence is unknown, not C major or a default tempo");
    auto a=bithop::analyzeBeat({},sr); check(a.bpm==0&&a.key==-1,"empty audio");
    a=bithop::analyzeBeat(zero,0); check(a.bpm==0&&a.key==-1,"invalid sample rate");
    int polls=0; a=bithop::analyzeBeat(change,sr,[&]{return ++polls>=2;});
    check(polls>=2&&a.bpm==0&&a.key==-1,"cancelled analysis returns no result");
    if (errors) { std::cerr << errors << " assertion(s) failed\n"; return 1; }
    std::cout << "Independent fixtures passed\n";
}
