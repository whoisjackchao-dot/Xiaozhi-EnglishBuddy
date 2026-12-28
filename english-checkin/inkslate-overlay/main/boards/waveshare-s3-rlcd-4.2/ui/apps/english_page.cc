// 英语打卡 App 实现（M1）。契约见 english_page.h 与 docs/contracts/M1-english-model.md。
// 复用现有字体与 PageChrome；不显示 IPA 音标；不新增图片/字体资产。
#include "ui/apps/english_page.h"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include "ui/apps/label_util.h"

LV_FONT_DECLARE(font_uni16_global);
LV_FONT_DECLARE(alibaba_puhui_48);

namespace rlcd_ui {
namespace {

constexpr int kUnavailableDay = -1000000;

void SetHidden(lv_obj_t* obj, bool hidden) {
    if (obj == nullptr) return;
    const bool now_hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) != 0;
    if (now_hidden == hidden) return;
    if (hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

const char* TypeLabel(EnglishTaskType type) {
    switch (type) {
        case EnglishTaskType::kMeaning:
            return "词义选择";
        case EnglishTaskType::kCloze:
            return "语境选词";
        case EnglishTaskType::kSpelling:
            return "拼写选择";
    }
    return "词义选择";
}

const char* KindLabel(EnglishTaskKind kind) {
    switch (kind) {
        case EnglishTaskKind::kNew:
            return "新词";
        case EnglishTaskKind::kReview:
            return "复习";
        case EnglishTaskKind::kRetry:
            return "再练";
    }
    return "新词";
}

std::string MakeSignature(const EnglishSnapshot& s) {
    std::string sig;
    sig.reserve(256);
    sig += EnglishLearningEngine::PhaseName(s.phase);
    sig += "|"; sig += std::to_string(s.grade);
    sig += "|"; sig += std::to_string(s.day_number);
    sig += "|"; sig += std::to_string(s.index);
    sig += "|"; sig += std::to_string(s.total);
    sig += "|"; sig += std::to_string(s.completed);
    sig += "|"; sig += s.has_task ? "1" : "0";
    sig += "|"; sig += EnglishLearningEngine::TaskTypeName(s.task.type);
    sig += "|"; sig += EnglishLearningEngine::TaskKindName(s.task.kind);
    sig += "|"; sig += s.task.word;
    sig += "|"; sig += s.task.meaning;
    sig += "|"; sig += s.task.example;
    sig += "|"; sig += s.task.prompt;
    sig += "|"; sig += std::to_string(s.task.selected);
    sig += "|"; sig += std::to_string(s.task.correct_index);
    sig += "|"; sig += s.task.correct ? "1" : "0";
    sig += "|"; sig += s.task.retry ? "1" : "0";
    for (const auto& opt : s.task.options) {
        sig += "|";
        sig += opt;
    }
    sig += "|"; sig += s.checkin.today_checked ? "1" : "0";
    sig += "|"; sig += std::to_string(s.checkin.streak);
    sig += "|"; sig += std::to_string(s.checkin.total_days);
    sig += "|"; sig += std::to_string(s.learned_words);
    sig += "|"; sig += std::to_string(s.mastered_words);
    return sig;
}

}  // namespace

EnglishPage::EnglishPage(const AppContext& ctx) : ctx_(ctx), chrome_(ctx) {}

const KeySemantics& EnglishPage::SemanticsFor(EnglishPhase phase) {
    switch (phase) {
        case EnglishPhase::kStudy:
            return kSemStudy;
        case EnglishPhase::kQuiz:
            return kSemQuiz;
        case EnglishPhase::kFeedback:
            return kSemFeedback;
        case EnglishPhase::kDone:
            return kSemDone;
        case EnglishPhase::kNoTasks:
            return kSemNoTasks;
    }
    return kSemUnavailable;
}

const std::string& EnglishPage::option_text(size_t i) const {
    static const std::string kEmpty;
    return i < 3 ? option_cache_[i] : kEmpty;
}

bool EnglishPage::option_visible(size_t i) const {
    return i < 3 && option_visible_cache_[i];
}

bool EnglishPage::option_inverted(size_t i) const {
    return i < 3 && option_inv_cache_[i];
}

void EnglishPage::Build(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    lv_obj_set_size(root_, 400, 300);
    lv_obj_set_pos(root_, 0, 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(root_, lv_color_black(), 0);
    lv_obj_set_style_border_width(root_, 0, 0);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_set_style_radius(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);

    auto make_label = [this](const lv_font_t* font, int x, int y, int w, int h,
                             lv_text_align_t align) -> lv_obj_t* {
        lv_obj_t* label = lv_label_create(root_);
        lv_obj_set_style_text_font(label, font, 0);
        lv_obj_set_style_text_color(label, lv_color_white(), 0);
        lv_obj_set_size(label, w, h);
        lv_obj_set_pos(label, x, y);
        lv_obj_set_style_text_align(label, align, 0);
        lv_label_set_text(label, "");
        return label;
    };

    meta_label_ = make_label(&font_uni16_global, 10, 28, 380, 20, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(meta_label_, LV_LABEL_LONG_CLIP);

    word_label_ = make_label(&alibaba_puhui_48, 8, 48, 384, 56, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(word_label_, LV_LABEL_LONG_CLIP);

    prompt_label_ = make_label(&font_uni16_global, 14, 46, 372, 80, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(prompt_label_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(prompt_label_, 4, 0);

    detail_label_ = make_label(&font_uni16_global, 14, 108, 372, 140, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(detail_label_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(detail_label_, 4, 0);

    status_label_ = make_label(&font_uni16_global, 12, 258, 376, 20, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(status_label_, LV_LABEL_LONG_CLIP);

    for (int i = 0; i < 3; ++i) {
        lv_obj_t* row = lv_label_create(root_);
        lv_obj_set_style_text_font(row, &font_uni16_global, 0);
        lv_obj_set_style_text_color(row, lv_color_white(), 0);
        lv_obj_set_size(row, 360, 30);
        lv_obj_set_pos(row, 20, 152 + i * 34);
        lv_obj_set_style_text_align(row, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_style_pad_left(row, 10, 0);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_label_set_long_mode(row, LV_LABEL_LONG_CLIP);
        lv_label_set_text(row, "");
        lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
        option_rows_[i] = row;
    }

    chrome_.SetCenterMode(PageChrome::Center::kCustom);
    chrome_.SetCenterText("英语打卡");
    chrome_.Build(root_, kPageId, kSemUnavailable);
    poll_timer_.Create(&EnglishPage::PollTimerCb, kPollPeriodMs, this);
}

int EnglishPage::TodayDay() const {
    if (ctx_.clock == nullptr || !ctx_.clock->IsTimeSynced()) return -1;
    struct tm t {};
    if (!ctx_.clock->GetLocalTime(&t)) return -1;
    const int day = EnglishLearningEngine::DayNumber(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
    return day <= kUnavailableDay ? -1 : day;
}

void EnglishPage::OnEnter() {
    if (root_ == nullptr) return;
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_HIDDEN);
    signature_.clear();  // 强制 StartOrResume（打开即学）
    Reload();
    chrome_.Refresh();
    poll_timer_.OnEnter();
}

void EnglishPage::OnLeave() {
    if (root_ != nullptr) {
        lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
    }
    poll_timer_.OnLeave();
}

bool EnglishPage::Destroy() {
    poll_timer_.Destroy();
    chrome_.Destroy();
    if (root_ != nullptr) {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
    meta_label_ = nullptr;
    word_label_ = nullptr;
    prompt_label_ = nullptr;
    detail_label_ = nullptr;
    status_label_ = nullptr;
    for (int i = 0; i < 3; ++i) {
        option_rows_[i] = nullptr;
        option_cache_[i].clear();
        option_visible_cache_[i] = false;
        option_inv_cache_[i] = false;
    }
    meta_cache_.clear();
    word_cache_.clear();
    prompt_cache_.clear();
    detail_cache_.clear();
    status_cache_.clear();
    signature_.clear();
    snap_ = EnglishSnapshot{};
    available_ = false;
    selected_ = 0;
    day_ = 0;
    last_index_ = -1;
    last_total_ = -1;
    last_phase_ = EnglishPhase::kNoTasks;
    last_type_ = EnglishTaskType::kMeaning;
    last_kind_ = EnglishTaskKind::kNew;
    last_prompt_.clear();
    return true;
}

void EnglishPage::PollTimerCb(lv_timer_t* timer) {
    auto* self = static_cast<EnglishPage*>(lv_timer_get_user_data(timer));
    if (self == nullptr || self->root_ == nullptr ||
        lv_obj_has_flag(self->root_, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }
    self->Reload();
    self->chrome_.Refresh();
}

void EnglishPage::Reload() {
    if (root_ == nullptr) return;
    const int today = TodayDay();
    if (ctx_.english == nullptr || today < 0) {
        if (available_ || !signature_.empty()) {
            available_ = false;
            signature_.clear();
            selected_ = 0;
        }
        Refresh();
        return;
    }
    const bool need_start = !available_ || today != day_ || signature_.empty();
    available_ = true;
    day_ = today;
    const EnglishSnapshot s =
        need_start ? ctx_.english->StartOrResume(today) : ctx_.english->View(today);
    ApplySnapshot(s);
}

void EnglishPage::ApplySnapshot(const EnglishSnapshot& s) {
    const std::string sig = MakeSignature(s);
    if (sig == signature_) return;
    const bool phase_changed = (s.phase != last_phase_);
    const bool task_changed = (s.index != last_index_) || (s.total != last_total_) ||
                              (s.task.type != last_type_) || (s.task.kind != last_kind_) ||
                              (s.task.prompt != last_prompt_);
    signature_ = sig;
    snap_ = s;
    if (s.phase == EnglishPhase::kQuiz) {
        if (phase_changed || task_changed || selected_ < 0 || selected_ > 2) {
            selected_ = (s.task.selected >= 0 && s.task.selected <= 2) ? s.task.selected : 0;
        }
    } else {
        selected_ = 0;
    }
    last_phase_ = s.phase;
    last_index_ = s.index;
    last_total_ = s.total;
    last_type_ = s.task.type;
    last_kind_ = s.task.kind;
    last_prompt_ = s.task.prompt;
    Refresh();
}

void EnglishPage::RefreshOptions(bool visible, EnglishPhase phase) {
    for (int i = 0; i < 3; ++i) {
        std::string text;
        bool vis = false;
        bool inv = false;
        if (visible && phase == EnglishPhase::kQuiz &&
            static_cast<size_t>(i) < snap_.task.options.size()) {
            text = std::to_string(i + 1) + ". " + snap_.task.options[static_cast<size_t>(i)];
            vis = true;
            inv = (i == selected_);
        }
        SetLabelIfChanged(option_rows_[i], text, &option_cache_[i]);
        SetHidden(option_rows_[i], !vis);
        if (option_inv_cache_[i] != inv) {
            option_inv_cache_[i] = inv;
            SetRowInverted(option_rows_[i], inv);
        }
        option_visible_cache_[i] = vis;
    }
}

void EnglishPage::Refresh() {
    if (root_ == nullptr) return;
    std::string meta;
    std::string word;
    std::string prompt;
    std::string detail;
    std::string status;
    bool word_vis = false;
    bool prompt_vis = false;
    bool detail_vis = false;
    bool options_vis = false;
    const KeySemantics* sem = &kSemUnavailable;

    if (!available_) {
        meta = "英语打卡";
        prompt = "时间未同步\n稍后再试";
        prompt_vis = true;
        sem = &kSemUnavailable;
    } else {
        const auto& t = snap_.task;
        const std::string grade = std::to_string(snap_.grade) + "年级";
        switch (snap_.phase) {
            case EnglishPhase::kStudy:
                meta = "新词学习 · " + grade + " · " + std::to_string(snap_.index) + "/" +
                       std::to_string(snap_.total);
                word = t.word;
                word_vis = true;
                detail = t.meaning + "\n" + t.example;
                detail_vis = true;
                sem = &kSemStudy;
                break;
            case EnglishPhase::kQuiz: {
                meta = std::string(TypeLabel(t.type)) + " · " + grade + " · " +
                       std::to_string(snap_.index) + "/" + std::to_string(snap_.total) + " · " +
                       KindLabel(t.kind);
                status = "B/K 选择 · 长按 K 确认";
                options_vis = true;
                if (t.type == EnglishTaskType::kMeaning) {
                    word = t.prompt;
                    word_vis = true;
                } else {
                    prompt = t.prompt;
                    prompt_vis = true;
                }
                sem = &kSemQuiz;
                break;
            }
            case EnglishPhase::kFeedback: {
                meta = std::string(t.correct ? "回答正确" : "再想一想") + " · " + grade + " · " +
                       std::to_string(snap_.index) + "/" + std::to_string(snap_.total);
                word = t.word;
                word_vis = true;
                if (!t.correct && t.correct_index >= 0 &&
                    static_cast<size_t>(t.correct_index) < t.options.size()) {
                    detail = "正确答案：" + t.options[static_cast<size_t>(t.correct_index)] + "\n";
                    // 词义题的正确选项就是中文释义，避免再重复一行释义。
                    if (t.type != EnglishTaskType::kMeaning) detail += t.meaning + "\n";
                } else {
                    detail = t.meaning + "\n";
                }
                detail += t.example;
                if (!t.correct && !t.retry) {
                    detail += "\n已加入今天稍后再练";
                } else if (!t.correct && t.retry) {
                    detail += "\n这个词之后会再复习";
                } else if (t.correct && t.retry) {
                    detail += "\n巩固完成";
                }
                detail_vis = true;
                status = "长按 K 继续";
                sem = &kSemFeedback;
                break;
            }
            case EnglishPhase::kDone:
                meta = "今日完成 · " + grade;
                word = "DONE";
                word_vis = true;
                detail = "连续 " + std::to_string(snap_.checkin.streak) + " 天 · 累计 " +
                         std::to_string(snap_.checkin.total_days) + " 天\n今日完成 " +
                         std::to_string(snap_.completed) + "/" + std::to_string(snap_.total) +
                         " 题\n明天再来";
                detail_vis = true;
                status = "长按 B 回主菜单";
                sem = &kSemDone;
                break;
            case EnglishPhase::kNoTasks:
                meta = "今日无任务 · " + grade;
                word = "REST";
                word_vis = true;
                detail = "今日没有到期任务\n休息一下，明天再来\n连续 " +
                         std::to_string(snap_.checkin.streak) + " 天 · 累计 " +
                         std::to_string(snap_.checkin.total_days) + " 天";
                detail_vis = true;
                status = "长按 B 回主菜单";
                sem = &kSemNoTasks;
                break;
        }
    }

    SetLabelIfChanged(meta_label_, meta, &meta_cache_);
    SetLabelIfChanged(word_label_, word, &word_cache_);
    SetLabelIfChanged(prompt_label_, prompt, &prompt_cache_);
    SetLabelIfChanged(detail_label_, detail, &detail_cache_);
    SetLabelIfChanged(status_label_, status, &status_cache_);
    SetHidden(word_label_, !word_vis);
    SetHidden(prompt_label_, !prompt_vis);
    SetHidden(detail_label_, !detail_vis);
    SetHidden(status_label_, status.empty());
    RefreshOptions(options_vis, snap_.phase);
    chrome_.SetKeySemantics(kPageId, *sem);
}

bool EnglishPage::OnKey(const KeyEvent& key) {
    if (root_ == nullptr || ctx_.english == nullptr) return false;
    Reload();
    if (!available_) return false;

    if (key.key == Key::kUser && key.action == KeyAction::kLongPress) {
        bool changed = false;
        switch (snap_.phase) {
            case EnglishPhase::kStudy:
                changed = ctx_.english->Advance(day_);
                break;
            case EnglishPhase::kQuiz:
                changed = ctx_.english->SubmitAnswer(selected_, day_);
                break;
            case EnglishPhase::kFeedback:
                changed = ctx_.english->Advance(day_);
                break;
            default:
                return false;
        }
        Reload();
        (void)changed;
        return true;
    }
    if (key.action == KeyAction::kShortPress && snap_.phase == EnglishPhase::kQuiz) {
        if (key.key == Key::kBoot) {
            selected_ = (selected_ + 1) % 3;
            Refresh();
            return true;
        }
        if (key.key == Key::kUser) {
            selected_ = (selected_ + 2) % 3;
            Refresh();
            return true;
        }
    }
    return false;
}

void EnglishPage::OnRedraw() {
    chrome_.Refresh();
    Reload();
}

}  // namespace rlcd_ui
