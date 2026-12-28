#pragma once
#include "../../src/Arranger.h"
#include "../../src/midi/MidiFile.h"
#include <numeric>
#include <unordered_map>

// ============================================================================
// Ocena aranzacji oczami (uszami) sluchacza. W odroznieniu od routera zna caly utwor.
// ----------------------------------------------------------------------------
// Podstawa jest glosnosc czastkowa: kazda nuta pobudza pasma ERB, glosniejsze sasiadki ja maskuja,
// a waga nuty to ta czesc glosnosci, ktora w oryginale naprawde slychac. Z tego wynikaja skladowe:
//   melody     - ile melodii przetrwalo (melodia wskazana z perspektywy calego utworu)
//   bass       - ile przetrwalo najnizszego glosu
//   salience   - ile slyszalnej tresci przetrwalo w ogole
//   onsets     - F1 atakow: brakujace nuty i falszywe wejscia
//   harmony    - podobienstwo chromy
//   continuity - czy partie nie migocza i czy nuty nie sa ucinane
//   timbre     - czy partia trzyma sie jednej barwy (pulse / pila / trojkat) i nie skacze w trakcie nuty
//   drums      - ile (wazonych) uderzen perkusji zabrzmialo
// ============================================================================
struct Scores {
    static constexpr int COUNT = 8;
    static constexpr std::array<const char*, COUNT> NAMES = {"melody", "bass", "salience", "onsets", "harmony", "continuity", "timbre", "drums"};
    static constexpr std::array<float, COUNT> WEIGHTS = {0.30f, 0.12f, 0.08f, 0.10f, 0.12f, 0.16f, 0.08f, 0.04f};
    std::array<float, COUNT> value{};
    float total() const {
        float sum = 0.0f, weight = 0.0f;
        for (size_t i = 0; i < COUNT; i++) {
            sum += value[i] * WEIGHTS[i];
            weight += WEIGHTS[i];
        }
        return sum / weight;
    }
};

class Metrics {
public:
    struct FrameNote {
        int id, channel;
        float pitch, db, amplitude, salience;
        int8_t voice;
        bool sounding;
    };
    struct NoteInfo {
        int channel = 0;
        const Program* program = nullptr;
        double start = 0.0;
        int firstFrame = -1, firstVoiced = -1;
        int8_t voice = -1;
        bool doubledOnset = false; // atak slychac w unisonie z inna partia
        int jumps = 0; // zmiany kanalu NES w trakcie nuty
        float onsetSalience = 0.0f, total = 0.0f, played = 0.0f;
    };

    static constexpr int FRAME_TICKS = 6; // 40 Hz
    static constexpr float FRAME = FRAME_TICKS * Arranger::DT;

    template <class A> void capture(const A& arranger) {
        starts.push_back(items.size());
        for (const Note& n : arranger.activeNotes()) {
            if (!n.sounding && n.voice < 0)
                continue;
            const float amplitude = n.voice >= 0 ? arranger.voices[static_cast<size_t>(n.voice)].amplitude : 0.0f;
            items.push_back({n.id, n.channel, n.pitch, n.level + n.envelope, amplitude, 0.0f, static_cast<int8_t>(n.voice), n.sounding});
            NoteInfo& info = notes[n.id];
            if (info.firstFrame < 0) {
                info.channel = n.channel;
                info.program = n.program;
                info.start = n.start;
                info.firstFrame = static_cast<int>(starts.size()) - 1;
            }
        }
    }

    // `cut`: ile (wazonego) wybrzmienia poprzedniego uderzenia przepadlo przez to uderzenie
    void drum(float weight, bool played, float cut) {
        drumTotal += weight;
        if (played)
            drumPlayed += weight - 0.6f * cut;
    }

    // Kanal melodii w kazdej klatce. `melodyGuess` to wynik heurystyki takze wtedy, gdy znana jest etykieta.
    std::vector<int> melodyChannel, melodyGuess;
    int knownMelody = -1;

    bool soundsAt(size_t frame, int channel) const {
        for (size_t i = starts[frame]; i < starts[frame + 1]; i++)
            if (items[i].channel == channel && items[i].sounding)
                return true;
        return false;
    }

    Scores finish() {
        starts.push_back(items.size());
        const size_t frames = starts.size() - 1;
        for (size_t f = 0; f < frames; f++)
            computeSalience(f);
        findMelody(frames);
        melodyGuess = melodyChannel;
        if (knownMelody >= 0) // utwor z etykieta: liczymy prawdziwa melodie, a tam, gdzie milczy, nic
            std::ranges::fill(melodyChannel, knownMelody);

        double melody = 0, melodyAll = 0, bass = 0, bassAll = 0, salience = 0, salienceAll = 0, harmony = 0, harmonyAll = 0;
        for (size_t f = 0; f < frames; f++) {
            std::array<float, 12> original{}, heard{};
            const FrameNote *top = nullptr, *low = nullptr;
            float frameTotal = 0.0f;
            for (size_t i = starts[f]; i < starts[f + 1]; i++) {
                const FrameNote& n = items[i];
                if (!n.sounding)
                    continue;
                NoteInfo& info = notes[n.id];
                float q = quality(n, *info.program);
                if (q <= 0.0f)
                    q = doubled(f, n);
                salience += n.salience * q;
                salienceAll += n.salience;
                frameTotal += n.salience;
                const auto pc = static_cast<size_t>((static_cast<int>(std::lround(n.pitch)) % 12 + 12) % 12);
                original[pc] += n.salience;
                heard[pc] += q > 0 ? n.salience : 0.0f;
                if (n.channel == melodyChannel[f] && (!top || n.pitch > top->pitch))
                    top = &n;
                if (n.pitch < 60.0f && n.salience > 0.02f && (!low || n.pitch < low->pitch))
                    low = &n;
                account(info, n, static_cast<int>(f));
            }
            if (top) {
                melody += top->salience * std::max(quality(*top, *notes[top->id].program), doubled(f, *top));
                melodyAll += top->salience;
            }
            if (low) {
                bass += low->salience * std::max(quality(*low, *notes[low->id].program), doubled(f, *low));
                bassAll += low->salience;
            }
            float ab = 0, aa = 0, bb = 0;
            for (size_t p = 0; p < 12; p++) {
                ab += original[p] * heard[p];
                aa += original[p] * original[p];
                bb += heard[p] * heard[p];
            }
            if (aa > 0) {
                harmony += bb > 0 ? frameTotal * ab / (std::sqrt(aa) * std::sqrt(bb)) : 0.0f;
                harmonyAll += frameTotal;
            }
        }

        Scores s;
        s.value[0] = ratio(melody, melodyAll);
        s.value[1] = ratio(bass, bassAll);
        s.value[2] = ratio(salience, salienceAll);
        s.value[3] = onsetScore();
        s.value[4] = ratio(harmony, harmonyAll);
        s.value[5] = continuityScore();
        s.value[6] = timbreScore();
        s.value[7] = ratio(drumPlayed, drumTotal);
        return s;
    }

private:
    static constexpr int BANDS = 40;

    // Pominieta nuta zdwojona przez zagrana: unison slychac niemal w calosci, oktawe czesciowo.
    float doubled(size_t f, const FrameNote& n) {
        float credit = 0.0f;
        for (size_t i = starts[f]; i < starts[f + 1]; i++) {
            const FrameNote& m = items[i];
            if (m.voice < 0 || m.amplitude <= 0.0f)
                continue;
            const float gap = std::abs(m.pitch - n.pitch);
            const float c = gap < 0.5f ? 0.85f : std::abs(gap - 12.0f) < 0.3f ? 0.35f : 0.0f;
            if (c > credit) {
                credit = c;
                NoteInfo& info = notes[n.id];
                if (c > 0.8f && static_cast<int>(f) - info.firstFrame <= 1 && notes[m.id].start > info.start - 0.03)
                    info.doubledOnset = true;
            }
        }
        return credit;
    }

    static float ratio(double a, double b) { return b > 0 ? static_cast<float>(a / b) : 1.0f; }

    static float erbNumber(float hz) { return 21.4f * std::log10(1.0f + 0.00437f * hz); }

    // Podobienstwo barw z SoundWaveProfile.h konwertera; pierwiastek, bo barwa jest mniej wazna od obecnosci.
    static float quality(const FrameNote& n, const Program& p) {
        if (n.voice < 0 || n.amplitude <= 0.0f)
            return 0.0f;
        float similarity = 1.0f;
        const float tri = p.duty == 1 ? 0.55f : p.duty == 3 ? 0.60f : 0.65f;
        const float saw = p.duty == 1 ? 0.80f : p.duty == 3 ? 0.75f : 0.70f;
        const bool onPulse = n.voice < SAW;
        if (p.wave == Wave::Triangle)
            similarity = onPulse ? 0.60f : n.voice == SAW ? 0.50f : 1.0f;
        else if (p.wave == Wave::Saw)
            similarity = onPulse ? 0.75f : n.voice == SAW ? 1.0f : 0.50f;
        else
            similarity = onPulse ? 1.0f : n.voice == SAW ? saw : tri;
        float q = std::sqrt(similarity);
        if (n.voice == TRIANGLE) { // glosnosc trojkata jest stala
            const float error = std::abs(n.db + 8.0f);
            q *= std::clamp(1.0f - (error - 6.0f) * 0.025f, 0.5f, 1.0f);
        }
        return q;
    }

    static const std::array<std::array<float, BANDS>, 128 * 2>& spread() {
        // [2*klawisz + jasne]: pobudzenie pasm przez ton harmoniczny o poziomie 0 dB
        static const auto table = [] {
            std::array<std::array<float, BANDS>, 256> t{};
            for (int key = 0; key < 128; key++)
                for (int bright = 0; bright < 2; bright++)
                    for (int h = 1; h <= 8; h++) {
                        const float hz = 440.0f * std::exp2f(static_cast<float>(key - 69) / 12.0f) * static_cast<float>(h);
                        if (hz > 14000.0f)
                            break;
                        const float level = -std::log2f(static_cast<float>(h)) * (bright ? 5.0f : 10.0f) + (hz < 100 ? (hz - 100) * 0.15f : 0.0f);
                        const float center = erbNumber(hz);
                        for (int b = 0; b < BANDS; b++) {
                            const float d = static_cast<float>(b) - center;
                            const float db = level - (d > 0 ? d * 10.0f : -d * 25.0f);
                            if (db > -60.0f)
                                t[static_cast<size_t>(2 * key + bright)][static_cast<size_t>(b)] += std::pow(10.0f, db / 10.0f);
                        }
                    }
            return t;
        }();
        return table;
    }

    void computeSalience(size_t f) {
        constexpr float quiet = 1e-6f; // -60 dB: prog slyszalnosci
        std::array<float, BANDS> sum{};
        sum.fill(quiet);
        const auto row = [&](const FrameNote& n) -> const std::array<float, BANDS>& {
            const int key = std::clamp(static_cast<int>(std::lround(n.pitch)), 0, 127);
            return spread()[static_cast<size_t>(2 * key + (notes[n.id].program->wave == Wave::Saw || notes[n.id].program->duty < 3))];
        };
        for (size_t i = starts[f]; i < starts[f + 1]; i++) {
            const auto& r = row(items[i]);
            const float power = std::pow(10.0f, items[i].db / 10.0f);
            for (size_t b = 0; b < BANDS; b++)
                sum[b] += r[b] * power;
        }
        std::array<float, BANDS> density;
        const float floor = std::pow(quiet, 0.3f);
        for (size_t b = 0; b < BANDS; b++)
            density[b] = (std::pow(sum[b], 0.3f) - floor) / sum[b];
        for (size_t i = starts[f]; i < starts[f + 1]; i++) {
            const auto& r = row(items[i]);
            const float power = std::pow(10.0f, items[i].db / 10.0f);
            float n = 0.0f;
            for (size_t b = 0; b < BANDS; b++)
                n += r[b] * power * density[b];
            items[i].salience = n;
        }
    }

    // Melodia z perspektywy +-4 s: kanal z wyraznym, wysokim, jednoglosowym i zmiennym glosem.
    void findMelody(size_t frames) {
        constexpr int STEP = 20, HALF = 160; // 0.5 s, 4 s
        struct Cell { float top = 0, salience = 0, frames = 0, voices = 0, pitch = 0; };
        std::vector<std::array<Cell, 16>> prefix(frames / STEP + 2);
        std::vector<std::array<float, 16>> onsets(frames / STEP + 2);
        for (const auto& [id, n] : notes)
            onsets[static_cast<size_t>(n.firstFrame) / STEP][static_cast<size_t>(n.channel)] += 1.0f;
        for (size_t f = 0; f < frames; f++) {
            std::array<float, 16> top{}, best{};
            float highest = 0;
            auto& cells = prefix[f / STEP];
            for (size_t i = starts[f]; i < starts[f + 1]; i++) {
                const FrameNote& n = items[i];
                if (!n.sounding) continue;
                const auto c = static_cast<size_t>(n.channel);
                cells[c].voices += 1;
                if (n.pitch > top[c]) { top[c] = n.pitch; best[c] = n.salience; }
                if (n.salience > 0.03f) highest = std::max(highest, n.pitch);
            }
            for (size_t c = 0; c < 16; c++) {
                if (top[c] <= 0) continue;
                cells[c].frames += 1;
                cells[c].salience += best[c];
                cells[c].pitch += top[c];
                cells[c].top += top[c] >= highest - 0.1f;
            }
        }
        std::vector<int> choice(prefix.size(), -1);
        int previous = -1;
        for (size_t s = 0; s < prefix.size(); s++) {
            std::array<Cell, 16> w{};
            std::array<float, 16> count{};
            const size_t from = s > HALF / STEP ? s - HALF / STEP : 0, to = std::min(prefix.size(), s + HALF / STEP + 1);
            for (size_t k = from; k < to; k++)
                for (size_t c = 0; c < 16; c++) {
                    w[c].top += prefix[k][c].top; w[c].salience += prefix[k][c].salience; w[c].frames += prefix[k][c].frames;
                    w[c].voices += prefix[k][c].voices; w[c].pitch += prefix[k][c].pitch; count[c] += onsets[k][c];
                }
            float best = -1e9f;
            for (int c = 0; c < 16; c++) {
                const Cell& x = w[static_cast<size_t>(c)];
                if (x.frames < 20) continue;
                const float span = static_cast<float>((to - from) * STEP);
                const float key = x.pitch / x.frames, rate = count[static_cast<size_t>(c)] / (span * FRAME);
                const float score = 1.5f * std::log(x.salience / x.frames + 1e-4f) + 1.5f * x.top / x.frames + 1.5f * x.frames / x.voices +
                                    0.8f * std::min(1.0f, x.frames / span * 1.6f) - (key < 55 ? (55 - key) * 0.15f : 0.0f) -
                                    (key > 90 ? (key - 90) * 0.1f : 0.0f) - std::abs(std::log2(std::max(rate, 0.1f) / 3.0f)) * 0.35f +
                                    (c == previous ? 0.4f : 0.0f);
                if (score > best) { best = score; choice[s] = c; }
            }
            previous = choice[s];
        }
        melodyChannel.resize(frames);
        for (size_t f = 0; f < frames; f++)
            melodyChannel[f] = choice[f / STEP];
    }

    void account(NoteInfo& info, const FrameNote& n, int frame) {
        info.total += n.salience;
        if (frame - info.firstFrame <= 3)
            info.onsetSalience = std::max(info.onsetSalience, n.salience);
        if (n.voice >= 0) {
            if (info.firstVoiced < 0) info.firstVoiced = frame;
            info.jumps += info.voice >= 0 && info.voice != n.voice;
            info.voice = n.voice;
            info.played += n.salience;
        }
    }

    float onsetScore() const {
        double wanted = 0, hit = 0, extra = 0;
        for (const auto& [id, n] : notes) {
            wanted += n.onsetSalience;
            if (n.firstVoiced < 0 || n.doubledOnset) {
                hit += n.doubledOnset ? 0.85 * n.onsetSalience : 0.0;
                continue;
            }
            if (n.firstVoiced - n.firstFrame <= 1) hit += n.onsetSalience;
            else extra += n.onsetSalience; // wejscie nie w pore brzmi jak dodatkowy akcent
        }
        const double recall = ratio(hit, wanted), precision = ratio(hit, hit + extra);
        return static_cast<float>(2 * recall * precision / std::max(1e-9, recall + precision));
    }

    float continuityScore() const {
        std::vector<const NoteInfo*> order;
        for (const auto& [id, n] : notes) order.push_back(&n);
        std::ranges::sort(order, [](auto a, auto b) { return a->start < b->start; });
        struct Last { double start = -10; bool played = false; };
        std::array<Last, 16> last{};
        double flips = 0, pairs = 0, cut = 0, played = 0;
        for (size_t i = 0; i < order.size();) {
            const NoteInfo& n = *order[i];
            // Akord liczy sie jako jedno zdarzenie partii: slychac ja, gdy gra choc jeden skladnik.
            bool on = false;
            float weight = 0;
            size_t j = i;
            std::array<bool, 16> seen{};
            for (; j < order.size() && order[j]->start < n.start + 0.012; j++) {
                const NoteInfo& m = *order[j];
                seen[static_cast<size_t>(m.channel)] = true;
                if (m.firstVoiced >= 0) {
                    played += m.total;
                    cut += m.total - m.played;
                }
            }
            for (size_t c = 0; c < 16; c++) {
                if (!seen[c]) continue;
                on = false; weight = 0;
                for (size_t k = i; k < j; k++)
                    if (order[k]->channel == static_cast<int>(c)) {
                        on |= order[k]->firstVoiced >= 0 && order[k]->firstVoiced - order[k]->firstFrame <= 1;
                        weight = std::max(weight, order[k]->onsetSalience);
                    }
                if (n.start - last[c].start < 1.5) {
                    pairs += weight;
                    if (on != last[c].played) flips += weight;
                }
                last[c] = {n.start, on};
            }
            i = j;
        }
        return 1.0f - 0.5f * ratio(2.0 * flips, pairs + 1e-9) - 0.5f * ratio(2.0 * cut, played + 1e-9);
    }

    float timbreScore() const {
        const auto kind = [](int voice) { return voice < SAW ? 0 : voice; };
        std::vector<const NoteInfo*> order;
        for (const auto& [id, n] : notes)
            if (n.firstVoiced >= 0) order.push_back(&n);
        std::ranges::sort(order, [](auto a, auto b) { return a->start < b->start; });
        struct Last { double start = -10; int kind = -1; };
        std::array<Last, 16> last{};
        double changes = 0, pairs = 0, jumps = 0, all = 0;
        for (const NoteInfo* n : order) {
            jumps += std::min(n->jumps, 2) * n->onsetSalience;
            all += n->onsetSalience;
            Last& l = last[static_cast<size_t>(n->channel)];
            if (n->start - l.start < 0.012) continue; // kolejny skladnik akordu
            if (n->start - l.start < 2.0) {
                pairs += n->onsetSalience;
                if (kind(n->voice) != l.kind) changes += n->onsetSalience;
            }
            l = {n->start, kind(n->voice)};
        }
        return std::max(0.0f, 1.0f - ratio(1.5 * changes, pairs + 1e-9) - ratio(2.0 * jumps, all + 1e-9));
    }

    std::vector<FrameNote> items;
    std::vector<size_t> starts;
    std::unordered_map<int, NoteInfo> notes;
    double drumTotal = 0, drumPlayed = 0;
};
