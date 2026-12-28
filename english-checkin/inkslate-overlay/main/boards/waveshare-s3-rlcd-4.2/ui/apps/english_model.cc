// 英语打卡纯逻辑实现（M1）。契约见 english_model.h 与 docs/contracts/M1-english-model.md。
// 无 LVGL / ESP-IDF 依赖；只使用 C++ 标准库。词库为自编样本（3–6 年级各 20 词）。
#include "ui/apps/english_model.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <utility>

namespace rlcd_ui {
namespace {

constexpr int kNoDay = -1000000000;
constexpr int kMaxStage = 6;

struct WordState {
    bool introduced = false;
    int stage = 0;
    int due_day = 0;
    int reps = 0;
    int lapses = 0;
};

struct TaskState {
    int word_index = 0;
    EnglishTaskType type = EnglishTaskType::kMeaning;
    bool is_new = false;
    bool is_retry = false;
    bool study_seen = false;
    int selected = -1;       // 0..2 after answer; -1 unanswered
    int correct_index = -1;  // 0..2 after entering quiz/feedback
    bool answered = false;
    bool correct = false;
    bool done = false;
    bool first_wrong = false;
};

bool IsLeapYear(int y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

// Howard Hinnant 的 civil-from-days / days-from-civil 算法（纯整数，避免时区依赖）。
int DaysFromCivil(int y, unsigned m, unsigned d) {
    y -= m <= 2 ? 1 : 0;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153u * (m + (m > 2 ? -3u : 9u)) + 2u) / 5u + d - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + static_cast<int>(doe) - 719468;
}

void CivilFromDays(int z, int* y, unsigned* m, unsigned* d) {
    z += 719468;
    const int era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    const int yy = static_cast<int>(yoe) + era * 400;
    const unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const unsigned mp = (5u * doy + 2u) / 153u;
    const unsigned dd = doy - (153u * mp + 2u) / 5u + 1u;
    const unsigned mm = mp < 10u ? mp + 3u : mp - 9u;
    *y = yy + (mm <= 2u ? 1 : 0);
    *m = mm;
    *d = dd;
}

std::string LowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool IsAsciiWordChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '\'';
}

// 在例句中把目标词（ASCII 大小写不敏感、词边界）首次出现替换为 repl。
std::string ReplaceWord(const std::string& text, const std::string& word,
                        const std::string& repl) {
    if (word.empty()) return text;
    const std::string lower_text = LowerAscii(text);
    const std::string lower_word = LowerAscii(word);
    size_t pos = 0;
    while (true) {
        pos = lower_text.find(lower_word, pos);
        if (pos == std::string::npos) return text;
        const size_t end = pos + lower_word.size();
        const bool left_ok = (pos == 0) || !IsAsciiWordChar(text[pos - 1]);
        const bool right_ok = (end >= text.size()) || !IsAsciiWordChar(text[end]);
        if (left_ok && right_ok) {
            return text.substr(0, pos) + repl + text.substr(end);
        }
        ++pos;
    }
}

std::string IntToStr(int v) { return std::to_string(v); }

}  // namespace

struct EnglishLearningEngine::Impl {
    int grade = kDefaultGrade;
    int pending_grade = 0;  // 0 = 无；仅“今日已打卡后切年级”暂存
    int last_checkin_day = kNoDay;
    int streak = 0;
    int total_days = 0;
    int session_day = kNoDay;
    int current_index = -1;
    std::vector<WordState> words;
    std::vector<TaskState> tasks;

    Impl() { Reset(); }

    void Reset() {
        grade = kDefaultGrade;
        pending_grade = 0;
        last_checkin_day = kNoDay;
        streak = 0;
        total_days = 0;
        session_day = kNoDay;
        current_index = -1;
        words.assign(static_cast<size_t>(kWordCount), WordState{});
        tasks.clear();
    }

    static const EnglishWord& WordAt(int word_index) {
        return EnglishLearningEngine::Words()[static_cast<size_t>(word_index)];
    }

    static int TypeOrdinal(EnglishTaskType type) { return static_cast<int>(type); }

    static EnglishTaskType RetryType(EnglishTaskType first) {
        switch (first) {
            case EnglishTaskType::kMeaning:
                return EnglishTaskType::kCloze;
            case EnglishTaskType::kCloze:
                return EnglishTaskType::kMeaning;
            case EnglishTaskType::kSpelling:
                return EnglishTaskType::kMeaning;
        }
        return EnglishTaskType::kMeaning;
    }

    static EnglishTaskType ReviewTypeForStage(int stage) {
        if (stage <= 1) return EnglishTaskType::kMeaning;
        if (stage <= 3) return EnglishTaskType::kCloze;
        return EnglishTaskType::kSpelling;
    }

    // 选项词下标（按选项顺序写入 out[3]）与正确位置。
    void BuildOptions(int word_index, EnglishTaskType type, int day, int out[3],
                      int* correct_pos) const {
        const int start = EnglishLearningEngine::GradeStart(grade);
        const int local = word_index - start;
        uint32_t h = static_cast<uint32_t>(day) * 2654435761u +
                     static_cast<uint32_t>(word_index) * 40503u +
                     static_cast<uint32_t>(TypeOrdinal(type)) * 97u + 0x9e3779b9u;
        h ^= h >> 16;
        h *= 0x7feb352du;
        h ^= h >> 15;
        const int cpos = static_cast<int>(h % 3u);
        static const int kSteps[8] = {1, 3, 7, 9, 11, 13, 17, 19};
        const int step = kSteps[(h >> 8) % 8u];
        int d[2] = {0, 0};
        int n = 0;
        for (int k = 1; k < 20 && n < 2; ++k) {
            const int cand = start + (local + step * k) % 20;
            if (cand == word_index) continue;
            bool dup = false;
            for (int j = 0; j < n; ++j) {
                if (d[j] == cand) dup = true;
            }
            if (!dup) d[n++] = cand;
        }
        int di = 0;
        for (int j = 0; j < 3; ++j) {
            if (j == cpos) {
                out[j] = word_index;
            } else {
                out[j] = d[di++];
            }
        }
        *correct_pos = cpos;
    }

    std::string OptionText(int option_word_index, EnglishTaskType type) const {
        const EnglishWord& w = WordAt(option_word_index);
        return type == EnglishTaskType::kMeaning ? std::string(w.meaning) : std::string(w.word);
    }

    EnglishPhase PhaseOf() const {
        if (tasks.empty()) return EnglishPhase::kNoTasks;
        if (current_index < 0 || current_index >= static_cast<int>(tasks.size())) {
            return EnglishPhase::kDone;
        }
        const TaskState& t = tasks[static_cast<size_t>(current_index)];
        if (t.done) return EnglishPhase::kDone;
        if (t.answered) return EnglishPhase::kFeedback;
        if (t.is_new && !t.study_seen) return EnglishPhase::kStudy;
        return EnglishPhase::kQuiz;
    }

    int CountIntroduced() const {
        const int start = EnglishLearningEngine::GradeStart(grade);
        int n = 0;
        for (int i = start; i < start + kWordsPerGrade; ++i) {
            if (words[static_cast<size_t>(i)].introduced) ++n;
        }
        return n;
    }

    int CountMastered() const {
        const int start = EnglishLearningEngine::GradeStart(grade);
        int n = 0;
        for (int i = start; i < start + kWordsPerGrade; ++i) {
            const WordState& ws = words[static_cast<size_t>(i)];
            if (ws.introduced && ws.stage >= 4) ++n;
        }
        return n;
    }

    int CompletedCount() const {
        int n = 0;
        for (const auto& t : tasks) {
            if (t.done) ++n;
        }
        return n;
    }

    int DisplayStreak(int day) const {
        if (last_checkin_day == day || last_checkin_day == day - 1) return streak;
        return 0;
    }

    void BuildSession(int day) {
        session_day = day;
        tasks.clear();
        current_index = -1;
        const int start = EnglishLearningEngine::GradeStart(grade);
        std::vector<int> due;
        std::vector<int> fresh;
        for (int i = start; i < start + kWordsPerGrade; ++i) {
            const WordState& ws = words[static_cast<size_t>(i)];
            if (ws.introduced && ws.due_day <= day) due.push_back(i);
            if (!ws.introduced) fresh.push_back(i);
        }
        std::stable_sort(due.begin(), due.end(), [this](int a, int b) {
            const int da = words[static_cast<size_t>(a)].due_day;
            const int db = words[static_cast<size_t>(b)].due_day;
            if (da != db) return da < db;
            return a < b;
        });
        if (due.size() > static_cast<size_t>(kReviewWordsPerDay)) {
            due.resize(static_cast<size_t>(kReviewWordsPerDay));
        }
        if (fresh.size() > static_cast<size_t>(kNewWordsPerDay)) {
            fresh.resize(static_cast<size_t>(kNewWordsPerDay));
        }
        const size_t slots = std::max(fresh.size(), due.size());
        for (size_t i = 0; i < slots; ++i) {
            if (i < fresh.size()) {
                TaskState t;
                t.word_index = fresh[i];
                t.type = EnglishTaskType::kMeaning;
                t.is_new = true;
                tasks.push_back(t);
            }
            if (i < due.size()) {
                TaskState t;
                t.word_index = due[i];
                const int stage = words[static_cast<size_t>(due[i])].stage;
                t.type = ReviewTypeForStage(stage);
                t.is_new = false;
                tasks.push_back(t);
            }
        }
        if (!tasks.empty()) current_index = 0;
    }

    void EnsureDay(int day) {
        if (session_day == day) return;
        if (pending_grade != 0) {
            grade = pending_grade;
            pending_grade = 0;
        }
        BuildSession(day);
    }

    void WriteCheckin(int day) {
        if (last_checkin_day == day) return;
        if (last_checkin_day == day - 1) {
            ++streak;
        } else {
            streak = 1;
        }
        last_checkin_day = day;
        ++total_days;
    }

    bool HasRetryForWord(int word_index) const {
        for (const auto& t : tasks) {
            if (t.is_retry && t.word_index == word_index) return true;
        }
        return false;
    }

    void FinalizeCorrect(TaskState& t, int day) {
        WordState& ws = words[static_cast<size_t>(t.word_index)];
        ws.introduced = true;
        if (t.is_retry) {
            ws.stage = std::max(0, ws.stage - 1);
            ws.due_day = day + 1;
        } else {
            ws.stage = std::min(kMaxStage, ws.stage + 1);
            ws.due_day = day + EnglishLearningEngine::IntervalDays(ws.stage);
        }
        ++ws.reps;
    }

    void FinalizeWrongTwice(TaskState& t, int day) {
        WordState& ws = words[static_cast<size_t>(t.word_index)];
        ws.introduced = true;
        ws.stage = 0;
        ws.due_day = day + 1;
        ++ws.lapses;
    }

    int OptionAt(const TaskState& t, int option_index, int day) const {
        int opts[3] = {0, 0, 0};
        int cpos = 0;
        BuildOptions(t.word_index, t.type, day, opts, &cpos);
        if (option_index < 0 || option_index > 2) return -1;
        return opts[option_index];
    }

    int CorrectPos(const TaskState& t, int day) const {
        int opts[3] = {0, 0, 0};
        int cpos = 0;
        BuildOptions(t.word_index, t.type, day, opts, &cpos);
        return cpos;
    }

    std::string BuildSpeakText(const TaskState& t, EnglishPhase phase, int day) const {
        const EnglishWord& w = WordAt(t.word_index);
        if (phase == EnglishPhase::kStudy) {
            return std::string("新词 ") + w.word + "，意思是" + w.meaning + "。例句：" + w.example;
        }
        if (phase == EnglishPhase::kQuiz) {
            if (t.type == EnglishTaskType::kMeaning) {
                return std::string("请听单词：") + w.word + "。请选择它的中文意思。";
            }
            if (t.type == EnglishTaskType::kCloze) {
                const std::string blanked = ReplaceWord(w.example, w.word, "空格");
                return std::string("请听句子：") + blanked + " 空格处应该选哪个单词？";
            }
            return std::string("请根据中文意思选择正确拼写：") + w.meaning + "。";
        }
        if (phase == EnglishPhase::kFeedback) {
            const int cpos = CorrectPos(t, day);
            const int correct_word = OptionAt(t, cpos, day);
            const std::string correct_text = OptionText(correct_word, t.type);
            std::string out = t.correct ? "回答正确。" : "再想一想。正确答案是 ";
            if (!t.correct) out += correct_text + "。";
            out += std::string(w.word) + "，" + w.meaning + "。例句：" + w.example;
            if (!t.correct && !t.is_retry) {
                out += " 已加入今天稍后再练。";
            } else if (!t.correct && t.is_retry) {
                out += " 这个词之后会再复习。";
            } else if (t.correct && t.is_retry) {
                out += " 巩固完成。";
            }
            return out;
        }
        if (phase == EnglishPhase::kDone) {
            return "今日英语打卡完成，已连续打卡 " + IntToStr(DisplayStreak(day)) + " 天。";
        }
        return "今日没有到期任务，休息一下，明天再来。";
    }

    std::string BuildFeedbackDetail(const TaskState& t, int day) const {
        const EnglishWord& w = WordAt(t.word_index);
        const int cpos = CorrectPos(t, day);
        const int correct_word = OptionAt(t, cpos, day);
        const std::string correct_text = OptionText(correct_word, t.type);
        if (t.correct) {
            return "答案正确。" + std::string(w.word) + " 的意思是 " + w.meaning + "。" +
                   (t.is_retry ? "巩固正确。" : "");
        }
        if (!t.is_retry) {
            return "正确答案：" + correct_text + "。这个词已加入今天稍后再练。";
        }
        return "正确答案：" + correct_text + "。这个词之后会再复习。";
    }

    EnglishTaskView BuildTaskView(int task_index, int day) const {
        const TaskState& t = tasks[static_cast<size_t>(task_index)];
        const EnglishWord& w = WordAt(t.word_index);
        const EnglishPhase phase = PhaseOf();
        EnglishTaskView v;
        v.position = task_index + 1;
        v.type = t.type;
        v.kind = t.is_retry ? EnglishTaskKind::kRetry
                            : (t.is_new ? EnglishTaskKind::kNew : EnglishTaskKind::kReview);
        v.retry = t.is_retry;
        v.study_seen = t.study_seen;
        v.done = t.done;
        if (phase == EnglishPhase::kStudy) {
            v.word = w.word;
            v.meaning = w.meaning;
            v.example = w.example;
            v.prompt = w.word;
            v.selected = -1;
            v.correct_index = -1;
        } else if (phase == EnglishPhase::kQuiz) {
            int opts[3] = {0, 0, 0};
            int cpos = 0;
            BuildOptions(t.word_index, t.type, day, opts, &cpos);
            for (int i = 0; i < 3; ++i) v.options.push_back(OptionText(opts[i], t.type));
            v.correct_index = cpos;
            v.selected = t.selected >= 0 ? t.selected : 0;
            if (t.type == EnglishTaskType::kMeaning) {
                v.word = w.word;
                v.prompt = w.word;
            } else if (t.type == EnglishTaskType::kCloze) {
                v.prompt = ReplaceWord(w.example, w.word, "____");
            } else {
                v.prompt = w.meaning;
            }
        } else if (phase == EnglishPhase::kFeedback) {
            int opts[3] = {0, 0, 0};
            int cpos = 0;
            BuildOptions(t.word_index, t.type, day, opts, &cpos);
            for (int i = 0; i < 3; ++i) v.options.push_back(OptionText(opts[i], t.type));
            v.correct_index = cpos;
            v.selected = t.selected;
            v.correct = t.correct;
            v.word = w.word;
            v.meaning = w.meaning;
            v.example = w.example;
            if (t.type == EnglishTaskType::kMeaning) {
                v.prompt = w.word;
            } else if (t.type == EnglishTaskType::kCloze) {
                v.prompt = ReplaceWord(w.example, w.word, "____");
            } else {
                v.prompt = w.meaning;
            }
        }
        v.speak_text = BuildSpeakText(t, phase, day);
        return v;
    }

    EnglishSnapshot Snapshot(int day) {
        EnsureDay(day);
        EnglishSnapshot s;
        s.phase = PhaseOf();
        s.grade = grade;
        s.day_number = day;
        s.total = static_cast<int>(tasks.size());
        s.completed = CompletedCount();
        s.has_task = current_index >= 0 && current_index < static_cast<int>(tasks.size());
        s.index = s.has_task ? current_index + 1 : 0;
        s.learned_words = CountIntroduced();
        s.mastered_words = CountMastered();
        s.grade_words = kWordsPerGrade;
        s.checkin.today_checked = last_checkin_day == day;
        s.checkin.streak = DisplayStreak(day);
        s.checkin.total_days = total_days;
        s.checkin.just_completed = false;
        if (s.has_task) {
            s.task = BuildTaskView(current_index, day);
            s.speak_text = s.task.speak_text;
            if (s.phase == EnglishPhase::kFeedback) {
                const TaskState& t = tasks[static_cast<size_t>(current_index)];
                s.feedback.title = t.correct ? "回答正确" : "再想一想";
                s.feedback.detail = BuildFeedbackDetail(t, day);
            }
        } else {
            s.speak_text = BuildSpeakText(TaskState{}, s.phase, day);
        }
        return s;
    }

    std::string Serialize() const {
        std::ostringstream out;
        out << "v" << kStateVersion << "\n";
        out << "g " << grade << "\n";
        out << "pg " << pending_grade << "\n";
        out << "ci " << last_checkin_day << " " << streak << " " << total_days << "\n";
        out << "s " << session_day << " " << current_index << "\n";
        for (int i = 0; i < kWordCount; ++i) {
            const WordState& ws = words[static_cast<size_t>(i)];
            if (!ws.introduced) continue;
            out << "p " << i << " " << ws.stage << " " << ws.due_day << " " << ws.reps
                << " " << ws.lapses << "\n";
        }
        for (const auto& t : tasks) {
            out << "t " << t.word_index << " " << static_cast<int>(t.type) << " "
                << (t.is_new ? 1 : 0) << " " << (t.is_retry ? 1 : 0) << " "
                << (t.study_seen ? 1 : 0) << " " << t.selected << " " << t.correct_index
                << " " << (t.answered ? 1 : 0) << " " << (t.correct ? 1 : 0) << " "
                << (t.done ? 1 : 0) << " " << (t.first_wrong ? 1 : 0) << "\n";
        }
        return out.str();
    }

    bool Deserialize(const std::string& data) {
        Impl tmp;
        tmp.Reset();
        std::istringstream in(data);
        std::string line;
        if (!std::getline(in, line) || line != "v1") {
            Reset();
            return false;
        }
        bool got_g = false, got_pg = false, got_ci = false, got_s = false;
        bool seen_word[kWordCount] = {};
        while (std::getline(in, line)) {
            if (line.empty()) continue;
            std::istringstream ls(line);
            std::string tag;
            ls >> tag;
            if (tag == "g") {
                int v = 0;
                if (got_g || !(ls >> v) || !EnglishLearningEngine::IsValidGrade(v)) {
                    Reset();
                    return false;
                }
                tmp.grade = v;
                got_g = true;
            } else if (tag == "pg") {
                int v = 0;
                if (got_pg || !(ls >> v) || !(v == 0 || EnglishLearningEngine::IsValidGrade(v))) {
                    Reset();
                    return false;
                }
                tmp.pending_grade = v;
                got_pg = true;
            } else if (tag == "ci") {
                int last = 0, streak = 0, total = 0;
                if (got_ci || !(ls >> last >> streak >> total) || streak < 0 || total < 0 ||
                    streak > total) {
                    Reset();
                    return false;
                }
                tmp.last_checkin_day = last;
                tmp.streak = streak;
                tmp.total_days = total;
                got_ci = true;
            } else if (tag == "s") {
                int day = 0, cur = -1;
                if (got_s || !(ls >> day >> cur)) {
                    Reset();
                    return false;
                }
                tmp.session_day = day;
                tmp.current_index = cur;
                got_s = true;
            } else if (tag == "p") {
                int idx = -1, stage = 0, due = 0, reps = 0, lapses = 0;
                if (!(ls >> idx >> stage >> due >> reps >> lapses) || idx < 0 ||
                    idx >= kWordCount || seen_word[idx] || stage < 0 || stage > kMaxStage ||
                    reps < 0 || lapses < 0) {
                    Reset();
                    return false;
                }
                WordState ws;
                ws.introduced = true;
                ws.stage = stage;
                ws.due_day = due;
                ws.reps = reps;
                ws.lapses = lapses;
                tmp.words[static_cast<size_t>(idx)] = ws;
                seen_word[idx] = true;
            } else if (tag == "t") {
                int wi = -1, type = -1, is_new = 0, is_retry = 0, study_seen = 0;
                int selected = -1, correct_index = -1, answered = 0, correct = 0, done = 0;
                int first_wrong = 0;
                if (!(ls >> wi >> type >> is_new >> is_retry >> study_seen >> selected >>
                      correct_index >> answered >> correct >> done >> first_wrong) ||
                    wi < 0 || wi >= kWordCount || type < 0 || type > 2 || is_new < 0 ||
                    is_new > 1 || is_retry < 0 || is_retry > 1 || study_seen < 0 ||
                    study_seen > 1 || selected < -1 || selected > 2 || correct_index < -1 ||
                    correct_index > 2 || answered < 0 || answered > 1 || correct < 0 ||
                    correct > 1 || done < 0 || done > 1 || first_wrong < 0 || first_wrong > 1) {
                    Reset();
                    return false;
                }
                TaskState t;
                t.word_index = wi;
                t.type = static_cast<EnglishTaskType>(type);
                t.is_new = is_new != 0;
                t.is_retry = is_retry != 0;
                t.study_seen = study_seen != 0;
                t.selected = selected;
                t.correct_index = correct_index;
                t.answered = answered != 0;
                t.correct = correct != 0;
                t.done = done != 0;
                t.first_wrong = first_wrong != 0;
                tmp.tasks.push_back(t);
            } else {
                Reset();
                return false;
            }
        }
        if (!got_g || !got_pg || !got_ci || !got_s) {
            Reset();
            return false;
        }
        const int n = static_cast<int>(tmp.tasks.size());
        if (n == 0) {
            if (tmp.current_index != -1) {
                Reset();
                return false;
            }
        } else {
            if (tmp.current_index < -1 || tmp.current_index >= n) {
                Reset();
                return false;
            }
            if (tmp.current_index == -1) {
                for (const auto& t : tmp.tasks) {
                    if (!t.done) {
                        Reset();
                        return false;
                    }
                }
            } else {
                for (int i = 0; i < tmp.current_index; ++i) {
                    if (!tmp.tasks[static_cast<size_t>(i)].done) {
                        Reset();
                        return false;
                    }
                }
                if (tmp.tasks[static_cast<size_t>(tmp.current_index)].done) {
                    Reset();
                    return false;
                }
            }
        }
        *this = std::move(tmp);
        return true;
    }
};

void EnglishLearningEngine::ResetAll() { impl_->Reset(); }

const std::vector<EnglishWord>& EnglishLearningEngine::Words() {
    static const std::vector<EnglishWord> kWords = {
        // ---- 三年级（20）----
        {"apple", "苹果", "I eat an apple every day.", 3},
        {"banana", "香蕉", "The banana is yellow.", 3},
        {"book", "书", "This is my English book.", 3},
        {"cat", "猫", "The cat is under the chair.", 3},
        {"dog", "狗", "My dog likes to run.", 3},
        {"egg", "鸡蛋", "I have an egg for breakfast.", 3},
        {"fish", "鱼", "The fish can swim.", 3},
        {"green", "绿色", "The leaves are green.", 3},
        {"happy", "开心的", "I am happy to see you.", 3},
        {"milk", "牛奶", "I drink milk in the morning.", 3},
        {"mother", "妈妈", "My mother helps me study.", 3},
        {"orange", "橙子", "I want an orange.", 3},
        {"pen", "钢笔", "I write with a pen.", 3},
        {"red", "红色", "My bag is red.", 3},
        {"school", "学校", "We go to school together.", 3},
        {"sister", "姐妹", "My sister likes books.", 3},
        {"teacher", "老师", "Our teacher is kind.", 3},
        {"water", "水", "Please drink some water.", 3},
        {"white", "白色", "The snow is white.", 3},
        {"yellow", "黄色", "The sun is yellow.", 3},
        // ---- 四年级（20）----
        {"bedroom", "卧室", "My bedroom is small and clean.", 4},
        {"breakfast", "早餐", "I have breakfast at seven.", 4},
        {"brother", "兄弟", "My brother plays football.", 4},
        {"clean", "干净的", "Please keep the room clean.", 4},
        {"cloudy", "多云的", "It is cloudy today.", 4},
        {"cook", "做饭", "My father can cook noodles.", 4},
        {"doctor", "医生", "The doctor helps sick people.", 4},
        {"farmer", "农民", "The farmer works on the farm.", 4},
        {"kitchen", "厨房", "Mum is in the kitchen.", 4},
        {"library", "图书馆", "We read books in the library.", 4},
        {"music", "音乐", "I listen to music after dinner.", 4},
        {"nurse", "护士", "The nurse is very kind.", 4},
        {"often", "经常", "I often walk to school.", 4},
        {"rainy", "下雨的", "It is rainy this morning.", 4},
        {"running", "跑步", "Running is good for us.", 4},
        {"sunny", "晴朗的", "It is sunny today.", 4},
        {"swimming", "游泳", "Swimming is my favourite sport.", 4},
        {"windy", "有风的", "It is windy outside.", 4},
        {"winter", "冬天", "Winter is cold in Beijing.", 4},
        {"worker", "工人", "The worker builds houses.", 4},
        // ---- 五年级（20）----
        {"autumn", "秋天", "Autumn is a cool season.", 5},
        {"beautiful", "美丽的", "The park is beautiful in spring.", 5},
        {"bicycle", "自行车", "I ride my bicycle to the park.", 5},
        {"bridge", "桥", "The bridge is over the river.", 5},
        {"careless", "粗心的", "Be careful, do not be careless.", 5},
        {"carefully", "仔细地", "Please read the question carefully.", 5},
        {"dangerous", "危险的", "Playing near the road is dangerous.", 5},
        {"exciting", "令人兴奋的", "The football game is exciting.", 5},
        {"forest", "森林", "Many animals live in the forest.", 5},
        {"healthy", "健康的", "Fruit and sport help us stay healthy.", 5},
        {"mountain", "山", "We climbed the mountain last week.", 5},
        {"museum", "博物馆", "The museum is near the station.", 5},
        {"river", "河流", "The river runs through the city.", 5},
        {"spring", "春天", "Spring comes after winter.", 5},
        {"summer", "夏天", "We often swim in summer.", 5},
        {"tired", "疲倦的", "I feel tired after the long walk.", 5},
        {"trip", "旅行", "Our class trip is next Friday.", 5},
        {"village", "村庄", "My grandparents live in a small village.", 5},
        {"wonderful", "精彩的", "We had a wonderful day.", 5},
        {"worried", "担心的", "She is worried about the test.", 5},
        // ---- 六年级（20）----
        {"answer", "回答", "Please answer my question.", 6},
        {"borrow", "借入", "Can I borrow your ruler?", 6},
        {"decide", "决定", "We need to decide where to go.", 6},
        {"environment", "环境", "Everyone should protect the environment.", 6},
        {"future", "未来", "I want to be a doctor in the future.", 6},
        {"invent", "发明", "People invent new things every year.", 6},
        {"invite", "邀请", "I will invite my friends to the party.", 6},
        {"journey", "旅程", "The train journey takes two hours.", 6},
        {"knowledge", "知识", "Books give us knowledge.", 6},
        {"mistake", "错误", "Do not be afraid of making a mistake.", 6},
        {"plan", "计划", "We made a plan for the weekend.", 6},
        {"pollution", "污染", "Air pollution is a serious problem.", 6},
        {"practice", "练习", "Daily practice helps us improve.", 6},
        {"prepare", "准备", "We prepare for the English test together.", 6},
        {"protect", "保护", "We must protect wild animals.", 6},
        {"recycle", "回收利用", "We can recycle paper and bottles.", 6},
        {"remember", "记住", "Remember to bring your notebook.", 6},
        {"solve", "解决", "We can solve this problem together.", 6},
        {"tradition", "传统", "Spring Festival is an important tradition.", 6},
        {"useful", "有用的", "A dictionary is a useful tool.", 6},
    };
    return kWords;
}

EnglishLearningEngine::EnglishLearningEngine() : impl_(new Impl()) {}
EnglishLearningEngine::~EnglishLearningEngine() = default;

EnglishSnapshot EnglishLearningEngine::View(int day_number) { return impl_->Snapshot(day_number); }

EnglishSnapshot EnglishLearningEngine::StartOrResume(int day_number) {
    impl_->EnsureDay(day_number);
    return impl_->Snapshot(day_number);
}

bool EnglishLearningEngine::SetGrade(int grade, int day_number) {
    if (!IsValidGrade(grade)) return false;
    if (impl_->last_checkin_day == day_number) {
        if (grade == impl_->grade) {
            impl_->pending_grade = 0;
        } else {
            impl_->pending_grade = grade;
        }
        return true;
    }
    impl_->grade = grade;
    impl_->pending_grade = 0;
    impl_->BuildSession(day_number);
    return true;
}

bool EnglishLearningEngine::SubmitAnswer(int option_index, int day_number) {
    impl_->EnsureDay(day_number);
    if (impl_->PhaseOf() != EnglishPhase::kQuiz) return false;
    if (option_index < 0 || option_index > 2) return false;
    TaskState& t = impl_->tasks[static_cast<size_t>(impl_->current_index)];
    if (t.answered) return false;
    const int cpos = impl_->CorrectPos(t, day_number);
    t.selected = option_index;
    t.correct_index = cpos;
    t.answered = true;
    t.correct = (option_index == cpos);
    if (t.correct) {
        impl_->FinalizeCorrect(t, day_number);
    } else if (!t.is_retry) {
        t.first_wrong = true;
        if (!impl_->HasRetryForWord(t.word_index)) {
            TaskState r;
            r.word_index = t.word_index;
            r.type = Impl::RetryType(t.type);
            r.is_new = false;
            r.is_retry = true;
            impl_->tasks.push_back(r);
        }
    } else {
        impl_->FinalizeWrongTwice(t, day_number);
    }
    return true;
}

bool EnglishLearningEngine::Advance(int day_number) {
    impl_->EnsureDay(day_number);
    const EnglishPhase phase = impl_->PhaseOf();
    if (phase == EnglishPhase::kStudy) {
        impl_->tasks[static_cast<size_t>(impl_->current_index)].study_seen = true;
        return true;
    }
    if (phase != EnglishPhase::kFeedback) return false;
    TaskState& t = impl_->tasks[static_cast<size_t>(impl_->current_index)];
    t.done = true;
    int next = -1;
    for (size_t i = 0; i < impl_->tasks.size(); ++i) {
        if (!impl_->tasks[i].done) {
            next = static_cast<int>(i);
            break;
        }
    }
    if (next >= 0) {
        impl_->current_index = next;
    } else {
        impl_->current_index = -1;
        impl_->WriteCheckin(day_number);
    }
    return true;
}

std::vector<EnglishTaskSummary> EnglishLearningEngine::TodayTasks(int day_number) {
    impl_->EnsureDay(day_number);
    std::vector<EnglishTaskSummary> out;
    out.reserve(impl_->tasks.size());
    for (size_t i = 0; i < impl_->tasks.size(); ++i) {
        const TaskState& t = impl_->tasks[i];
        EnglishTaskSummary s;
        s.position = static_cast<int>(i) + 1;
        s.type = t.type;
        s.kind = t.is_retry ? EnglishTaskKind::kRetry
                            : (t.is_new ? EnglishTaskKind::kNew : EnglishTaskKind::kReview);
        s.status = t.done ? "done"
                          : (static_cast<int>(i) == impl_->current_index ? "current" : "pending");
        out.push_back(s);
    }
    return out;
}

EnglishProgress EnglishLearningEngine::Progress(int day_number) {
    impl_->EnsureDay(day_number);
    EnglishProgress p;
    p.phase = impl_->PhaseOf();
    p.grade = impl_->grade;
    p.day_number = day_number;
    p.today_total = static_cast<int>(impl_->tasks.size());
    p.today_completed = impl_->CompletedCount();
    p.today_checked = impl_->last_checkin_day == day_number;
    p.streak = impl_->DisplayStreak(day_number);
    p.total_days = impl_->total_days;
    p.learned_words = impl_->CountIntroduced();
    p.mastered_words = impl_->CountMastered();
    p.grade_words = kWordsPerGrade;
    return p;
}

bool EnglishLearningEngine::IsValidGrade(int grade) {
    return grade >= kMinGrade && grade <= kMaxGrade;
}

int EnglishLearningEngine::GradeStart(int grade) {
    if (!IsValidGrade(grade)) return 0;
    return (grade - kMinGrade) * kWordsPerGrade;
}

int EnglishLearningEngine::DayNumber(int year, int month, int day) {
    if (month < 1 || month > 12 || day < 1 || day > 31) return kNoDay;
    const int md[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int dim = md[month - 1];
    if (month == 2 && IsLeapYear(year)) dim = 29;
    if (day > dim) return kNoDay;
    return DaysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
}

bool EnglishLearningEngine::DayToDate(int day_number, int* year, int* month, int* day) {
    if (year == nullptr || month == nullptr || day == nullptr) return false;
    unsigned m = 0, d = 0;
    int y = 0;
    CivilFromDays(day_number, &y, &m, &d);
    *year = y;
    *month = static_cast<int>(m);
    *day = static_cast<int>(d);
    return true;
}

std::string EnglishLearningEngine::FormatDate(int day_number) {
    int y = 0, m = 0, d = 0;
    if (!DayToDate(day_number, &y, &m, &d)) return "";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
    return buf;
}

const char* EnglishLearningEngine::PhaseName(EnglishPhase phase) {
    switch (phase) {
        case EnglishPhase::kStudy:
            return "study";
        case EnglishPhase::kQuiz:
            return "quiz";
        case EnglishPhase::kFeedback:
            return "feedback";
        case EnglishPhase::kDone:
            return "done";
        case EnglishPhase::kNoTasks:
            return "no_tasks";
    }
    return "no_tasks";
}

const char* EnglishLearningEngine::TaskTypeName(EnglishTaskType type) {
    switch (type) {
        case EnglishTaskType::kMeaning:
            return "meaning";
        case EnglishTaskType::kCloze:
            return "cloze";
        case EnglishTaskType::kSpelling:
            return "spelling";
    }
    return "meaning";
}

const char* EnglishLearningEngine::TaskKindName(EnglishTaskKind kind) {
    switch (kind) {
        case EnglishTaskKind::kNew:
            return "new";
        case EnglishTaskKind::kReview:
            return "review";
        case EnglishTaskKind::kRetry:
            return "retry";
    }
    return "new";
}

int EnglishLearningEngine::IntervalDays(int stage) {
    static const int kIntervals[7] = {0, 1, 3, 7, 15, 30, 60};
    if (stage < 1 || stage > 6) return 0;
    return kIntervals[stage];
}

std::string EnglishLearningEngine::Serialize() const { return impl_->Serialize(); }

bool EnglishLearningEngine::Deserialize(const std::string& data) {
    return impl_->Deserialize(data);
}

}  // namespace rlcd_ui
