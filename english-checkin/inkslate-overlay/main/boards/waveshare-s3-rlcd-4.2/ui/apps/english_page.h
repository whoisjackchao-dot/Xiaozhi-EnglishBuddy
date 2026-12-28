#ifndef RLCD_UI_APPS_ENGLISH_PAGE_H
#define RLCD_UI_APPS_ENGLISH_PAGE_H

#include <lvgl.h>

#include <cstddef>
#include <string>

#include "ui/apps/english_model.h"
#include "ui/apps/page_chrome.h"
#include "ui/apps/page_tick_timer.h"
#include "ui/framework/app_context.h"
#include "ui/framework/page.h"

namespace rlcd_ui {

// 英语打卡 App（页面 id "english"，M1 契约 docs/contracts/M1-english-model.md）。
//
// 打开即学：OnEnter 读取本地日期后立即 StartOrResume(today)，显示新词学习卡/复习题/
// 完成小结；不设空开始页。数据源 = AppContext::english（真机 NvsEnglishStore /
// 模拟器 MockEnglish）；250ms 轮询同步 MCP/串口变更，签名比较后变化才写。
//
// 布局（400×300 黑底白字 + PageChrome 反色状态栏/底部提示行）：
// - meta 行（y28）：阶段/题型/年级/进度；主区大字（alibaba_puhui_48）或题干
//   （font_uni16_global，自动换行）；详情行；三行选项（y150/184/218，选中行反白）；
//   状态行（y258）。不显示 IPA 音标（现有字体无 IPA 字形）。
// 键位：quiz 短按 B=下一选项 / 短按 K=上一选项（环绕）；KEY 长按=学习卡进入小测/
// 提交选中项/反馈后继续；BOOT 长按/BOOT 双击/KEY 双击不消费（走全局兜底）。
class EnglishPage : public Page {
public:
    static constexpr const char* kPageId = "english";
    static constexpr uint32_t kPollPeriodMs = 250;
    static constexpr KeySemantics kSemStudy{
        /*lead=*/"new word", /*boot_long=*/"menu", /*user_long=*/"quiz",
        /*boot_double=*/nullptr, /*user_double=*/nullptr, /*tail=*/nullptr};
    static constexpr KeySemantics kSemQuiz{
        /*lead=*/"B/K select", /*boot_long=*/"menu", /*user_long=*/"answer",
        /*boot_double=*/nullptr, /*user_double=*/nullptr, /*tail=*/nullptr};
    static constexpr KeySemantics kSemFeedback{
        /*lead=*/"check", /*boot_long=*/"menu", /*user_long=*/"next",
        /*boot_double=*/nullptr, /*user_double=*/nullptr, /*tail=*/nullptr};
    static constexpr KeySemantics kSemDone{
        /*lead=*/"done", /*boot_long=*/"menu", /*user_long=*/nullptr,
        /*boot_double=*/nullptr, /*user_double=*/nullptr, /*tail=*/nullptr};
    static constexpr KeySemantics kSemNoTasks{
        /*lead=*/"no due task", /*boot_long=*/"menu", /*user_long=*/nullptr,
        /*boot_double=*/nullptr, /*user_double=*/nullptr, /*tail=*/nullptr};
    static constexpr KeySemantics kSemUnavailable{
        /*lead=*/"time?", /*boot_long=*/"menu", /*user_long=*/nullptr,
        /*boot_double=*/nullptr, /*user_double=*/nullptr, /*tail=*/nullptr};

    explicit EnglishPage(const AppContext& ctx);

    const char* Id() const override { return kPageId; }
    const char* Title() const override { return "英语打卡"; }
    PageChrome& chrome() { return chrome_; }

    void Build(lv_obj_t* parent) override;
    void OnEnter() override;
    void OnLeave() override;
    bool OnKey(const KeyEvent& key) override;
    void OnRedraw() override;
    bool Destroy() override;

    // ===== 测试/验收观测面（外部行为，渲染断言用） =====
    bool available() const { return available_; }
    EnglishPhase phase() const { return snap_.phase; }
    int selected() const { return selected_; }
    const std::string& meta_text() const { return meta_cache_; }
    const std::string& word_text() const { return word_cache_; }
    const std::string& prompt_text() const { return prompt_cache_; }
    const std::string& detail_text() const { return detail_cache_; }
    const std::string& status_text() const { return status_cache_; }
    const std::string& option_text(size_t i) const;
    bool option_visible(size_t i) const;
    bool option_inverted(size_t i) const;
    const std::string& hint_text() const { return chrome_.hint_text(); }

private:
    void Reload();
    void ApplySnapshot(const EnglishSnapshot& s);
    void Refresh();
    void RefreshOptions(bool visible, EnglishPhase phase);
    int TodayDay() const;
    static void PollTimerCb(lv_timer_t* timer);
    static const KeySemantics& SemanticsFor(EnglishPhase phase);

    AppContext ctx_;
    PageChrome chrome_;
    PageTickTimer poll_timer_;
    lv_obj_t* root_ = nullptr;
    lv_obj_t* meta_label_ = nullptr;
    lv_obj_t* word_label_ = nullptr;
    lv_obj_t* prompt_label_ = nullptr;
    lv_obj_t* detail_label_ = nullptr;
    lv_obj_t* status_label_ = nullptr;
    lv_obj_t* option_rows_[3] = {nullptr, nullptr, nullptr};

    EnglishSnapshot snap_;
    bool available_ = false;
    int selected_ = 0;
    int day_ = 0;
    int last_index_ = -1;
    int last_total_ = -1;
    EnglishPhase last_phase_ = EnglishPhase::kNoTasks;
    EnglishTaskType last_type_ = EnglishTaskType::kMeaning;
    EnglishTaskKind last_kind_ = EnglishTaskKind::kNew;
    std::string last_prompt_;
    std::string signature_;

    std::string meta_cache_;
    std::string word_cache_;
    std::string prompt_cache_;
    std::string detail_cache_;
    std::string status_cache_;
    std::string option_cache_[3];
    bool option_visible_cache_[3] = {false, false, false};
    bool option_inv_cache_[3] = {false, false, false};
};

}  // namespace rlcd_ui

#endif  // RLCD_UI_APPS_ENGLISH_PAGE_H
