// 英语打卡工具语义层（M2）。契约见 docs/contracts/M2-english-mcp.md。
// 纯标准库：设备 MCP/串口适配只做参数转发；JSON 防泄露、错误码与导航回调全在这里。
#include "ui/apps/english_tools.h"

#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace rlcd_ui {
namespace {

std::string ErrorJson(const char* code, const std::string& message) {
    auto esc = [](const std::string& in) {
        std::string out;
        out.reserve(in.size() + 8);
        for (char c : in) {
            switch (c) {
                case '"':
                    out += "\\\"";
                    break;
                case '\\':
                    out += "\\\\";
                    break;
                case '\n':
                    out += "\\n";
                    break;
                case '\r':
                    out += "\\r";
                    break;
                case '\t':
                    out += "\\t";
                    break;
                default:
                    out += c;
                    break;
            }
        }
        return out;
    };
    return std::string("{\"ok\":false,\"error\":\"") + esc(code) + "\",\"message\":\"" +
           esc(message) + "\"}";
}

std::string JsonEscape(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (char c : in) {
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                out += c;
                break;
        }
    }
    return out;
}

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::string Trim(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && IsSpace(s[b])) ++b;
    while (e > b && IsSpace(s[e - 1])) --e;
    return s.substr(b, e - b);
}

std::string LowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool ParseIntStrict(const std::string& raw, int* out) {
    if (raw.empty()) return false;
    size_t i = 0;
    bool neg = false;
    if (raw[0] == '-') {
        neg = true;
        i = 1;
    }
    if (i >= raw.size()) return false;
    long long v = 0;
    for (; i < raw.size(); ++i) {
        if (raw[i] < '0' || raw[i] > '9') return false;
        v = v * 10 + (raw[i] - '0');
        if (v > 100000000LL) return false;
    }
    if (neg) v = -v;
    if (v < -2147483648LL || v > 2147483647LL) return false;
    *out = static_cast<int>(v);
    return true;
}

bool ResolveAnswerIndex(const EnglishSnapshot& v, const std::string& raw, int* out) {
    const std::string t = Trim(raw);
    if (t.empty()) return false;
    if (t.size() == 1) {
        const char c = t[0];
        if (c >= '1' && c <= '3') {
            *out = c - '1';
            return true;
        }
        const char lc = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        if (lc >= 'a' && lc <= 'c') {
            *out = lc - 'a';
            return true;
        }
    }
    if (v.task.options.size() != 3) return false;
    const std::string lower_t = LowerAscii(t);
    for (int i = 0; i < 3; ++i) {
        if (t == v.task.options[static_cast<size_t>(i)]) {
            *out = i;
            return true;
        }
        if (lower_t == LowerAscii(v.task.options[static_cast<size_t>(i)])) {
            *out = i;
            return true;
        }
    }
    return false;
}

}  // namespace

EnglishToolService::EnglishToolService(EnglishStore* store, DayFn day_fn, SyncedFn synced_fn,
                                       OpenPageFn open_page_fn)
    : store_(store), day_fn_(std::move(day_fn)), synced_fn_(std::move(synced_fn)),
      open_page_fn_(std::move(open_page_fn)) {}

bool EnglishToolService::PrepareDay(int* day, std::string* error_json) const {
    if (day == nullptr || error_json == nullptr) return false;
    if (store_ == nullptr) {
        *error_json = ErrorJson("service_unavailable", "英语学习服务不可用");
        return false;
    }
    if (!synced_fn_ || !synced_fn_()) {
        *error_json = ErrorJson("time_not_synced", "设备时间未同步，请稍后再试");
        return false;
    }
    if (!day_fn_) {
        *error_json = ErrorJson("time_not_synced", "设备时间未同步，请稍后再试");
        return false;
    }
    const int d = day_fn_();
    if (d <= -1000000) {
        *error_json = ErrorJson("time_not_synced", "设备时间未同步，请稍后再试");
        return false;
    }
    *day = d;
    error_json->clear();
    return true;
}

std::string EnglishToolService::SnapshotJson(const EnglishSnapshot& s, bool opened,
                                             bool include_tasks, bool just_completed) const {
    std::string out;
    out.reserve(640);
    out += "{\"ok\":true,\"page\":\"english\",\"opened\":";
    out += opened ? "true" : "false";
    out += ",\"phase\":\"";
    out += EnglishLearningEngine::PhaseName(s.phase);
    out += "\",\"grade\":";
    out += std::to_string(s.grade);
    out += ",\"date\":\"";
    out += EnglishLearningEngine::FormatDate(s.day_number);
    out += "\",\"index\":";
    out += std::to_string(s.index);
    out += ",\"total\":";
    out += std::to_string(s.total);
    out += ",\"completed\":";
    out += std::to_string(s.completed);
    out += ",\"task\":";
    if (s.has_task) {
        const auto& t = s.task;
        out += "{\"position\":";
        out += std::to_string(t.position);
        out += ",\"type\":\"";
        out += EnglishLearningEngine::TaskTypeName(t.type);
        out += "\",\"kind\":\"";
        out += EnglishLearningEngine::TaskKindName(t.kind);
        out += "\",\"word\":\"";
        out += JsonEscape(t.word);
        out += "\",\"meaning\":\"";
        out += JsonEscape(t.meaning);
        out += "\",\"example\":\"";
        out += JsonEscape(t.example);
        out += "\",\"prompt\":\"";
        out += JsonEscape(t.prompt);
        out += "\",\"options\":[";
        for (size_t i = 0; i < t.options.size(); ++i) {
            if (i > 0) out += ",";
            out += "\"";
            out += JsonEscape(t.options[i]);
            out += "\"";
        }
        out += "],\"selected\":";
        out += std::to_string(t.selected);
        out += ",\"answer\":";
        out += s.phase == EnglishPhase::kFeedback ? std::to_string(t.correct_index) : "-1";
        out += ",\"correct\":";
        out += (s.phase == EnglishPhase::kFeedback && t.correct) ? "true" : "false";
        out += ",\"speak_text\":\"";
        out += JsonEscape(t.speak_text);
        out += "\",\"retry\":";
        out += t.retry ? "true" : "false";
        out += "}";
    } else {
        out += "{}";
    }
    out += ",\"feedback\":{\"title\":\"";
    out += JsonEscape(s.feedback.title);
    out += "\",\"detail\":\"";
    out += JsonEscape(s.feedback.detail);
    out += "\"},\"checkin\":{\"today_checked\":";
    out += s.checkin.today_checked ? "true" : "false";
    out += ",\"streak\":";
    out += std::to_string(s.checkin.streak);
    out += ",\"total_days\":";
    out += std::to_string(s.checkin.total_days);
    out += ",\"just_completed\":";
    out += just_completed ? "true" : "false";
    out += "},\"tasks\":[";
    if (include_tasks) {
        const std::vector<EnglishTaskSummary> tasks = store_->TodayTasks(s.day_number);
        for (size_t i = 0; i < tasks.size(); ++i) {
            if (i > 0) out += ",";
            const auto& t = tasks[i];
            out += "{\"position\":";
            out += std::to_string(t.position);
            out += ",\"type\":\"";
            out += EnglishLearningEngine::TaskTypeName(t.type);
            out += "\",\"kind\":\"";
            out += EnglishLearningEngine::TaskKindName(t.kind);
            out += "\",\"status\":\"";
            out += JsonEscape(t.status);
            out += "\"}";
        }
    }
    out += "]}";
    return out;
}

std::string EnglishToolService::ProgressJson(const EnglishProgress& p) const {
    std::string out;
    out.reserve(256);
    out += "{\"ok\":true,\"page\":\"english\",\"grade\":";
    out += std::to_string(p.grade);
    out += ",\"date\":\"";
    out += EnglishLearningEngine::FormatDate(p.day_number);
    out += "\",\"today_checked\":";
    out += p.today_checked ? "true" : "false";
    out += ",\"streak\":";
    out += std::to_string(p.streak);
    out += ",\"total_days\":";
    out += std::to_string(p.total_days);
    out += ",\"today_total\":";
    out += std::to_string(p.today_total);
    out += ",\"today_completed\":";
    out += std::to_string(p.today_completed);
    out += ",\"learned_words\":";
    out += std::to_string(p.learned_words);
    out += ",\"mastered_words\":";
    out += std::to_string(p.mastered_words);
    out += ",\"grade_words\":";
    out += std::to_string(p.grade_words);
    out += ",\"phase\":\"";
    out += EnglishLearningEngine::PhaseName(p.phase);
    out += "\"}";
    return out;
}

std::string EnglishToolService::Open() {
    int day = 0;
    std::string error;
    if (!PrepareDay(&day, &error)) return error;
    const EnglishSnapshot s = store_->StartOrResume(day);
    if (open_page_fn_) open_page_fn_();
    return SnapshotJson(s, true, false, false);
}

std::string EnglishToolService::Today() {
    int day = 0;
    std::string error;
    if (!PrepareDay(&day, &error)) return error;
    const EnglishSnapshot s = store_->View(day);
    return SnapshotJson(s, false, true, false);
}

std::string EnglishToolService::Answer(const std::string& raw_answer) {
    int day = 0;
    std::string error;
    if (!PrepareDay(&day, &error)) return error;
    const EnglishSnapshot before = store_->View(day);
    if (before.phase == EnglishPhase::kFeedback) {
        return ErrorJson("already_answered", "当前题已作答，请先调用 next");
    }
    if (before.phase != EnglishPhase::kQuiz) {
        return ErrorJson("not_in_quiz", "当前不在答题阶段，请先调用 open 或 next");
    }
    int idx = -1;
    if (!ResolveAnswerIndex(before, raw_answer, &idx)) {
        return ErrorJson("invalid_option", "答案无效：请使用 1-3、A-C 或选项原文");
    }
    if (!store_->SubmitAnswer(idx, day)) {
        return ErrorJson("invalid_option", "答案提交失败：请重试");
    }
    const EnglishSnapshot after = store_->View(day);
    return SnapshotJson(after, false, false, false);
}

std::string EnglishToolService::Next() {
    int day = 0;
    std::string error;
    if (!PrepareDay(&day, &error)) return error;
    const EnglishSnapshot before = store_->View(day);
    if (before.phase == EnglishPhase::kQuiz) {
        return ErrorJson("not_ready", "请先作答，再调用 next");
    }
    if (before.phase == EnglishPhase::kDone || before.phase == EnglishPhase::kNoTasks) {
        return SnapshotJson(before, false, false, false);
    }
    const bool was_checked = before.checkin.today_checked;
    if (!store_->Advance(day)) {
        return ErrorJson("not_ready", "当前无法继续，请先调用 open 或 today");
    }
    const EnglishSnapshot after = store_->View(day);
    const bool just_completed =
        !was_checked && after.checkin.today_checked && after.phase == EnglishPhase::kDone;
    return SnapshotJson(after, false, false, just_completed);
}

std::string EnglishToolService::Progress() {
    int day = 0;
    std::string error;
    if (!PrepareDay(&day, &error)) return error;
    return ProgressJson(store_->Progress(day));
}

std::string EnglishToolService::SerialCommand(const std::string& raw_args) {
    const std::string trimmed = Trim(raw_args);
    if (trimmed.empty()) return Today();
    const size_t sp = trimmed.find(' ');
    const std::string sub = LowerAscii(sp == std::string::npos ? trimmed : trimmed.substr(0, sp));
    const std::string rest = Trim(sp == std::string::npos ? "" : trimmed.substr(sp + 1));
    if (sub == "today" || sub == "status" || sub == "list") return Today();
    if (sub == "open") return Open();
    if (sub == "answer") return Answer(rest);
    if (sub == "next" || sub == "continue") return Next();
    if (sub == "progress") return Progress();
    if (sub == "grade") {
        int g = 0;
        if (!ParseIntStrict(rest, &g) || !EnglishLearningEngine::IsValidGrade(g)) {
            return ErrorJson("invalid_grade", "年级必须是 3-6 的整数");
        }
        int day = 0;
        std::string error;
        if (!PrepareDay(&day, &error)) return error;
        if (!store_->SetGrade(g, day)) return ErrorJson("invalid_grade", "设置年级失败");
        std::string out = "{\"ok\":true,\"grade\":";
        out += std::to_string(g);
        out += ",\"date\":\"";
        out += EnglishLearningEngine::FormatDate(day);
        out += "\"}";
        return out;
    }
    if (sub == "reset") {
        if (store_ == nullptr) return ErrorJson("service_unavailable", "英语学习服务不可用");
        store_->ResetAll();
        return "{\"ok\":true,\"reset\":true}";
    }
    return ErrorJson("unknown_command",
                     "未知 english 子命令：" + sub +
                         "。用法: english open|today|answer <值>|next|progress|grade <3-6>|reset");
}

}  // namespace rlcd_ui
