// 英语打卡 M1 目标测试（独立可执行：纯标准库 + english_model.cc，无 LVGL/ESP-IDF）。
// 由 ui/tests/run_tests.ps1 的第二段与 docs/evidence/M1 的 Linux 命令调用。
#include "ui/apps/english_model.h"
#include "ui/apps/english_tools.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using rlcd_ui::EnglishLearningEngine;
using rlcd_ui::EnglishPhase;
using rlcd_ui::EnglishProgress;
using rlcd_ui::EnglishSnapshot;
using rlcd_ui::EnglishTaskKind;
using rlcd_ui::EnglishTaskSummary;
using rlcd_ui::EnglishTaskType;
using rlcd_ui::EnglishToolService;
using rlcd_ui::EnglishWord;

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                                   \
    do {                                                                              \
        ++g_checks;                                                                   \
        if (!(cond)) {                                                                \
            ++g_failures;                                                             \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);               \
        }                                                                             \
    } while (0)

#define CHECK_EQ_INT(actual, expected)                                                \
    do {                                                                              \
        ++g_checks;                                                                   \
        const long long a_ = static_cast<long long>(actual);                          \
        const long long e_ = static_cast<long long>(expected);                        \
        if (a_ != e_) {                                                               \
            ++g_failures;                                                             \
            std::printf("FAIL %s:%d: %s == %s (got %lld, want %lld)\n", __FILE__,     \
                        __LINE__, #actual, #expected, a_, e_);                        \
        }                                                                             \
    } while (0)

#define CHECK_EQ_STR(actual, expected)                                                \
    do {                                                                              \
        ++g_checks;                                                                   \
        const std::string a_ = std::string(actual);                                   \
        const std::string e_ = std::string(expected);                                 \
        if (a_ != e_) {                                                               \
            ++g_failures;                                                             \
            std::printf("FAIL %s:%d: %s == %s (got '%s', want '%s')\n", __FILE__,     \
                        __LINE__, #actual, #expected, a_.c_str(), e_.c_str());        \
        }                                                                             \
    } while (0)

int Day1() { return EnglishLearningEngine::DayNumber(2026, 12, 28); }

bool HasBank() {
    if (EnglishLearningEngine::Words().size() !=
        static_cast<size_t>(EnglishLearningEngine::kWordCount)) {
        CHECK(EnglishLearningEngine::Words().size() ==
              static_cast<size_t>(EnglishLearningEngine::kWordCount));
        return false;
    }
    return true;
}

std::string Lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool Contains(const std::string& haystack, const std::string& needle) {
    return !needle.empty() && haystack.find(needle) != std::string::npos;
}

bool ContainsCI(const std::string& haystack, const std::string& needle) {
    return Contains(Lower(haystack), Lower(needle));
}

std::string UpperAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return s;
}

// 测试用极简 JSON 取值（只针对本模块固定结构；不追求通用解析器）。
bool JsonString(const std::string& json, const std::string& key, std::string* out,
                size_t from = 0) {
    const std::string pat = "\"" + key + "\":\"";
    size_t pos = json.find(pat, from);
    if (pos == std::string::npos) return false;
    size_t i = pos + pat.size();
    std::string res;
    while (i < json.size()) {
        const char c = json[i];
        if (c == '\\' && i + 1 < json.size()) {
            res += json[i + 1];
            i += 2;
            continue;
        }
        if (c == '"') break;
        res += c;
        ++i;
    }
    *out = res;
    return true;
}

bool JsonInt(const std::string& json, const std::string& key, int* out, size_t from = 0) {
    const std::string pat = "\"" + key + "\":";
    size_t pos = json.find(pat, from);
    if (pos == std::string::npos) return false;
    size_t i = pos + pat.size();
    if (i < json.size() && json[i] == '-') ++i;
    const size_t start = i;
    while (i < json.size() && json[i] >= '0' && json[i] <= '9') ++i;
    if (i == start) return false;
    *out = std::atoi(json.substr(pos + pat.size(), i - (pos + pat.size())).c_str());
    return true;
}

bool JsonBool(const std::string& json, const std::string& key, bool* out, size_t from = 0) {
    const std::string pat = "\"" + key + "\":";
    size_t pos = json.find(pat, from);
    if (pos == std::string::npos) return false;
    pos += pat.size();
    if (json.compare(pos, 4, "true") == 0) {
        *out = true;
        return true;
    }
    if (json.compare(pos, 5, "false") == 0) {
        *out = false;
        return true;
    }
    return false;
}

// 提取 "task":{...}（task 内无嵌套对象）。
std::string TaskObject(const std::string& json) {
    const std::string pat = "\"task\":{";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return "";
    const size_t begin = pos + pat.size();
    const size_t end = json.find('}', begin);
    if (end == std::string::npos) return "";
    return json.substr(begin, end - begin);
}

// 提取 "tasks":[...] 数组文本（元素内无嵌套数组）。
std::string TasksArray(const std::string& json) {
    const std::string pat = "\"tasks\":[";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return "";
    const size_t begin = pos + pat.size();
    const size_t end = json.find(']', begin);
    if (end == std::string::npos) return "";
    return json.substr(begin, end - begin);
}

// 完成当前及后续所有任务（全部选正确），直到 done/no_tasks。返回最终快照。
EnglishSnapshot CompleteAllCorrect(EnglishLearningEngine& e, int day) {
    EnglishSnapshot v = e.View(day);
    for (int guard = 0; guard < 400; ++guard) {
        if (v.phase == EnglishPhase::kStudy) {
            CHECK(e.Advance(day));
        } else if (v.phase == EnglishPhase::kQuiz) {
            const int ci = v.task.correct_index;
            CHECK(ci >= 0 && ci < 3);
            CHECK(e.SubmitAnswer(ci, day));
        } else if (v.phase == EnglishPhase::kFeedback) {
            CHECK(e.Advance(day));
        } else {
            break;
        }
        v = e.View(day);
    }
    return v;
}

// quiz 态：非法选项与 Advance 都不得改变状态。
void CheckNoChangeOnInvalid(EnglishLearningEngine& e, int day) {
    const std::string before = e.Serialize();
    CHECK(!e.SubmitAnswer(-1, day));
    CHECK(!e.SubmitAnswer(3, day));
    CHECK(!e.Advance(day));
    CHECK_EQ_STR(e.Serialize(), before);
}

// feedback 态：重复提交不得改变状态；Advance 是合法动作，不在此检查。
void CheckSubmitNoChangeOnInvalid(EnglishLearningEngine& e, int day) {
    const std::string before = e.Serialize();
    CHECK(!e.SubmitAnswer(0, day));
    CHECK(!e.SubmitAnswer(2, day));
    CHECK(!e.SubmitAnswer(-1, day));
    CHECK(!e.SubmitAnswer(3, day));
    CHECK_EQ_STR(e.Serialize(), before);
}

void TestBankAndDateHelpers() {
    if (!HasBank()) return;
    const auto& words = EnglishLearningEngine::Words();
    CHECK_EQ_INT(EnglishLearningEngine::kWordCount, 80);
    CHECK_EQ_INT(EnglishLearningEngine::kWordsPerGrade, 20);
    std::vector<std::string> seen_words;
    std::vector<std::string> seen_meanings;
    for (int grade = 3; grade <= 6; ++grade) {
        const int start = EnglishLearningEngine::GradeStart(grade);
        CHECK_EQ_INT(start, (grade - 3) * 20);
        int count = 0;
        for (const auto& w : words) {
            if (w.grade != grade) continue;
            ++count;
            CHECK(w.word != nullptr && w.word[0] != '\0');
            CHECK(w.meaning != nullptr && w.meaning[0] != '\0');
            CHECK(w.example != nullptr && w.example[0] != '\0');
            CHECK(ContainsCI(w.example, w.word));  // cloze 挖空前提
            CHECK(std::find(seen_words.begin(), seen_words.end(), w.word) == seen_words.end());
            CHECK(std::find(seen_meanings.begin(), seen_meanings.end(), w.meaning) ==
                  seen_meanings.end());
            seen_words.push_back(w.word);
            seen_meanings.push_back(w.meaning);
        }
        CHECK_EQ_INT(count, 20);
    }
    for (int grade = 2; grade <= 7; ++grade) {
        CHECK_EQ_INT(EnglishLearningEngine::IsValidGrade(grade), grade >= 3 && grade <= 6);
    }
    CHECK_EQ_INT(EnglishLearningEngine::IntervalDays(0), 0);
    CHECK_EQ_INT(EnglishLearningEngine::IntervalDays(1), 1);
    CHECK_EQ_INT(EnglishLearningEngine::IntervalDays(2), 3);
    CHECK_EQ_INT(EnglishLearningEngine::IntervalDays(3), 7);
    CHECK_EQ_INT(EnglishLearningEngine::IntervalDays(4), 15);
    CHECK_EQ_INT(EnglishLearningEngine::IntervalDays(5), 30);
    CHECK_EQ_INT(EnglishLearningEngine::IntervalDays(6), 60);
    CHECK_EQ_INT(EnglishLearningEngine::IntervalDays(7), 0);

    const int d = EnglishLearningEngine::DayNumber(2026, 12, 28);
    CHECK_EQ_INT(EnglishLearningEngine::DayNumber(1970, 1, 1), 0);
    CHECK(d > 20000);
    int y = 0, m = 0, dd = 0;
    CHECK(EnglishLearningEngine::DayToDate(d, &y, &m, &dd));
    CHECK_EQ_INT(y, 2026);
    CHECK_EQ_INT(m, 12);
    CHECK_EQ_INT(dd, 28);
    CHECK_EQ_STR(EnglishLearningEngine::FormatDate(d), "2026-12-28");
    CHECK_EQ_INT(EnglishLearningEngine::DayNumber(2028, 3, 1) -
                     EnglishLearningEngine::DayNumber(2028, 2, 28),
                 2);  // 闰年
    CHECK_EQ_STR(EnglishLearningEngine::PhaseName(EnglishPhase::kStudy), "study");
    CHECK_EQ_STR(EnglishLearningEngine::PhaseName(EnglishPhase::kQuiz), "quiz");
    CHECK_EQ_STR(EnglishLearningEngine::PhaseName(EnglishPhase::kFeedback), "feedback");
    CHECK_EQ_STR(EnglishLearningEngine::PhaseName(EnglishPhase::kDone), "done");
    CHECK_EQ_STR(EnglishLearningEngine::PhaseName(EnglishPhase::kNoTasks), "no_tasks");
    CHECK_EQ_STR(EnglishLearningEngine::TaskTypeName(EnglishTaskType::kMeaning), "meaning");
    CHECK_EQ_STR(EnglishLearningEngine::TaskTypeName(EnglishTaskType::kCloze), "cloze");
    CHECK_EQ_STR(EnglishLearningEngine::TaskTypeName(EnglishTaskType::kSpelling), "spelling");
    CHECK_EQ_STR(EnglishLearningEngine::TaskKindName(EnglishTaskKind::kNew), "new");
    CHECK_EQ_STR(EnglishLearningEngine::TaskKindName(EnglishTaskKind::kReview), "review");
    CHECK_EQ_STR(EnglishLearningEngine::TaskKindName(EnglishTaskKind::kRetry), "retry");
}

void TestInitialPlanStudyAndQuiz() {
    if (!HasBank()) return;
    const int d = Day1();
    EnglishLearningEngine e;
    const EnglishSnapshot s = e.StartOrResume(d);
    CHECK(s.phase == EnglishPhase::kStudy);
    CHECK_EQ_INT(s.grade, 3);
    CHECK_EQ_INT(s.total, 5);
    CHECK_EQ_INT(s.index, 1);
    CHECK_EQ_INT(s.completed, 0);
    CHECK(s.has_task);
    CHECK(s.task.kind == EnglishTaskKind::kNew);
    CHECK(s.task.type == EnglishTaskType::kMeaning);
    const auto& w0 = EnglishLearningEngine::Words()[0];
    CHECK_EQ_STR(s.task.word, w0.word);
    CHECK_EQ_STR(s.task.meaning, w0.meaning);
    CHECK_EQ_STR(s.task.example, w0.example);
    CHECK_EQ_STR(s.task.prompt, w0.word);
    CHECK(s.task.options.empty());
    CHECK_EQ_INT(s.task.correct_index, -1);
    CHECK(Contains(s.task.speak_text, w0.word));
    CHECK(Contains(s.task.speak_text, w0.meaning));
    CHECK(!s.checkin.today_checked);
    CHECK_EQ_INT(s.checkin.streak, 0);
    CHECK_EQ_INT(s.checkin.total_days, 0);
    CHECK_EQ_INT(s.learned_words, 0);
    CHECK_EQ_INT(s.mastered_words, 0);
    CHECK_EQ_INT(s.grade_words, 20);

    const std::vector<EnglishTaskSummary> tasks = e.TodayTasks(d);
    CHECK_EQ_INT(tasks.size(), 5);
    CHECK_EQ_STR(tasks[0].status, "current");
    CHECK_EQ_STR(tasks[1].status, "pending");
    CHECK(tasks[0].kind == EnglishTaskKind::kNew);

    // study 阶段不能直接作答；状态不变。
    {
        const std::string before = e.Serialize();
        CHECK(!e.SubmitAnswer(0, d));
        CHECK(!e.SubmitAnswer(-1, d));
        CHECK_EQ_STR(e.Serialize(), before);
    }

    CHECK(e.Advance(d));  // study -> quiz
    const EnglishSnapshot q = e.View(d);
    CHECK(q.phase == EnglishPhase::kQuiz);
    CHECK_EQ_INT(q.total, 5);
    CHECK_EQ_INT(q.completed, 0);
    CHECK_EQ_INT(q.task.options.size(), 3);
    CHECK(!q.task.options[0].empty());
    CHECK(!q.task.options[1].empty());
    CHECK(!q.task.options[2].empty());
    CHECK(q.task.options[0] != q.task.options[1]);
    CHECK(q.task.options[0] != q.task.options[2]);
    CHECK(q.task.options[1] != q.task.options[2]);
    CHECK(q.task.correct_index >= 0 && q.task.correct_index < 3);
    CHECK_EQ_STR(q.task.options[q.task.correct_index], w0.meaning);
    CHECK_EQ_STR(q.task.word, w0.word);
    CHECK(q.task.meaning.empty());
    CHECK(q.task.example.empty());
    CHECK(!q.checkin.today_checked);
    // quiz 阶段 Advance 不合法，必须不变。
    CheckNoChangeOnInvalid(e, d);
}

void TestCorrectFlowCheckinAndSameDayIdempotent() {
    if (!HasBank()) return;
    const int d = Day1();
    EnglishLearningEngine e;
    e.StartOrResume(d);
    CHECK(e.Advance(d));
    CHECK(e.SubmitAnswer(e.View(d).task.correct_index, d));
    const EnglishSnapshot f = e.View(d);
    CHECK(f.phase == EnglishPhase::kFeedback);
    CHECK(f.task.correct);
    CHECK(f.task.selected == f.task.correct_index);
    CHECK(!f.checkin.today_checked);
    CHECK_EQ_INT(f.completed, 0);
    CHECK_EQ_STR(f.task.word, EnglishLearningEngine::Words()[0].word);
    CHECK(!f.task.meaning.empty());
    CHECK(!f.task.example.empty());
    CHECK(Contains(f.task.speak_text, f.task.word));
    CHECK(Contains(f.task.speak_text, f.task.meaning));
    CheckSubmitNoChangeOnInvalid(e, d);

    const EnglishSnapshot done = CompleteAllCorrect(e, d);
    CHECK(done.phase == EnglishPhase::kDone);
    CHECK_EQ_INT(done.total, 5);
    CHECK_EQ_INT(done.completed, 5);
    CHECK_EQ_INT(done.index, 0);
    CHECK(!done.has_task);
    CHECK(done.checkin.today_checked);
    CHECK_EQ_INT(done.checkin.streak, 1);
    CHECK_EQ_INT(done.checkin.total_days, 1);
    CHECK_EQ_INT(done.learned_words, 5);
    CHECK_EQ_INT(done.grade_words, 20);

    const std::vector<EnglishTaskSummary> tasks = e.TodayTasks(d);
    CHECK_EQ_INT(tasks.size(), 5);
    for (const auto& t : tasks) CHECK_EQ_STR(t.status, "done");

    const std::string done_ser = e.Serialize();
    const EnglishSnapshot again = e.StartOrResume(d);
    CHECK(again.phase == EnglishPhase::kDone);
    CHECK(again.checkin.today_checked);
    CHECK_EQ_INT(again.checkin.streak, 1);
    CHECK_EQ_INT(again.checkin.total_days, 1);
    CHECK_EQ_INT(again.total, 5);
    CHECK(!e.Advance(d));
    const EnglishProgress p = e.Progress(d);
    CHECK(p.today_checked);
    CHECK_EQ_INT(p.streak, 1);
    CHECK_EQ_INT(p.total_days, 1);
    CHECK_EQ_INT(p.today_total, 5);
    CHECK_EQ_INT(p.today_completed, 5);
    CHECK_EQ_INT(p.learned_words, 5);
    CHECK_EQ_INT(p.grade_words, 20);
    CHECK_EQ_STR(e.Serialize(), done_ser);
}

void TestWrongOnceThenRetryCorrect() {
    if (!HasBank()) return;
    const int d1 = Day1();
    const int d2 = d1 + 1;
    EnglishLearningEngine e;
    e.StartOrResume(d1);
    CHECK(e.Advance(d1));
    EnglishSnapshot q = e.View(d1);
    const int wrong = (q.task.correct_index + 1) % 3;
    CHECK(e.SubmitAnswer(wrong, d1));
    EnglishSnapshot f = e.View(d1);
    CHECK(f.phase == EnglishPhase::kFeedback);
    CHECK(!f.task.correct);
    CHECK_EQ_INT(f.task.selected, wrong);
    CHECK_EQ_INT(f.total, 6);  // 当天末尾追加 1 个 retry
    CHECK_EQ_INT(f.completed, 0);
    CHECK(!f.checkin.today_checked);
    CHECK_EQ_INT(e.Progress(d1).learned_words, 0);  // 新词尚未 finalized
    CHECK(f.feedback.title.find("再") != std::string::npos);
    CHECK(Contains(f.task.speak_text, f.task.options[f.task.correct_index]));

    CHECK(e.Advance(d1));
    EnglishSnapshot after = e.View(d1);
    CHECK(after.phase == EnglishPhase::kStudy);  // 下一题是下一个新词
    CHECK_EQ_INT(after.index, 2);
    CHECK_EQ_INT(after.completed, 1);
    CHECK_EQ_INT(after.total, 6);
    CHECK(!after.checkin.today_checked);

    // 走完剩余任务；最后是 retry（kind=retry、题不同于首次）。
    bool saw_retry = false;
    for (int guard = 0; guard < 50; ++guard) {
        EnglishSnapshot v = e.View(d1);
        if (v.phase == EnglishPhase::kDone) break;
        if (v.phase == EnglishPhase::kStudy) {
            CHECK(e.Advance(d1));
            continue;
        }
        if (v.phase == EnglishPhase::kQuiz) {
            if (v.task.kind == EnglishTaskKind::kRetry) {
                saw_retry = true;
                CHECK(v.task.retry);
                CHECK_EQ_INT(v.index, 6);
                CHECK(v.task.type == EnglishTaskType::kCloze);  // meaning -> cloze
                CHECK_EQ_INT(v.total, 6);
                CHECK(Contains(v.task.prompt, "____"));
                CHECK(v.task.word.empty());
                CHECK(v.task.example.empty());
                CHECK(!ContainsCI(v.task.speak_text, v.task.options[v.task.correct_index]));
            }
            CHECK(e.SubmitAnswer(v.task.correct_index, d1));
            continue;
        }
        if (v.phase == EnglishPhase::kFeedback) {
            CHECK(e.Advance(d1));
            continue;
        }
        break;
    }
    CHECK(saw_retry);
    EnglishSnapshot done = e.View(d1);
    CHECK(done.phase == EnglishPhase::kDone);
    CHECK_EQ_INT(done.total, 6);
    CHECK_EQ_INT(done.completed, 6);
    CHECK(done.checkin.today_checked);
    CHECK_EQ_INT(done.checkin.streak, 1);
    CHECK_EQ_INT(done.checkin.total_days, 1);
    CHECK_EQ_INT(done.learned_words, 5);

    // 次日：apple（首次答错、retry 才正确）应到期复习。
    EnglishSnapshot d2s = e.StartOrResume(d2);
    CHECK(d2s.phase == EnglishPhase::kStudy);
    CHECK_EQ_INT(d2s.total, 8);  // 5 新词 + 3 到期复习
    CHECK(!d2s.checkin.today_checked);
    CHECK_EQ_INT(d2s.checkin.streak, 1);  // 昨天已打卡，今天尚未打卡
    CHECK(e.Advance(d2));
    q = e.View(d2);
    CHECK(e.SubmitAnswer(q.task.correct_index, d2));
    CHECK(e.Advance(d2));
    q = e.View(d2);
    CHECK(q.phase == EnglishPhase::kQuiz);
    CHECK(q.task.kind == EnglishTaskKind::kReview);
    CHECK(q.task.type == EnglishTaskType::kMeaning);
    CHECK_EQ_STR(q.task.word, EnglishLearningEngine::Words()[0].word);  // apple
    CHECK_EQ_STR(q.task.options[q.task.correct_index],
                 std::string(EnglishLearningEngine::Words()[0].meaning));
}

void TestWrongTwiceNoInfiniteRetry() {
    if (!HasBank()) return;
    const int d1 = Day1();
    const int d2 = d1 + 1;
    EnglishLearningEngine e;
    e.StartOrResume(d1);
    CHECK(e.Advance(d1));
    EnglishSnapshot q = e.View(d1);
    CHECK(e.SubmitAnswer((q.task.correct_index + 1) % 3, d1));
    CHECK(e.Advance(d1));
    bool saw_retry = false;
    for (int guard = 0; guard < 60; ++guard) {
        EnglishSnapshot v = e.View(d1);
        if (v.phase == EnglishPhase::kDone) break;
        if (v.phase == EnglishPhase::kStudy) {
            CHECK(e.Advance(d1));
            continue;
        }
        if (v.phase == EnglishPhase::kQuiz) {
            int pick = v.task.correct_index;
            if (v.task.kind == EnglishTaskKind::kRetry) {
                saw_retry = true;
                pick = (v.task.correct_index + 1) % 3;  // retry 再错
            }
            CHECK(e.SubmitAnswer(pick, d1));
            continue;
        }
        if (v.phase == EnglishPhase::kFeedback) {
            CHECK(e.Advance(d1));
            continue;
        }
        break;
    }
    CHECK(saw_retry);
    EnglishSnapshot done = e.View(d1);
    CHECK(done.phase == EnglishPhase::kDone);
    CHECK_EQ_INT(done.total, 6);  // 最多一次 retry
    CHECK_EQ_INT(done.completed, 6);
    CHECK(done.checkin.today_checked);
    CHECK_EQ_INT(done.learned_words, 5);

    // 次日仍应到期复习 apple（stage=0、due=次日）。
    EnglishSnapshot d2s = e.StartOrResume(d2);
    CHECK_EQ_INT(d2s.total, 8);
    CHECK(e.Advance(d2));
    q = e.View(d2);
    CHECK(e.SubmitAnswer(q.task.correct_index, d2));
    CHECK(e.Advance(d2));
    q = e.View(d2);
    CHECK(q.task.kind == EnglishTaskKind::kReview);
    CHECK_EQ_STR(q.task.word, EnglishLearningEngine::Words()[0].word);
}

void TestRetryUnfinishedAcrossDay() {
    if (!HasBank()) return;
    const int d1 = Day1();
    const int d2 = d1 + 1;
    EnglishLearningEngine e;
    e.StartOrResume(d1);
    CHECK(e.Advance(d1));
    EnglishSnapshot q = e.View(d1);
    CHECK(e.SubmitAnswer((q.task.correct_index + 1) % 3, d1));
    CHECK(e.Advance(d1));  // 进入第 2 题，但当天不再继续
    {
        // 同日重新打开：恢复同一会话，retry 仍在末尾。
        const EnglishSnapshot same = e.StartOrResume(d1);
        CHECK(same.phase == EnglishPhase::kStudy);
        CHECK_EQ_INT(same.total, 6);
        CHECK_EQ_INT(same.completed, 1);
        CHECK_EQ_INT(e.Progress(d1).learned_words, 0);
        CHECK(!same.checkin.today_checked);
    }
    // 跨日：未 finalize 的新词 apple 仍以新词出现；第 2 个新词也仍可作为新词。
    const EnglishSnapshot d2s = e.StartOrResume(d2);
    CHECK(d2s.phase == EnglishPhase::kStudy);
    CHECK_EQ_INT(d2s.total, 5);  // 无到期复习；5 个新词
    CHECK(!d2s.checkin.today_checked);
    CHECK_EQ_INT(d2s.checkin.streak, 0);
    // 完成 d2 的第一个新词（apple）以证明它仍在队列；此时第二个新词就是 banana。
    CHECK(e.Advance(d2));
    q = e.View(d2);
    CHECK_EQ_STR(q.task.word, EnglishLearningEngine::Words()[0].word);
    CHECK(e.SubmitAnswer(q.task.correct_index, d2));
    CHECK(e.Advance(d2));
    q = e.View(d2);
    CHECK(q.phase == EnglishPhase::kStudy);
    CHECK_EQ_STR(q.task.word, EnglishLearningEngine::Words()[1].word);
}

void TestPlanInterleavingSpacingAndTypes() {
    if (!HasBank()) return;
    const int base = Day1();
    EnglishLearningEngine e;
    // Day 1 全对。
    CHECK(CompleteAllCorrect(e, base).phase == EnglishPhase::kDone);
    // Day 2：5 新 + 3 复习，交错 N,R,N,R,N,R,N,N。
    const std::vector<EnglishTaskSummary> t2 = e.TodayTasks(base + 1);
    CHECK_EQ_INT(t2.size(), 8);
    const EnglishTaskKind expected2[8] = {
        EnglishTaskKind::kNew,    EnglishTaskKind::kReview, EnglishTaskKind::kNew,
        EnglishTaskKind::kReview, EnglishTaskKind::kNew,    EnglishTaskKind::kReview,
        EnglishTaskKind::kNew,    EnglishTaskKind::kNew};
    for (int i = 0; i < 8; ++i) {
        CHECK(t2[i].kind == expected2[i]);
        CHECK_EQ_INT(t2[i].position, i + 1);
    }
    CHECK(t2[1].type == EnglishTaskType::kMeaning);  // stage1 -> meaning
    CHECK_EQ_STR(t2[0].status, "current");
    EnglishSnapshot d2 = e.View(base + 1);
    CHECK(d2.phase == EnglishPhase::kStudy);
    CHECK_EQ_INT(d2.total, 8);
    CHECK(CompleteAllCorrect(e, base + 1).phase == EnglishPhase::kDone);
    // Day 3：新词仍是 5（累计已学 10），到期复习=Day2 的新词（indices 5..7）。
    const std::vector<EnglishTaskSummary> t3 = e.TodayTasks(base + 2);
    CHECK_EQ_INT(t3.size(), 8);
    CHECK_EQ_INT(e.Progress(base + 2).learned_words, 10);
    CHECK(CompleteAllCorrect(e, base + 2).phase == EnglishPhase::kDone);
    // Day 4：最后 5 个新词；为 Day 5 的 stage2 cloze 做铺垫。
    CHECK(CompleteAllCorrect(e, base + 3).phase == EnglishPhase::kDone);
    CHECK_EQ_INT(e.Progress(base + 3).learned_words, 20);
    // Day 5：无新词；到期队列仍有 Day2 遗留的 stage1 复习（meaning），之后会出现
    // stage2 的 cloze。持续完成直到观察到 cloze，并验证其无泄露题干/选项。
    const EnglishSnapshot d5s = e.StartOrResume(base + 4);
    CHECK(d5s.phase == EnglishPhase::kQuiz);
    CHECK_EQ_INT(d5s.total, 3);
    CHECK(d5s.task.kind == EnglishTaskKind::kReview);
    bool saw_cloze = false;
    for (int offset = 4; offset < 40 && !saw_cloze; ++offset) {
        const int day = base + offset;
        EnglishSnapshot v = e.StartOrResume(day);
        for (int guard = 0; guard < 100; ++guard) {
            v = e.View(day);
            if (v.phase == EnglishPhase::kStudy) {
                CHECK(e.Advance(day));
                continue;
            }
            if (v.phase == EnglishPhase::kQuiz) {
                if (v.task.type == EnglishTaskType::kCloze) {
                    saw_cloze = true;
                    CHECK(v.task.kind == EnglishTaskKind::kReview);
                    CHECK(Contains(v.task.prompt, "____"));
                    CHECK(v.task.word.empty());
                    CHECK(v.task.example.empty());
                    CHECK(v.task.options.size() == 3);
                    CHECK(v.task.correct_index >= 0 && v.task.correct_index < 3);
                    CHECK_EQ_INT(v.total, 3);  // 20 词已全部引入，只剩复习位
                    break;
                }
                CHECK(e.SubmitAnswer(v.task.correct_index, day));
                continue;
            }
            if (v.phase == EnglishPhase::kFeedback) {
                CHECK(e.Advance(day));
                continue;
            }
            break;
        }
    }
    CHECK(saw_cloze);
}

void TestStreakAcrossDaysGapAndIdempotency() {
    if (!HasBank()) return;
    const int d1 = Day1();
    EnglishLearningEngine e;
    CHECK(CompleteAllCorrect(e, d1).checkin.streak == 1);
    CHECK_EQ_INT(e.Progress(d1).total_days, 1);
    // Day2 未完成前：昨天已打卡，展示仍为 1；今天完成后为 2。
    EnglishSnapshot before2 = e.StartOrResume(d1 + 1);
    CHECK(!before2.checkin.today_checked);
    CHECK_EQ_INT(before2.checkin.streak, 1);
    CHECK(CompleteAllCorrect(e, d1 + 1).checkin.streak == 2);
    CHECK_EQ_INT(e.Progress(d1 + 1).total_days, 2);
    // Day3：跳过（不完成任务）。昨天 Day2 已打卡 -> 展示 2，但今天未打卡。
    const EnglishProgress skipped = e.Progress(d1 + 2);
    CHECK(!skipped.today_checked);
    CHECK_EQ_INT(skipped.streak, 2);
    // Day4：昨天未打卡 -> 展示 0；完成后 streak 重置为 1，累计仍增加。
    const EnglishSnapshot before4 = e.StartOrResume(d1 + 3);
    CHECK(!before4.checkin.today_checked);
    CHECK_EQ_INT(before4.checkin.streak, 0);
    const EnglishSnapshot done4 = CompleteAllCorrect(e, d1 + 3);
    CHECK(done4.checkin.today_checked);
    CHECK_EQ_INT(done4.checkin.streak, 1);
    CHECK_EQ_INT(done4.checkin.total_days, 3);
    const std::string after_done4 = e.Serialize();
    CHECK(CompleteAllCorrect(e, d1 + 3).checkin.total_days == 3);  // 幂等
    CHECK_EQ_STR(e.Serialize(), after_done4);
}

void TestInvalidInputsAndDoneNoops() {
    if (!HasBank()) return;
    const int d = Day1();
    EnglishLearningEngine e;
    e.StartOrResume(d);
    CHECK(e.Advance(d));
    EnglishSnapshot q = e.View(d);
    CHECK(e.SubmitAnswer(q.task.correct_index, d));
    EnglishSnapshot f = e.View(d);
    CHECK(f.phase == EnglishPhase::kFeedback);
    const std::string before = e.Serialize();
    CHECK(!e.SubmitAnswer(0, d));
    CHECK(!e.SubmitAnswer(2, d));
    CHECK(!e.SubmitAnswer(-1, d));
    CHECK(!e.SubmitAnswer(3, d));
    CHECK_EQ_STR(e.Serialize(), before);
    CHECK(e.Advance(d));
    const EnglishSnapshot done = CompleteAllCorrect(e, d);
    CHECK(done.phase == EnglishPhase::kDone);
    const std::string done_before = e.Serialize();
    CHECK(!e.SubmitAnswer(0, d));
    CHECK(!e.Advance(d));
    CHECK_EQ_STR(e.Serialize(), done_before);
}

void TestSerializationRoundTripAndCorruption() {
    if (!HasBank()) return;
    const int d1 = Day1();
    EnglishLearningEngine e;
    e.StartOrResume(d1);
    CHECK(e.Advance(d1));
    EnglishSnapshot q = e.View(d1);
    CHECK(e.SubmitAnswer((q.task.correct_index + 1) % 3, d1));  // 制造 first_wrong/retry
    CHECK(e.Advance(d1));
    const std::string saved = e.Serialize();
    CHECK(saved.rfind("v1\n", 0) == 0);
    CHECK(saved.size() <= static_cast<size_t>(EnglishLearningEngine::kStateMaxBytes));
    EnglishLearningEngine restored;
    CHECK(restored.Deserialize(saved));
    CHECK_EQ_STR(restored.Serialize(), saved);
    const EnglishSnapshot a = e.View(d1);
    const EnglishSnapshot b = restored.View(d1);
    CHECK(a.phase == b.phase);
    CHECK_EQ_INT(a.index, b.index);
    CHECK_EQ_INT(a.total, b.total);
    CHECK_EQ_INT(a.completed, b.completed);
    CHECK_EQ_INT(a.task.correct_index, b.task.correct_index);
    CHECK_EQ_STR(a.task.prompt, b.task.prompt);
    CHECK(!b.checkin.today_checked);
    // 恢复后继续同日完成，行为一致。
    CHECK(CompleteAllCorrect(restored, d1).phase == EnglishPhase::kDone);
    CHECK(restored.Progress(d1).today_checked);

    const char* bad_states[] = {"", "garbage", "v1", "v1\ng 9\n", "v2\ng 3\nci -1 0 0\ns -1 -1\n",
                                "v1\ng 3\npg 0\nci -1 0 0\ns -1 -1\np 999 1 0 1 0\n",
                                "v1\ng 3\npg 0\nci -1 0 0\ns -1 -1\nbogus 1\n"};
    for (const char* bad : bad_states) {
        EnglishLearningEngine x;
        x.StartOrResume(d1);
        CHECK(x.Advance(d1));  // 先有状态
        CHECK(!x.Deserialize(bad));
        const EnglishProgress p = x.Progress(d1);
        CHECK_EQ_INT(p.grade, 3);
        CHECK(!p.today_checked);
        CHECK_EQ_INT(p.total_days, 0);
        CHECK_EQ_INT(p.today_total, 5);
        CHECK_EQ_INT(p.today_completed, 0);
    }
}

void TestGradeScopeAndSwitching() {
    if (!HasBank()) return;
    const int base = Day1();
    EnglishLearningEngine e;
    // Day1 grade3 完成 5 新词。
    CHECK(CompleteAllCorrect(e, base).phase == EnglishPhase::kDone);
    const int d2 = base + 1;
    // Day2 未打卡时切到 4 年级：计划只含 4 年级新词；3 年级进度保留。
    CHECK(e.SetGrade(4, d2));
    EnglishSnapshot s2 = e.StartOrResume(d2);
    CHECK(s2.phase == EnglishPhase::kStudy);
    CHECK_EQ_INT(s2.grade, 4);
    CHECK_EQ_INT(s2.total, 5);
    CHECK_EQ_STR(s2.task.word, EnglishLearningEngine::Words()[20].word);
    CHECK_EQ_INT(s2.learned_words, 0);
    CHECK_EQ_INT(s2.grade_words, 20);
    CHECK(!s2.checkin.today_checked);
    CHECK(!e.SetGrade(2, d2));
    CHECK(!e.SetGrade(7, d2));
    CHECK_EQ_INT(e.Progress(d2).grade, 4);
    CHECK(CompleteAllCorrect(e, d2).phase == EnglishPhase::kDone);
    // Day2 已打卡后切回 3 年级：今天保持 4 年级 done；新年级次日生效。
    CHECK(e.SetGrade(3, d2));
    const EnglishSnapshot same_day = e.View(d2);
    CHECK(same_day.phase == EnglishPhase::kDone);
    CHECK_EQ_INT(same_day.grade, 4);
    CHECK(same_day.checkin.today_checked);
    CHECK_EQ_INT(e.Progress(d2).total_days, 2);
    // Day3 生效为 3 年级：Day1 的 5 个词仍到期复习（3 个占用复习位），加 5 个新词。
    const int d3 = base + 2;
    EnglishSnapshot s3 = e.StartOrResume(d3);
    CHECK_EQ_INT(s3.grade, 3);
    CHECK_EQ_INT(s3.total, 8);
    CHECK_EQ_INT(s3.learned_words, 5);
    const std::vector<EnglishTaskSummary> t3 = e.TodayTasks(d3);
    CHECK_EQ_INT(t3.size(), 8);
    CHECK(t3[1].kind == EnglishTaskKind::kReview);
    // 切回 4 年级（Day3 尚未打卡）会立即重建当天会话，但 4 年级已学 5 词保留。
    CHECK(e.SetGrade(4, d3));
    EnglishSnapshot s3b = e.StartOrResume(d3);
    CHECK_EQ_INT(s3b.grade, 4);
    CHECK_EQ_INT(s3b.learned_words, 5);
    CHECK_EQ_INT(s3b.total, 8);  // 4 年级 Day2 的 5 个词到期 + 5 个新词
}

void TestLearnedMasteredAndNoTasksAndSpeakLeak() {
    if (!HasBank()) return;
    const int base = Day1();
    EnglishLearningEngine e;
    bool saw_cloze = false, saw_spelling = false, saw_meaning = false, saw_no_tasks = false;
    for (int offset = 0; offset < 365; ++offset) {
        const int day = base + offset;
        EnglishSnapshot v = e.StartOrResume(day);
        if (v.phase == EnglishPhase::kNoTasks) {
            saw_no_tasks = true;
            CHECK_EQ_INT(v.total, 0);
            CHECK(!v.checkin.today_checked);
            CHECK_EQ_INT(v.checkin.total_days, e.Progress(day).total_days);
            const std::string before = e.Serialize();
            CHECK(!e.Advance(day));
            CHECK(!e.SubmitAnswer(0, day));
            CHECK_EQ_STR(e.Serialize(), before);
            continue;
        }
        for (int guard = 0; guard < 500; ++guard) {
            v = e.View(day);
            if (v.phase == EnglishPhase::kStudy) {
                // 新词卡：完整可展示；不泄露是相对 quiz 而言。
                CHECK(!v.task.word.empty());
                CHECK(!v.task.meaning.empty());
                CHECK(!v.task.example.empty());
                CHECK(e.Advance(day));
                continue;
            }
            if (v.phase == EnglishPhase::kQuiz) {
                CHECK(v.task.options.size() == 3);
                CHECK(v.task.correct_index >= 0 && v.task.correct_index < 3);
                const std::string correct_text = v.task.options[v.task.correct_index];
                if (v.task.type == EnglishTaskType::kMeaning) {
                    saw_meaning = true;
                    CHECK(!v.task.word.empty());
                    CHECK(v.task.meaning.empty());
                    CHECK(v.task.example.empty());
                    CHECK(Contains(v.task.speak_text, v.task.word));
                    CHECK(!Contains(v.task.speak_text, correct_text));
                } else if (v.task.type == EnglishTaskType::kCloze) {
                    saw_cloze = true;
                    CHECK(v.task.word.empty());
                    CHECK(v.task.meaning.empty());
                    CHECK(v.task.example.empty());
                    CHECK(Contains(v.task.prompt, "____"));
                    CHECK(!Contains(v.task.prompt, " " + correct_text + " "));
                    CHECK(!ContainsCI(v.task.speak_text, correct_text));
                } else {
                    saw_spelling = true;
                    CHECK(v.task.word.empty());
                    CHECK(v.task.meaning.empty());
                    CHECK(v.task.example.empty());
                    CHECK(!v.task.prompt.empty());
                    CHECK(v.task.options.size() == 3);
                    for (const auto& opt : v.task.options) {
                        CHECK(!ContainsCI(v.task.speak_text, opt));
                    }
                }
                CHECK(e.SubmitAnswer(v.task.correct_index, day));
                continue;
            }
            if (v.phase == EnglishPhase::kFeedback) {
                CHECK(!v.task.word.empty());
                CHECK(!v.task.meaning.empty());
                CHECK(!v.task.example.empty());
                CHECK(Contains(v.task.speak_text, v.task.word));
                CHECK(e.Advance(day));
                continue;
            }
            break;
        }
        CHECK(v.phase == EnglishPhase::kDone);
        CHECK(e.Progress(day).today_checked);
    }
    CHECK(saw_meaning);
    CHECK(saw_cloze);
    CHECK(saw_spelling);
    CHECK(saw_no_tasks);
    // 已巩固词数口径：stage>=4 至少出现一个；不会超过 20。
    const int last_day = base + 364;
    const EnglishProgress p = e.Progress(last_day);
    CHECK(p.learned_words == 20);
    CHECK(p.mastered_words >= 1 && p.mastered_words <= 20);
    CHECK_EQ_INT(p.grade_words, 20);
}

void TestAllGradesSerializeWithinBudget() {
    if (!HasBank()) return;
    const int base = Day1();
    EnglishLearningEngine e;
    for (int g = 3; g <= 6; ++g) {
        for (int i = 0; i < 4; ++i) {
            const int day = base + (g - 3) * 4 + i;
            CHECK(e.SetGrade(g, day));
            CHECK(CompleteAllCorrect(e, day).phase == EnglishPhase::kDone);
        }
    }
    const EnglishProgress p = e.Progress(base + 15);
    CHECK_EQ_INT(p.learned_words, 20);
    for (int g = 3; g <= 6; ++g) {
        CHECK(e.SetGrade(g, base + 15));  // 当天已打卡 -> 仅记录 pending，但下面只测长度
    }
    const std::string s = e.Serialize();
    CHECK(s.size() <= static_cast<size_t>(EnglishLearningEngine::kStateMaxBytes));
    CHECK(s.rfind("v1\n", 0) == 0);
    EnglishLearningEngine r;
    CHECK(r.Deserialize(s));
    CHECK_EQ_STR(r.Serialize(), s);
}

void TestToolOpenTodayAndTimeGuards() {
    if (!HasBank()) return;
    const int d = Day1();
    int nav = 0;
    bool synced = true;
    EnglishLearningEngine e;
    EnglishToolService svc(&e, [&] { return d; }, [&] { return synced; }, [&] { ++nav; });

    const std::string open = svc.Open();
    CHECK(open.size() <= 1400);
    CHECK(open.find('\n') == std::string::npos);
    bool b = false;
    int n = -1;
    std::string s;
    CHECK(JsonBool(open, "ok", &b) && b);
    CHECK(JsonBool(open, "opened", &b) && b);
    CHECK(JsonString(open, "page", &s) && s == "english");
    CHECK(JsonString(open, "phase", &s) && s == "study");
    CHECK(JsonString(open, "date", &s) && s == "2026-12-28");
    CHECK(JsonInt(open, "grade", &n) && n == 3);
    CHECK(JsonInt(open, "index", &n) && n == 1);
    CHECK(JsonInt(open, "total", &n) && n == 5);
    CHECK(JsonInt(open, "completed", &n) && n == 0);
    CHECK(open.find("\"phonetic\"") == std::string::npos);
    CHECK_EQ_INT(nav, 1);
    const std::string task = TaskObject(open);
    CHECK(!task.empty());
    CHECK(JsonString(task, "word", &s) && s == "apple");
    CHECK(JsonString(task, "prompt", &s) && s == "apple");
    CHECK(JsonInt(task, "selected", &n) && n == -1);
    CHECK(JsonInt(task, "answer", &n) && n == -1);
    CHECK(JsonBool(task, "correct", &b) && !b);
    CHECK(task.find("\"options\":[]") != std::string::npos);
    CHECK(JsonString(task, "speak_text", &s) && Contains(s, "apple") && Contains(s, "苹果"));
    CHECK(JsonBool(open, "today_checked", &b) && !b);
    CHECK(JsonInt(open, "streak", &n) && n == 0);
    CHECK(JsonInt(open, "total_days", &n) && n == 0);
    CHECK(JsonBool(open, "just_completed", &b) && !b);

    const std::string today = svc.Today();
    CHECK(today.size() <= 1400);
    CHECK(JsonBool(today, "ok", &b) && b);
    CHECK(JsonBool(today, "opened", &b) && !b);
    CHECK(JsonString(today, "phase", &s) && s == "study");
    const std::string tasks = TasksArray(today);
    CHECK(Contains(tasks, "\"position\":1"));
    CHECK(Contains(tasks, "\"type\":\"meaning\""));
    CHECK(Contains(tasks, "\"kind\":\"new\""));
    CHECK(Contains(tasks, "\"status\":\"current\""));
    CHECK(Contains(tasks, "\"position\":5"));
    CHECK(tasks.find("word") == std::string::npos);
    CHECK(tasks.find("apple") == std::string::npos);
    CHECK_EQ_INT(nav, 1);

    const std::string before_read = e.Serialize();
    const std::string progress = svc.Progress();
    CHECK(JsonBool(progress, "ok", &b) && b);
    CHECK(JsonString(progress, "phase", &s) && s == "study");
    CHECK(JsonInt(progress, "today_total", &n) && n == 5);
    CHECK(JsonInt(progress, "today_completed", &n) && n == 0);
    CHECK(JsonInt(progress, "learned_words", &n) && n == 0);
    CHECK(JsonInt(progress, "grade_words", &n) && n == 20);
    CHECK(JsonBool(progress, "today_checked", &b) && !b);
    CHECK(JsonInt(progress, "streak", &n) && n == 0);
    CHECK(JsonInt(progress, "total_days", &n) && n == 0);
    CHECK_EQ_INT(nav, 1);
    // View/Today/Progress 不改变持久化状态（计划已在内存生成，序列化应一致）。
    CHECK_EQ_STR(e.Serialize(), before_read);

    // 时间未同步：全部拒绝，零导航/零状态变化。
    synced = false;
    const std::string before_time = e.Serialize();
    const std::string errs[5] = {svc.Open(), svc.Today(), svc.Answer("1"), svc.Next(),
                                  svc.Progress()};
    for (const auto& err : errs) {
        CHECK(JsonBool(err, "ok", &b) && !b);
        CHECK(JsonString(err, "error", &s) && s == "time_not_synced");
    }
    CHECK_EQ_INT(nav, 1);
    CHECK_EQ_STR(e.Serialize(), before_time);
    synced = true;

    // 无效日期同样拒绝。
    int bad_day = -1000000000;
    int nav_bad = 0;
    EnglishToolService bad_svc(&e, [&] { return bad_day; }, [&] { return true; },
                               [&] { ++nav_bad; });
    const std::string bad = bad_svc.Open();
    CHECK(JsonBool(bad, "ok", &b) && !b);
    CHECK(JsonString(bad, "error", &s) && s == "time_not_synced");
    CHECK_EQ_INT(nav_bad, 0);

    // store 为空：service_unavailable，零导航。
    EnglishToolService null_svc(nullptr, [&] { return d; }, [&] { return true; },
                                [&] { ++nav_bad; });
    const std::string null_open = null_svc.Open();
    CHECK(JsonBool(null_open, "ok", &b) && !b);
    CHECK(JsonString(null_open, "error", &s) && s == "service_unavailable");
    CHECK_EQ_INT(nav_bad, 0);
}

void TestToolQuizFlowAndCheckin() {
    if (!HasBank()) return;
    const int d = Day1();
    int nav = 0;
    EnglishLearningEngine e;
    EnglishToolService svc(&e, [&] { return d; }, [&] { return true; }, [&] { ++nav; });
    bool b = false;
    int n = -1;
    std::string s;

    const std::string open = svc.Open();
    CHECK(JsonBool(open, "ok", &b) && b);
    CHECK_EQ_INT(nav, 1);
    const std::string q = svc.Next();  // study -> quiz
    CHECK(q.size() <= 1400);
    CHECK(JsonBool(q, "ok", &b) && b);
    CHECK(JsonString(q, "phase", &s) && s == "quiz");
    CHECK(JsonInt(q, "index", &n) && n == 1);
    CHECK(JsonInt(q, "total", &n) && n == 5);
    CHECK(JsonInt(q, "completed", &n) && n == 0);
    const std::string qtask = TaskObject(q);
    CHECK(JsonInt(qtask, "selected", &n) && n == 0);
    CHECK(JsonInt(qtask, "answer", &n) && n == -1);
    CHECK(Contains(qtask, "\"options\":[\""));
    CHECK(Contains(qtask, "\"speak_text\":\""));
    const EnglishSnapshot qv = e.View(d);
    CHECK(qv.phase == EnglishPhase::kQuiz);
    const int ci = qv.task.correct_index;
    CHECK(ci >= 0 && ci < 3);
    CHECK(qtask.find("phonetic") == std::string::npos);

    // quiz 阶段 next 必须拒绝且不变。
    const std::string before_ready = e.Serialize();
    const std::string not_ready = svc.Next();
    CHECK(JsonBool(not_ready, "ok", &b) && !b);
    CHECK(JsonString(not_ready, "error", &s) && s == "not_ready");
    CHECK_EQ_STR(e.Serialize(), before_ready);
    CHECK_EQ_INT(nav, 1);

    // 1) 数字答案：先答错，确认不打卡、追加 retry、进入反馈。
    const int wrong = (ci + 1) % 3;
    const std::string ans_wrong = svc.Answer(std::to_string(wrong + 1));
    CHECK(ans_wrong.size() <= 1400);
    CHECK(JsonBool(ans_wrong, "ok", &b) && b);
    CHECK(JsonString(ans_wrong, "phase", &s) && s == "feedback");
    CHECK(JsonInt(ans_wrong, "total", &n) && n == 6);
    CHECK(JsonInt(ans_wrong, "completed", &n) && n == 0);
    const std::string ftask = TaskObject(ans_wrong);
    CHECK(JsonBool(ftask, "correct", &b) && !b);
    CHECK(JsonInt(ftask, "selected", &n) && n == wrong);
    CHECK(JsonInt(ftask, "answer", &n) && n == ci);
    CHECK(JsonString(ans_wrong, "title", &s) && s == "再想一想");
    CHECK(JsonBool(ans_wrong, "today_checked", &b) && !b);
    CHECK(JsonBool(ans_wrong, "just_completed", &b) && !b);
    CHECK_EQ_INT(nav, 1);

    // 重复提交：already_answered，状态/导航不变。
    const std::string before_dup = e.Serialize();
    const std::string dup = svc.Answer("1");
    CHECK(JsonBool(dup, "ok", &b) && !b);
    CHECK(JsonString(dup, "error", &s) && s == "already_answered");
    CHECK_EQ_STR(e.Serialize(), before_dup);
    CHECK_EQ_INT(nav, 1);

    // 2) 反馈后 next -> 第 2 题 study -> next -> 第 2 题 quiz；小写字母答案正确。
    const std::string next1 = svc.Next();
    CHECK(JsonString(next1, "phase", &s) && s == "study");
    CHECK(JsonInt(next1, "index", &n) && n == 2);
    CHECK(JsonInt(next1, "total", &n) && n == 6);
    CHECK(JsonInt(next1, "completed", &n) && n == 1);
    CHECK(JsonBool(next1, "today_checked", &b) && !b);
    const std::string q2 = svc.Next();
    CHECK(JsonString(q2, "phase", &s) && s == "quiz");
    const int ci2 = e.View(d).task.correct_index;
    const std::string ans2 = svc.Answer(std::string(1, static_cast<char>('a' + ci2)));
    CHECK(JsonString(ans2, "phase", &s) && s == "feedback");
    CHECK(JsonBool(TaskObject(ans2), "correct", &b) && b);

    // 3) 下一题用选项原文（中文）作答正确。
    const std::string s3 = svc.Next();  // 第 3 题 study
    CHECK(JsonString(s3, "phase", &s) && s == "study");
    const std::string q3 = svc.Next();  // 第 3 题 quiz
    CHECK(JsonString(q3, "phase", &s) && s == "quiz");
    const EnglishSnapshot v3 = e.View(d);
    const std::string text3 = v3.task.options[v3.task.correct_index];
    const std::string ans3 = svc.Answer(text3);
    CHECK(JsonString(ans3, "phase", &s) && s == "feedback");
    CHECK(JsonBool(TaskObject(ans3), "correct", &b) && b);

    // 4) 继续走完剩余任务（含末尾 cloze retry，用大写原文验证大小写不敏感）。
    bool saw_retry = false;
    std::string last;
    for (int guard = 0; guard < 80; ++guard) {
        const EnglishSnapshot v = e.View(d);
        if (v.phase == EnglishPhase::kDone) break;
        if (v.phase == EnglishPhase::kStudy) {
            last = svc.Next();
            CHECK(JsonString(last, "phase", &s) && s == "quiz");
        } else if (v.phase == EnglishPhase::kQuiz) {
            const int c = v.task.correct_index;
            if (v.task.kind == EnglishTaskKind::kRetry) {
                saw_retry = true;
                CHECK(v.task.type == EnglishTaskType::kCloze);
                // last 是进入 retry quiz 的 Next 输出：检查 quiz JSON 不泄露答案。
                CHECK(JsonString(last, "phase", &s) && s == "quiz");
                const std::string rtask = TaskObject(last);
                CHECK(rtask.find("\"word\":\"\"") != std::string::npos);
                CHECK(rtask.find("\"example\":\"\"") != std::string::npos);
                std::string speak;
                CHECK(JsonString(rtask, "speak_text", &speak));
                CHECK(!ContainsCI(speak, v.task.options[c]));
                CHECK(Contains(rtask, "____"));
                CHECK(last.size() <= 1400);
                last = svc.Answer(UpperAscii(v.task.options[c]));
                CHECK(JsonString(last, "phase", &s) && s == "feedback");
                CHECK(JsonBool(TaskObject(last), "correct", &b) && b);
                CHECK(TaskObject(last).find("\"word\":\"\"") == std::string::npos);
                CHECK(last.size() <= 1400);
            } else {
                last = svc.Answer(std::to_string(c + 1));
                CHECK(JsonString(last, "phase", &s) && s == "feedback");
                CHECK(JsonBool(TaskObject(last), "correct", &b) && b);
            }
        } else if (v.phase == EnglishPhase::kFeedback) {
            last = svc.Next();
            if (e.View(d).phase == EnglishPhase::kDone) break;
        } else {
            break;
        }
    }
    CHECK(saw_retry);
    const EnglishSnapshot done_v = e.View(d);
    CHECK(done_v.phase == EnglishPhase::kDone);
    CHECK(JsonString(last, "phase", &s) && s == "done");
    CHECK(JsonBool(last, "today_checked", &b) && b);
    CHECK(JsonBool(last, "just_completed", &b) && b);
    CHECK(JsonInt(last, "total", &n) && n == 6);
    CHECK(JsonInt(last, "completed", &n) && n == 6);
    CHECK(JsonInt(last, "index", &n) && n == 0);
    CHECK(JsonInt(last, "streak", &n) && n == 1);
    CHECK(JsonInt(last, "total_days", &n) && n == 1);
    CHECK(last.size() <= 1400);

    // next 在 done 幂等：ok=true、just_completed=false、不重复打卡。
    const std::string done_ser = e.Serialize();
    const std::string done_next = svc.Next();
    CHECK(JsonBool(done_next, "ok", &b) && b);
    CHECK(JsonString(done_next, "phase", &s) && s == "done");
    CHECK(JsonBool(done_next, "just_completed", &b) && !b);
    CHECK(JsonBool(done_next, "today_checked", &b) && b);
    CHECK(JsonInt(done_next, "total_days", &n) && n == 1);
    CHECK_EQ_STR(e.Serialize(), done_ser);
    CHECK_EQ_INT(nav, 1);
    // done 后 answer -> not_in_quiz 且不变。
    const std::string done_ans = svc.Answer("1");
    CHECK(JsonBool(done_ans, "ok", &b) && !b);
    CHECK(JsonString(done_ans, "error", &s) && s == "not_in_quiz");
    CHECK_EQ_STR(e.Serialize(), done_ser);

    // progress/today 与 store 一致且不含单词。
    const std::string progress = svc.Progress();
    CHECK(JsonBool(progress, "today_checked", &b) && b);
    CHECK(JsonInt(progress, "streak", &n) && n == 1);
    CHECK(JsonInt(progress, "total_days", &n) && n == 1);
    CHECK(JsonInt(progress, "today_total", &n) && n == 6);
    CHECK(JsonInt(progress, "today_completed", &n) && n == 6);
    CHECK(JsonInt(progress, "learned_words", &n) && n == 5);
    CHECK(JsonInt(progress, "mastered_words", &n) && n == 0);
    CHECK(JsonInt(progress, "grade_words", &n) && n == 20);
    const std::string today = svc.Today();
    const std::string tasks = TasksArray(today);
    CHECK(tasks.find("word") == std::string::npos);
    CHECK(Contains(tasks, "\"status\":\"done\""));
    CHECK_EQ_INT(nav, 1);

    // 再次 open：opened=true、导航 +1、仍 done、不重复打卡。
    const std::string open2 = svc.Open();
    CHECK(JsonBool(open2, "opened", &b) && b);
    CHECK(JsonString(open2, "phase", &s) && s == "done");
    CHECK(JsonBool(open2, "today_checked", &b) && b);
    CHECK(JsonBool(open2, "just_completed", &b) && !b);
    CHECK(JsonInt(open2, "total_days", &n) && n == 1);
    CHECK_EQ_INT(nav, 2);
}

void TestToolProgressNoTasksAndSerial() {
    if (!HasBank()) return;
    const int d = Day1();
    bool b = false;
    int n = -1;
    std::string s;

    // progress 在完整一天后的字段。
    {
        EnglishLearningEngine e;
        CHECK(CompleteAllCorrect(e, d).phase == EnglishPhase::kDone);
        int nav = 0;
        EnglishToolService svc(&e, [&] { return d; }, [&] { return true; }, [&] { ++nav; });
        const std::string p = svc.Progress();
        CHECK(p.size() <= 1400);
        CHECK(p.find('\n') == std::string::npos);
        CHECK(JsonBool(p, "ok", &b) && b);
        CHECK(JsonString(p, "phase", &s) && s == "done");
        CHECK(JsonString(p, "date", &s) && s == "2026-12-28");
        CHECK(JsonInt(p, "grade", &n) && n == 3);
        CHECK(JsonBool(p, "today_checked", &b) && b);
        CHECK(JsonInt(p, "streak", &n) && n == 1);
        CHECK(JsonInt(p, "total_days", &n) && n == 1);
        CHECK(JsonInt(p, "today_total", &n) && n == 5);
        CHECK(JsonInt(p, "today_completed", &n) && n == 5);
        CHECK(JsonInt(p, "learned_words", &n) && n == 5);
        CHECK(JsonInt(p, "mastered_words", &n) && n == 0);
        CHECK(JsonInt(p, "grade_words", &n) && n == 20);
        CHECK_EQ_INT(nav, 0);
    }

    // 找到一个 no_tasks 日：Next 幂等成功；Answer 拒绝；不打卡。
    {
        EnglishLearningEngine e;
        int no_task_day = -1;
        for (int offset = 0; offset < 365; ++offset) {
            const EnglishSnapshot v = CompleteAllCorrect(e, d + offset);
            if (v.phase == EnglishPhase::kNoTasks) {
                no_task_day = d + offset;
                break;
            }
        }
        CHECK(no_task_day > 0);
        if (no_task_day > 0) {
            int nav = 0;
            EnglishToolService svc(&e, [&] { return no_task_day; }, [&] { return true; },
                                   [&] { ++nav; });
            const std::string before = e.Serialize();
            const std::string next = svc.Next();
            CHECK(JsonBool(next, "ok", &b) && b);
            CHECK(JsonString(next, "phase", &s) && s == "no_tasks");
            CHECK(JsonBool(next, "just_completed", &b) && !b);
            CHECK(JsonBool(next, "today_checked", &b) && !b);
            CHECK_EQ_STR(e.Serialize(), before);
            CHECK_EQ_INT(nav, 0);
            const std::string ans = svc.Answer("1");
            CHECK(JsonBool(ans, "ok", &b) && !b);
            CHECK(JsonString(ans, "error", &s) && s == "not_in_quiz");
            const std::string today = svc.Today();
            CHECK(TasksArray(today).empty());
            const std::string p = svc.Progress();
            CHECK(JsonInt(p, "today_total", &n) && n == 0);
            CHECK(JsonBool(p, "today_checked", &b) && !b);
        }
    }

    // 串口等价命令 + 本地 grade/reset（不暴露为 MCP 工具）。
    {
        EnglishLearningEngine e;
        int nav = 0;
        EnglishToolService svc(&e, [&] { return d; }, [&] { return true; }, [&] { ++nav; });
        for (const char* name : EnglishToolService::kToolNames) {
            CHECK(std::string(name).rfind("self.english.", 0) == 0);
            CHECK(std::string(name).find("grade") == std::string::npos);
            CHECK(std::string(name).find("reset") == std::string::npos);
            CHECK(std::string(name).find("clear") == std::string::npos);
        }
        CHECK_EQ_INT(sizeof(EnglishToolService::kToolNames) / sizeof(const char*), 5);
        const std::string today0 = svc.SerialCommand("  ");
        CHECK(JsonString(today0, "phase", &s) && s == "study");
        const std::string grade = svc.SerialCommand("grade 4");
        CHECK(JsonBool(grade, "ok", &b) && b);
        CHECK(JsonInt(grade, "grade", &n) && n == 4);
        CHECK_EQ_INT(e.Progress(d).grade, 4);
        const std::string before_bad = e.Serialize();
        const std::string bad_grade = svc.SerialCommand("grade 9");
        CHECK(JsonBool(bad_grade, "ok", &b) && !b);
        CHECK(JsonString(bad_grade, "error", &s) && s == "invalid_grade");
        const std::string bad_grade2 = svc.SerialCommand("grade abc");
        CHECK(JsonBool(bad_grade2, "ok", &b) && !b);
        CHECK(JsonString(bad_grade2, "error", &s) && s == "invalid_grade");
        CHECK_EQ_STR(e.Serialize(), before_bad);
        const std::string open = svc.SerialCommand("open");
        CHECK(JsonBool(open, "opened", &b) && b);
        CHECK_EQ_INT(nav, 1);
        const std::string next = svc.SerialCommand("next");
        CHECK(JsonString(next, "phase", &s) && s == "quiz");
        const int ci = e.View(d).task.correct_index;
        const std::string ans = svc.SerialCommand("answer " + std::to_string(ci + 1));
        CHECK(JsonString(ans, "phase", &s) && s == "feedback");
        CHECK(JsonBool(TaskObject(ans), "correct", &b) && b);
        const std::string prog = svc.SerialCommand("progress");
        CHECK(JsonInt(prog, "learned_words", &n) && n == 1);
        const std::string reset = svc.SerialCommand("reset");
        CHECK(JsonBool(reset, "ok", &b) && b);
        CHECK(JsonBool(reset, "reset", &b) && b);
        const EnglishProgress after = e.Progress(d);
        CHECK_EQ_INT(after.grade, 3);
        CHECK_EQ_INT(after.learned_words, 0);
        CHECK_EQ_INT(after.total_days, 0);
        const std::string unknown = svc.SerialCommand("bogus");
        CHECK(JsonBool(unknown, "ok", &b) && !b);
        CHECK(JsonString(unknown, "error", &s) && s == "unknown_command");
    }
}

}  // namespace

int main() {
    TestBankAndDateHelpers();
    TestInitialPlanStudyAndQuiz();
    TestCorrectFlowCheckinAndSameDayIdempotent();
    TestWrongOnceThenRetryCorrect();
    TestWrongTwiceNoInfiniteRetry();
    TestRetryUnfinishedAcrossDay();
    TestPlanInterleavingSpacingAndTypes();
    TestStreakAcrossDaysGapAndIdempotency();
    TestInvalidInputsAndDoneNoops();
    TestSerializationRoundTripAndCorruption();
    TestGradeScopeAndSwitching();
    TestLearnedMasteredAndNoTasksAndSpeakLeak();
    TestAllGradesSerializeWithinBudget();
    TestToolOpenTodayAndTimeGuards();
    TestToolQuizFlowAndCheckin();
    TestToolProgressNoTasksAndSerial();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
