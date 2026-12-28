#ifndef RLCD_UI_APPS_ENGLISH_MODEL_H
#define RLCD_UI_APPS_ENGLISH_MODEL_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rlcd_ui {

// 英语打卡纯逻辑模型（M1 契约：docs/contracts/M1-english-model.md）。
// 无 LVGL / ESP-IDF 依赖；所有日期为本地日历日序号（1970-01-01 起，由调用方换算）。
// 不使用 IPA/音标（现有字体无对应字形）；不保存音频；不访问网络。

enum class EnglishPhase : uint8_t {
    kStudy,
    kQuiz,
    kFeedback,
    kDone,
    kNoTasks,
};

enum class EnglishTaskType : uint8_t {
    kMeaning = 0,   // 英文词 -> 中文释义
    kCloze = 1,     // 例句挖空 -> 英文词
    kSpelling = 2,  // 中文释义 -> 英文拼写
};

enum class EnglishTaskKind : uint8_t {
    kNew = 0,
    kReview = 1,
    kRetry = 2,
};

struct EnglishWord {
    const char* word;
    const char* meaning;
    const char* example;
    int grade;  // 3..6
};

struct EnglishTaskView {
    int position = 0;  // 1 起始；无任务为 0
    EnglishTaskType type = EnglishTaskType::kMeaning;
    EnglishTaskKind kind = EnglishTaskKind::kNew;
    // 仅包含“此阶段允许公开”的文本：quiz 阶段会隐藏可能泄露答案的字段。
    std::string word;
    std::string meaning;
    std::string example;
    std::string prompt;              // 页面/工具直接显示的题干（永远可公开）
    std::vector<std::string> options;  // quiz/feedback 阶段 3 项；其他阶段为空
    int selected = -1;               // quiz/feedback: 当前选中/已选下标
    int correct_index = -1;          // 内部/测试用；工具层只在 feedback 后输出 answer
    bool correct = false;            // feedback 阶段有效
    bool retry = false;
    bool study_seen = false;
    bool done = false;
    std::string speak_text;          // 按阶段/题型防泄露规则生成
};

struct EnglishFeedbackView {
    std::string title;
    std::string detail;
};

struct EnglishCheckinView {
    bool today_checked = false;
    int streak = 0;         // 展示口径：仅当最后打卡日为今天或昨天时非 0
    int total_days = 0;
    bool just_completed = false;  // 仅工具层在完成打卡的一次调用中置真
};

struct EnglishSnapshot {
    EnglishPhase phase = EnglishPhase::kNoTasks;
    int grade = 3;
    int day_number = 0;
    int index = 0;       // 当前任务 1 起始；无当前任务为 0
    int total = 0;       // 当天任务总数（含已追加 retry）
    int completed = 0;   // 已 done 的任务数
    bool has_task = false;
    EnglishTaskView task;
    std::string speak_text;
    EnglishFeedbackView feedback;
    EnglishCheckinView checkin;
    int learned_words = 0;   // 当前年级已引入词数
    int mastered_words = 0;  // 当前年级 stage>=4 词数
    int grade_words = 0;     // 当前年级样本词数（20）
};

struct EnglishTaskSummary {
    int position = 0;
    EnglishTaskType type = EnglishTaskType::kMeaning;
    EnglishTaskKind kind = EnglishTaskKind::kNew;
    std::string status;  // pending | current | done（不包含单词，避免提前泄露）
};

struct EnglishProgress {
    EnglishPhase phase = EnglishPhase::kNoTasks;
    int grade = 3;
    int day_number = 0;
    int today_total = 0;
    int today_completed = 0;
    bool today_checked = false;
    int streak = 0;
    int total_days = 0;
    int learned_words = 0;
    int mastered_words = 0;
    int grade_words = 0;
};

// 页面、工具层、MCP/串口共用的服务接口（AppContext::english 注入）。
class EnglishStore {
public:
    virtual ~EnglishStore() = default;
    // 只读快照；日期变化时只在内存中重建当天计划，不写打卡、不持久化。
    virtual EnglishSnapshot View(int day_number) = 0;
    // 确保当天计划并返回快照；真机实现保存状态。
    virtual EnglishSnapshot StartOrResume(int day_number) = 0;
    // 仅 3..6；按契约的年级作用域执行（见 docs/contracts/M1-english-model.md）。
    virtual bool SetGrade(int grade, int day_number) = 0;
    // 仅 quiz 态接受 0..2；成功进入 feedback；非法/非 quiz 返回 false 且不变。
    virtual bool SubmitAnswer(int option_index, int day_number) = 0;
    // study->quiz；feedback->下一未完成任务或完成打卡；其余返回 false 且不变。
    virtual bool Advance(int day_number) = 0;
    // 今日任务摘要（不泄露单词）与进度。
    virtual std::vector<EnglishTaskSummary> TodayTasks(int day_number) = 0;
    virtual EnglishProgress Progress(int day_number) = 0;
    // 仅本地调试/模拟器使用（串口 english reset）；不暴露为 MCP 工具。
    virtual void ResetAll() = 0;
};

// 纯内存引擎；真机 NvsEnglishStore 包它做持久化，模拟器直接继承/持有。
class EnglishLearningEngine : public EnglishStore {
public:
    static constexpr int kMinGrade = 3;
    static constexpr int kMaxGrade = 6;
    static constexpr int kDefaultGrade = 3;
    static constexpr int kWordsPerGrade = 20;
    static constexpr int kWordCount = 80;
    static constexpr int kNewWordsPerDay = 5;
    static constexpr int kReviewWordsPerDay = 3;
    static constexpr int kMaxInitialTasks = 8;
    static constexpr int kStateVersion = 1;
    static constexpr int kStateMaxBytes = 3500;

    EnglishLearningEngine();
    ~EnglishLearningEngine() override;
    EnglishLearningEngine(const EnglishLearningEngine&) = delete;
    EnglishLearningEngine& operator=(const EnglishLearningEngine&) = delete;

    // ---- EnglishStore ----
    EnglishSnapshot View(int day_number) override;
    EnglishSnapshot StartOrResume(int day_number) override;
    bool SetGrade(int grade, int day_number) override;
    bool SubmitAnswer(int option_index, int day_number) override;
    bool Advance(int day_number) override;
    std::vector<EnglishTaskSummary> TodayTasks(int day_number) override;
    EnglishProgress Progress(int day_number) override;

    // ---- 词库/日期/格式化（无状态纯函数） ----
    static const std::vector<EnglishWord>& Words();
    static bool IsValidGrade(int grade);
    static int GradeStart(int grade);
    static int DayNumber(int year, int month, int day);
    static bool DayToDate(int day_number, int* year, int* month, int* day);
    static std::string FormatDate(int day_number);
    static const char* PhaseName(EnglishPhase phase);
    static const char* TaskTypeName(EnglishTaskType type);
    static const char* TaskKindName(EnglishTaskKind kind);
    static int IntervalDays(int stage);  // stage 1..6 -> 1,3,7,15,30,60；其他 0

    // ---- 持久化/测试 ----
    std::string Serialize() const;
    // 成功返回 true；失败时不崩溃、回退到全新默认状态并返回 false。
    bool Deserialize(const std::string& data);
    void ResetAll() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rlcd_ui

#endif  // RLCD_UI_APPS_ENGLISH_MODEL_H
