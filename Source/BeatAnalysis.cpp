#include "BeatAnalysis.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <iterator>
#include <numbers>
#include <numeric>
#include <utility>
#include <vector>

namespace bithop
{
namespace
{
constexpr double pi = std::numbers::pi_v<double>;
using Chroma = std::array<double, 12>;
using Complex = std::complex<double>;
using Cancel = std::function<bool()>;
bool stopped(const Cancel& fn) { return fn && fn(); }
double unit(double x) { return std::clamp(x, 0.0, 1.0); }

struct Window { std::size_t begin, end; };
struct Peak { double t, weight; };
struct Tempo { double bpm{}, strength{}, phase{}; std::size_t count{}; };

// Sample contiguous windows, never splice their boundaries. For long tracks
// include the intro, middle sections and ending instead of just the first bars.
std::vector<Window> sections(std::size_t n, double sr)
{
    const auto width = static_cast<std::size_t>(15 * sr);
    if (n <= width) return {{0, n}};
    const auto count = std::min<std::size_t>(9, 1 + (n - 1) / width);
    std::vector<Window> out;
    for (std::size_t i = 0; i < count; ++i) {
        const auto start = static_cast<std::size_t>(std::llround(
            static_cast<double>(n - width) * static_cast<double>(i) / static_cast<double>(count - 1)));
        out.push_back({start, start + width});
    }
    return out;
}

template<std::size_t fftSize> struct Transform
{
    std::array<double, fftSize> hann{};
    std::array<Complex, fftSize/2> roots{};
    std::array<std::size_t, fftSize> reverse{};
    Transform()
    {
        for (std::size_t i = 0; i < fftSize; ++i) {
            hann[i] = .5 - .5*std::cos(2*pi*double(i)/double(fftSize-1));
            if (i < fftSize/2) roots[i] = std::polar(1., -2*pi*double(i)/double(fftSize));
            std::size_t v = i, r = 0;
            for (std::size_t n = fftSize; n > 1; n /= 2) { r = 2*r + (v & 1); v >>= 1; }
            reverse[i] = r;
        }
    }
    void apply(std::array<Complex, fftSize>& data) const
    {
        for (std::size_t len = 2; len <= fftSize; len *= 2) {
            for (std::size_t base = 0; base < fftSize; base += len) {
                for (std::size_t j = 0; j < len/2; ++j) {
                    const auto a = data[base+j], b = data[base+j+len/2] * roots[j*(fftSize/len)];
                    data[base+j] = a+b; data[base+j+len/2] = a-b;
                }
            }
        }
    }
};

// Short-window spectral flux measures changes *within* frequency bins. Unlike
// raw amplitude envelopes this does not mistake beating between stationary
// chord voices for a pulse. A constant, broadband noise floor is rejected by
// the adaptive peak threshold below.
std::vector<Peak> onsets(std::span<const float> x, double sr, double origin,
                         const Cancel& cancel)
{
    constexpr std::size_t size = 512;
    static const Transform<size> plan;
    const auto stride = static_cast<std::size_t>(std::max(1.,std::round(sr/11025.)));
    const double ar=sr/static_cast<double>(stride);
    const auto hop=static_cast<std::size_t>(std::max(1.,std::round(ar*.008)));
    const double dt=static_cast<double>(hop)/ar;
    std::vector<double> wave(size/2,0.);
    wave.reserve(size + x.size()/stride);
    for (std::size_t i=0;i+stride<=x.size();i+=stride) {
        if (wave.size()%4096==0 && stopped(cancel)) return {};
        double q=0;
        for (std::size_t j=0;j<stride;++j)
            if (std::isfinite(x[i+j])) q+=std::clamp<double>(x[i+j],-8.,8.);
        wave.push_back(q/static_cast<double>(stride));
    }
    wave.resize(wave.size()+size/2,0.);
    std::array<Complex,size> buf{};
    std::array<double,size/2+1> prev{};
    std::vector<double> flux;
    for (std::size_t p=0; p+size<=wave.size();p+=hop) {
        if ((flux.size()%32==0) && stopped(cancel)) return {};
        for (std::size_t j=0;j<size;++j) buf[plan.reverse[j]]=Complex(wave[p+j]*plan.hann[j],0);
        plan.apply(buf);
        double value=0;
        for (std::size_t j=1;j<=size/2;++j) {
            const double level=std::log1p(std::abs(buf[j]));
            value+=std::max(0.,level-prev[j]);
            prev[j]=level;
        }
        flux.push_back(value);
    }
    if (flux.empty()) return {};
    // Short adaptive baseline: removes the small fluctuations in steady notes.
    std::vector<double> sum(flux.size() + 1);
    std::partial_sum(flux.begin(), flux.end(), sum.begin() + 1);
    std::vector<Peak> out;
    for (std::size_t i = 0; i < flux.size(); ++i) {
        const auto first = i > 18 ? i - 18 : 0;
        const auto end = std::min(flux.size(), i + 19);
        if (flux[i] < 0.090 || flux[i] < 2.2 * (sum[end] - sum[first]) / static_cast<double>(end - first))
            continue;
        if ((i && flux[i] < flux[i-1]) || (i+1 < flux.size() && flux[i] <= flux[i+1])) continue;
        const Peak p{origin + dt * static_cast<double>(i) + .005, std::sqrt(flux[i])};
        if (!out.empty() && p.t - out.back().t < .058) {
            if (p.weight > out.back().weight) out.back() = p;
        } else out.push_back(p);
    }
    return out;
}

double nearestWeight(const std::vector<Peak>& peaks, double target, double tol)
{
    const auto it = std::lower_bound(peaks.begin(), peaks.end(), target,
                                     [](const Peak& p, double t) { return p.t < t; });
    double w = 0;
    const auto check = [&](const Peak& p) {
        const double z = (p.t-target) / tol;
        if (std::abs(z) < 3) w = std::max(w, p.weight * std::exp(-.5 * z*z));
    };
    if (it != peaks.end()) check(*it);
    if (it != peaks.begin()) check(*std::prev(it));
    return w;
}

Tempo tempoOf(const std::vector<Peak>& peaks, const Cancel& cancel)
{
    Tempo result;
    result.count = peaks.size();
    if (peaks.size() < 4 || peaks.back().t-peaks.front().t < 1.15) return result;
    double best = 0, bestCorr = 0;
    std::array<double,701> scores{};
    // Keep an accented-onset stream too. In sparse hip-hop a quiet hat halfway
    // between every pair of kicks must not erase the kick-to-kick evidence.
    std::vector<double> levels;
    for (const auto& p : peaks) levels.push_back(p.weight);
    auto quantile=levels.begin()+static_cast<std::ptrdiff_t>((levels.size()-1)*3/4);
    std::nth_element(levels.begin(),quantile,levels.end());
    const double threshold=.72 * *quantile;
    std::vector<double> accentGaps;
    double previous=-1.;
    for (const auto& p : peaks) if (p.weight>=threshold) {
        if (previous>=0.) accentGaps.push_back(p.t-previous);
        previous=p.t;
    }
    // Compare future onsets one and two beats away, plus direct inter-onset
    // intervals to avoid choosing every second beat on a uniform click train.
    for (int step = 0; step <= 700; ++step) {
        if ((step % 32 == 0) && stopped(cancel)) return {};
        const double bpm = 45 + step * .25;
        const double lag = 60 / bpm, tol = .011 + .022 * lag;
        double corr1 = 0, corr2 = 0, denom1 = 0, denom2 = 0, direct = 0, norm = 0;
        for (std::size_t i = 0; i < peaks.size(); ++i) {
            const auto& p = peaks[i];
            if (p.t + lag <= peaks.back().t + tol) {
                corr1 += p.weight * std::min(p.weight, nearestWeight(peaks, p.t + lag, tol));
                denom1 += p.weight * p.weight;
            }
            if (p.t + 2*lag <= peaks.back().t + tol) {
                corr2 += p.weight * std::min(p.weight, nearestWeight(peaks, p.t + 2*lag, 1.15 * tol));
                denom2 += p.weight * p.weight;
            }
            if (i + 1 < peaks.size()) {
                const double wt = std::min(p.weight, peaks[i+1].weight);
                const double z = (peaks[i+1].t - p.t - lag) / tol;
                direct += wt * std::exp(-.5*z*z);
                norm += wt;
            }
        }
        if (denom1 <= 0 || norm <= 0) continue;
        const double corr = .63*corr1/denom1 + .37*(denom2 > 0 ? corr2/denom2 : corr1/denom1);
        double accentSupport=0;
        for (const auto gap : accentGaps) {
            const double z=(gap-lag)/tol;
            if (std::abs(z)<3.) accentSupport+=std::exp(-.5*z*z);
        }
        accentSupport=accentGaps.empty() ? direct/norm : accentSupport/static_cast<double>(accentGaps.size());
        const double score = .76*corr + .12*direct/norm + .12*accentSupport;
        scores[static_cast<std::size_t>(step)] = score;
        if (score > best) { best = score; bestCorr = corr; result.bpm = bpm; }
    }
    if (best < .32 || bestCorr < .32) return {};
    const double period = 60. / result.bpm;
    std::array<double, 80> votes{};
    double total = 0;
    // Local kernel density on a circular axis preserves alternative offbeats.
    for (const auto& p : peaks) {
        const double u = p.t / period;
        const double fraction = u - std::floor(u);
        for (std::size_t i = 0; i < votes.size(); ++i) {
            const double distance = std::abs(std::remainder(fraction - double(i)/votes.size(), 1.)) * period;
            const double z = distance / .025;
            if (z < 3.) votes[i] += p.weight * std::exp(-.5*z*z);
        }
        total += p.weight;
    }
    const auto bestPhase = std::max_element(votes.begin(), votes.end());
    result.phase = static_cast<double>(std::distance(votes.begin(), bestPhase)) / votes.size() * period;
    const double concentration = *bestPhase / std::max(total, 1.e-12);
    result.strength = unit((best - .20) / .70) * (.65 + .35*concentration)
                      * std::min(1., static_cast<double>(peaks.size()-2)/7.);
    // A very regular grid still does not justify *applying* its tempo when
    // a half/double-time grid is almost equally well supported. Compare local
    // maxima near the octave, not adjacent grid samples for the winning peak.
    double octaveRival = 0;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        const double ratio = (45. + .25*static_cast<double>(i)) / result.bpm;
        if (std::abs(std::abs(std::log2(ratio)) - 1.) < .025)
            octaveRival = std::max(octaveRival,scores[i]);
    }
    const double separation = (best-octaveRival) / best;
    result.strength *= .60 + .40 * unit(separation/.17);
    if (result.strength < .18) return {};
    return result;
}

double octaveDistance(double a, double b)
{
    return std::abs(std::remainder(std::log2(a/b), 1.));
}
void summarizeTempos(std::vector<Tempo> candidates, BeatAnalysis& out)
{
    if (candidates.empty()) return;
    // Strength-weighted consensus; an octave alternative can support a tempo,
    // but exact agreement scores higher. Keep an actual estimate, not the
    // arithmetic mean of different speeds.
    std::size_t winner = 0;
    double best = -1.;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        double support = 0;
        for (const auto& t : candidates) {
            const double delta = std::abs(std::log2(t.bpm/candidates[i].bpm));
            support += t.strength * (std::exp(-.5*std::pow(delta/.035,2)) +
                                     .20*std::exp(-.5*std::pow(octaveDistance(t.bpm,candidates[i].bpm)/.035,2)));
        }
        if (support > best) { best = support; winner = i; }
    }
    const auto& t = candidates[winner];
    out.bpm = t.bpm; out.halfBpm = t.bpm/2; out.doubleBpm = t.bpm*2;
    out.beatOffsetSeconds = t.phase;
    double consistent = 0, total = 0;
    for (const auto& s : candidates) {
        total += s.strength;
        if (octaveDistance(t.bpm,s.bpm) < .07) consistent += s.strength;
        else if (t.strength >= .40 && s.strength >= .40) out.variableTempo = true;
    }
    out.bpmConfidence = t.strength * (.40 + .60*consistent/total);
}

struct TonalEvidence { Chroma bins{}; double seconds{}; };

// Each window is averaged down to ~11 kHz for pitch analysis; detected
// isolated peaks use parabolic interpolation, avoiding hard FFT-bin tuning.
// Reject frames without concentrated spectral peaks (noise / most drums).
void chromaOf(std::span<const float> source, double sr, TonalEvidence& ev,
              const Cancel& cancel)
{
    constexpr std::size_t fftSize=2048;
    static const Transform<fftSize> plan;
    const auto stride = static_cast<std::size_t>(std::max(1.0, std::round(sr/11025.)));
    const double ar = sr/static_cast<double>(stride);
    std::vector<double> signal;
    signal.reserve(source.size()/stride);
    for (std::size_t i = 0; i+stride <= source.size(); i += stride) {
        if (signal.size()%4096 == 0 && stopped(cancel)) return;
        double acc = 0;
        for (std::size_t j=0; j<stride; ++j)
            if (std::isfinite(source[i+j])) acc += std::clamp<double>(source[i+j], -8., 8.);
        signal.push_back(acc/static_cast<double>(stride));
    }
    constexpr auto hop = fftSize / 2;
    const int first = std::max(2, static_cast<int>(std::ceil(55.*fftSize/ar)));
    const int last = std::min(static_cast<int>(fftSize/2)-1, static_cast<int>(std::floor(3200.*fftSize/ar)));
    std::array<Complex,fftSize> buf{};
    std::array<double,fftSize/2+1> power{};
    for (std::size_t pos=0; pos+fftSize <= signal.size(); pos+=hop) {
        if (stopped(cancel)) return;
        double energy = 0;
        for (std::size_t i=0; i<fftSize; ++i) {
            const double s = signal[pos+i]*plan.hann[i];
            energy += s*s; buf[plan.reverse[i]] = Complex(s,0.);
        }
        if (energy/fftSize < 1.e-9) continue;
        plan.apply(buf);
        double total=0, strongest=0;
        for (int k=first-1; k<=last+1; ++k) {
            power[static_cast<std::size_t>(k)] = std::norm(buf[static_cast<std::size_t>(k)]);
            if (k>=first && k<=last) {
                total += power[static_cast<std::size_t>(k)];
                strongest = std::max(strongest,power[static_cast<std::size_t>(k)]);
            }
        }
        if (strongest < 1.e-10 || strongest < .045*total) continue;
        Chroma frame{};
        double peakPower=0;
        for (int k=first; k<=last; ++k) {
            const auto idx=static_cast<std::size_t>(k);
            const double p=power[idx], left=power[idx-1], right=power[idx+1];
            if (p < strongest*.012 || p < left || p <= right) continue;
            const double l=std::log(std::max(left,1.e-24)), c=std::log(p), r=std::log(std::max(right,1.e-24));
            const double curvature=l-2*c+r;
            const double delta=curvature < -1.e-12 ? std::clamp(.5*(l-r)/curvature,-.5,.5) : 0.;
            const double hz=(double(k)+delta)*ar/fftSize;
            const double pitch=69.+12.*std::log2(hz/440.);
            const int note=static_cast<int>(std::lround(pitch));
            if (note < 0 || note > 127) continue;
            const double tuning=std::exp(-.5*std::pow((pitch-note)/.32,2));
            // Compress amplitude for supporting chord voices, but do not elevate
            // broad leakage or overtones to the weight of the bass/fundamental.
            frame[static_cast<std::size_t>(note%12)] += std::sqrt(p)*tuning/std::sqrt(1.+hz/1100.);
            peakPower += p;
        }
        if (peakPower < .19*total) continue;
        const double sum=std::accumulate(frame.begin(),frame.end(),0.);
        if (sum <= 0.) continue;
        const double weight=std::min(1.,peakPower/total);
        for (std::size_t i=0;i<12;++i) ev.bins[i] += weight*frame[i]/sum;
        ev.seconds += double(hop)/ar;
    }
}

std::string keyLabel(int key)
{
    constexpr std::array<const char*,12> names{"C","C#","D","Eb","E","F","F#","G","Ab","A","Bb","B"};
    return std::string(names[static_cast<std::size_t>(key%12)]) + (key < 12 ? " major" : " minor");
}

void summarizeKey(const TonalEvidence& ev, BeatAnalysis& out)
{
    if (ev.seconds < .40) return;
    auto sorted=ev.bins;
    std::sort(sorted.rbegin(),sorted.rend());
    if (sorted[0] <= 0 || sorted[2] < .11*sorted[0]) return; // one pitch is not a key
    // Krumhansl-Kessler pitch-class profiles; Pearson correlation removes DC.
    constexpr Chroma major{6.35,2.23,3.48,2.33,4.38,4.09,2.52,5.19,2.39,3.66,2.29,2.88};
    constexpr Chroma minor{6.33,2.68,3.52,5.38,2.60,3.53,2.54,4.75,3.98,2.69,3.34,3.17};
    const double mean=std::accumulate(ev.bins.begin(),ev.bins.end(),0.)/12.;
    double variance=0;
    for (const double x : ev.bins) variance+=(x-mean)*(x-mean);
    const double contrast=std::sqrt(variance/12.)/mean;
    if (contrast < .22) return; // nearly uniform chroma, e.g. unpitched percussion
    double best=-2, second=-2;
    int firstKey=-1, nextKey=-1;
    for (int k=0;k<24;++k) {
        const auto& profile=k<12 ? major : minor;
        const double pm=std::accumulate(profile.begin(),profile.end(),0.)/12.;
        double pv=0, dot=0;
        for (std::size_t j=0;j<12;++j) {
            const double v=profile[j]-pm;
            dot+=(ev.bins[(j+static_cast<std::size_t>(k))%12]-mean)*v;
            pv+=v*v;
        }
        const double score=dot/std::sqrt(variance*pv);
        if (score>best) { second=best; nextKey=firstKey; best=score; firstKey=k; }
        else if (score>second) { second=score; nextKey=k; }
    }
    if (best < .43) return;
    out.key=firstKey; out.alternateKey=nextKey;
    out.keyName=keyLabel(firstKey); out.alternateKeyName=keyLabel(nextKey);
    out.keyConfidence=unit((best-.28)/.62)*(.35+.65*unit((best-second)/.23))
                      *(.65+.35*unit(ev.seconds/2.5))*unit(contrast/.45);
}
} // namespace

BeatAnalysis analyzeBeat(std::span<const float> mono, double sampleRate,
                         const std::function<bool()>& shouldCancel)
{
    // Latch cancellation even if a callback reports true only once.
    bool cancelled = false;
    const Cancel stop = [&] { return cancelled || (cancelled = stopped(shouldCancel)); };
    BeatAnalysis out;
    if (stop() || !std::isfinite(sampleRate) || sampleRate<4000. ||
        sampleRate>384000. || static_cast<double>(mono.size())<.4*sampleRate) return out;
    TonalEvidence tones;
    std::vector<Tempo> tempos;
    bool localChange=false;
    std::vector<Peak> introPeaks;
    for (const auto& win : sections(mono.size(),sampleRate)) {
        if (stop()) return {};
        const auto s=mono.subspan(win.begin,win.end-win.begin);
        const double start=double(win.begin)/sampleRate;
        auto peaks=onsets(s,sampleRate,start,stop);
        const auto tempo=tempoOf(peaks,stop);
        if (tempo.bpm>0) tempos.push_back(tempo);
        if (peaks.size()>=12 && peaks.back().t-peaks.front().t>=7.) {
            const auto mid=std::lower_bound(peaks.begin(),peaks.end(),(peaks.front().t+peaks.back().t)*.5,
                                            [](const Peak& p,double t){return p.t<t;});
            const auto a=tempoOf(std::vector<Peak>(peaks.begin(),mid),stop);
            const auto b=tempoOf(std::vector<Peak>(mid,peaks.end()),stop);
            if (a.strength>=.42 && b.strength>=.42 && octaveDistance(a.bpm,b.bpm)>.075) {
                localChange=true;
                if (tempo.bpm==0) { tempos.push_back(a); tempos.push_back(b); }
            }
        }
        if (win.begin==0) introPeaks=std::move(peaks);
        chromaOf(s,sampleRate,tones,stop);
    }
    if (stop()) return {};
    summarizeTempos(tempos,out);
    if (out.bpm>0) {
        const double period=60./out.bpm;
        if (period-out.beatOffsetSeconds < .012) out.beatOffsetSeconds=0.;
        out.firstBeatSeconds=out.beatOffsetSeconds;
        for (const auto& p : introPeaks) {
            const double n=std::round((p.t-out.beatOffsetSeconds)/period);
            const double grid=out.beatOffsetSeconds+n*period;
            if (grid>=0 && std::abs(p.t-grid)<=std::min(.055,.13*period)) {
                out.firstBeatSeconds=grid; break;
            }
        }
    }
    if (localChange && out.bpm>0) {
        out.variableTempo=true;
        out.bpmConfidence=std::min(out.bpmConfidence,.58);
    }
    summarizeKey(tones,out);
    return out;
}
} // namespace bithop
