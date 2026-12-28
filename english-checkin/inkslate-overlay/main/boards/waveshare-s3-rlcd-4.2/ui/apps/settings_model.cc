// 设置页纯逻辑模型实现（工单 07）。契约见 settings_model.h 头注释。
#include "ui/apps/settings_model.h"

#include <cstdlib>
#include <cstring>

#include "ui/apps/menu_model.h"  // menu_layout 的 NVS key 单一事实来源（工单 05 契约）

namespace rlcd_ui {
namespace {

// 越界访问的安全返回值（At 用）
const SettingsModel::Entry kEmptyEntry{};

// ---------- 选项表（value = MCP/串口契约值，label = 屏显） ----------

const SettingsModel::Option kMenuLayoutOptions[] = {
    {"slide", "滑动"},
    {"grid", "网格"},
};

// 时区预设：POSIX TZ 串（newlib 不识别 "Asia/Shanghai" 类区域名）。
// 预设外的任意 POSIX 串仍可经 MCP/串口写入（SetValueFromString 放行）。
const SettingsModel::Option kTimezoneOptions[] = {
    {"CST-8", "中国"},
    {"JST-9", "日本"},
    {"KST-9", "韩国"},
    {"PST8PDT", "美西"},
    {"MST7MDT", "美山"},
    {"CST6CDT", "美中"},
    {"EST5EDT", "美东"},
    {"UTC0", "UTC"},
};

const SettingsModel::Option kHourFormatOptions[] = {
    {"24", "24小时"},
    {"12", "12小时"},
};

const SettingsModel::Option kWifiOptions[] = {
    {"reconfig", "重新配网"},
    {"disconnect", "断开"},
};

const SettingsModel::Option kSdcardOptions[] = {
    {"remount", "重挂载"},
};

// 工单 08：textcfg 从只读引导升级为动作条目——KEY 长按确认后由页面/控制面
// 开启 Web 配置服务并跳转 webcfg 页（三入口同分发：设置页 / 串口
// `settings set textcfg open` / MCP self.settings.set）。
const SettingsModel::Option kTextCfgOptions[] = {
    {"open", "打开Web配置"},
};

#define OPTION_COUNT(arr) (sizeof(arr) / sizeof((arr)[0]))

bool EqIgnoreCase(const std::string& a, const char* b) {
    if (b == nullptr) return false;
    if (a.size() != std::strlen(b)) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

// 严格十进制整数解析（可带前导 '-'；空串/夹杂非数字 → false；超 int32 范围
// 饱和到 INT32_MIN/INT32_MAX 并返回 true，交由调用方按 min/max 截断）。
// 工单 51（审计 P2）：atoi 对超 int 输入是 UB → 显式饱和解析。设备（ESP32）/
// MinGW 的 32 位 long 原先由 strtol 饱和；Linux 64 位 long 直接拒绝会与设备
// 行为分叉（Q13 平台一致性修复）——统一在平台无关实现里饱和，保证所有宿主
// 对超范围输入得到相同结果（如 volume=99999999999 → 截断到 100）。
bool ParseIntStrict(const std::string& s, int* out) {
    if (s.empty()) return false;
    size_t i = (s[0] == '-') ? 1 : 0;
    if (i >= s.size()) return false;
    for (size_t j = i; j < s.size(); ++j) {
        if (s[j] < '0' || s[j] > '9') return false;
    }
    long long v = 0;
    bool overflow = false;
    for (; i < s.size(); ++i) {
        v = v * 10 + (s[i] - '0');
        if (v > 2147483648LL) {
            overflow = true;
            break;
        }
    }
    const bool neg = (s[0] == '-');
    if (neg) {
        *out = (overflow || v >= 2147483648LL) ? (-2147483647 - 1) : static_cast<int>(-v);
    } else {
        *out = (overflow || v > 2147483647LL) ? 2147483647 : static_cast<int>(v);
    }
    return true;
}

// ---------- POSIX TZ 语法扫描器（工单 51；文法契约见 settings_model.h） ----------

bool TzIsDigit(char c) { return c >= '0' && c <= '9'; }
bool TzIsAlpha(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

struct TzScanner {
    const std::string& s;
    size_t i = 0;
    explicit TzScanner(const std::string& str) : s(str) {}
    bool Eof() const { return i >= s.size(); }
    char Peek() const { return Eof() ? '\0' : s[i]; }

    // 1..max_digits 位十进制数（可含前导 0）；无数字/超 max_val → false
    bool ReadNum(int max_digits, int max_val, int* out) {
        int v = 0;
        int n = 0;
        while (!Eof() && TzIsDigit(Peek()) && n < max_digits) {
            v = v * 10 + (Peek() - '0');
            ++i;
            ++n;
        }
        if (n == 0 || v > max_val) return false;
        // 数字串比 max_digits 更长（如 hh=123）→ 后随数字使语法失配
        *out = v;
        return true;
    }
    // offset/time：["+"|"-"] hh [":" mm [":" ss]]（POSIX hh ≤ 24）
    bool ReadOffset() {
        if (Peek() == '+' || Peek() == '-') ++i;
        int hh = 0;
        if (!ReadNum(2, 24, &hh)) return false;
        if (Peek() == ':') {
            ++i;
            int mm = 0;
            if (!ReadNum(2, 59, &mm)) return false;
            if (Peek() == ':') {
                ++i;
                int ss = 0;
                if (!ReadNum(2, 59, &ss)) return false;
            }
        }
        return true;
    }
    // 时区名：≥3 字母，或 '<' 字母/数字/+/− ≥1 字符 '>'
    bool ReadName() {
        if (Peek() == '<') {
            ++i;
            size_t n = 0;
            while (!Eof() && Peek() != '>') {
                const char c = Peek();
                if (!(TzIsAlpha(c) || TzIsDigit(c) || c == '+' || c == '-')) return false;
                ++i;
                ++n;
            }
            if (n == 0 || Eof()) return false;
            ++i;  // '>'
            return true;
        }
        size_t n = 0;
        while (!Eof() && TzIsAlpha(Peek())) {
            ++i;
            ++n;
        }
        return n >= 3;
    }
    // DST 切换规则：M m.w.d[/time] | J n[/time]（n 1-365）| n[/time]（n 0-365）
    bool ReadRule() {
        if (Peek() == 'M') {
            ++i;
            int m = 0, w = 0, d = 0;
            if (!ReadNum(2, 12, &m) || m < 1) return false;
            if (Peek() != '.') return false;
            ++i;
            if (!ReadNum(1, 5, &w) || w < 1) return false;
            if (Peek() != '.') return false;
            ++i;
            if (!ReadNum(1, 6, &d)) return false;
        } else if (Peek() == 'J') {
            ++i;
            int n = 0;
            if (!ReadNum(3, 365, &n) || n < 1) return false;
        } else {
            int n = 0;
            if (!ReadNum(3, 365, &n)) return false;
        }
        if (Peek() == '/') {
            ++i;
            if (!ReadOffset()) return false;
        }
        return true;
    }
};

}  // namespace

bool SettingsModel::IsValidPosixTz(const std::string& tz) {
    // 长度上限 = 持久化契约（SetValueFromString 历来 ≤40；含界内自校验便于
    // webcfg 等其它入口直接复用本函数）
    if (tz.empty() || tz.size() > 40) return false;
    TzScanner sc(tz);
    if (!sc.ReadName()) return false;   // std 名
    if (sc.Eof()) return true;          // 裸名（如 "UTC"，offset 缺省 0）
    if (sc.Peek() != '+' && sc.Peek() != '-' && !TzIsDigit(sc.Peek())) return false;
    if (!sc.ReadOffset()) return false;  // std offset
    if (sc.Eof()) return true;           // "CST-8"
    if (!sc.ReadName()) return false;    // dst 名
    if (!sc.Eof() &&
        (sc.Peek() == '+' || sc.Peek() == '-' || TzIsDigit(sc.Peek()))) {
        if (!sc.ReadOffset()) return false;  // dst offset（可选，缺省 std+1h）
    }
    if (sc.Eof()) return true;           // "PST8PDT" / "GMT0BST"
    if (sc.Peek() != ',') return false;
    ++sc.i;
    if (!sc.ReadRule()) return false;
    if (sc.Peek() != ',') return false;
    ++sc.i;
    if (!sc.ReadRule()) return false;
    return sc.Eof();                     // 规则后不得有余字符
}

// 条目表 = spec"设置页条目清单"（顺序即屏显顺序；key 为对外契约不可漂移）
const SettingsModel::Entry SettingsModel::kEntries[] = {
    {"volume", "音量", Kind::kInt, 0, 100, kVolumeStep, nullptr, 0},
    {"contrast", "对比度", Kind::kInt, kContrastMin, kContrastMax, 1, nullptr, 0},
    {"menu_layout", "菜单排布", Kind::kChoice, 0, 0, 0,
     kMenuLayoutOptions, OPTION_COUNT(kMenuLayoutOptions)},
    {"timezone", "时区", Kind::kChoice, 0, 0, 0,
     kTimezoneOptions, OPTION_COUNT(kTimezoneOptions)},
    {"hour_format", "小时制", Kind::kChoice, 0, 0, 0,
     kHourFormatOptions, OPTION_COUNT(kHourFormatOptions)},
    {"wifi", "WiFi", Kind::kAction, 0, 0, 0,
     kWifiOptions, OPTION_COUNT(kWifiOptions)},
    {"sdcard", "SD 卡", Kind::kAction, 0, 0, 0,
     kSdcardOptions, OPTION_COUNT(kSdcardOptions)},
    {"sysinfo", "系统信息", Kind::kInfo, 0, 0, 0, nullptr, 0},
    {"version", "版本信息", Kind::kInfo, 0, 0, 0, nullptr, 0},
    {"textcfg", "Web 配置", Kind::kAction, 0, 0, 0,
     kTextCfgOptions, OPTION_COUNT(kTextCfgOptions)},
};

const SettingsModel::Entry* SettingsModel::FindEntry(const char* key) {
    if (key == nullptr || key[0] == '\0') return nullptr;
    for (size_t i = 0; i < kEntryCount; ++i) {
        if (std::strcmp(kEntries[i].key, key) == 0) return &kEntries[i];
    }
    return nullptr;
}

std::string SettingsModel::KeysList() {
    std::string keys;
    for (size_t i = 0; i < kEntryCount; ++i) {
        if (!keys.empty()) keys += ", ";
        keys += kEntries[i].key;
    }
    return keys;
}

bool SettingsModel::IsActionKey(const char* key) {
    const Entry* e = FindEntry(key);
    return e != nullptr && e->kind == Kind::kAction;
}

bool SettingsModel::IsInfoKey(const char* key) {
    const Entry* e = FindEntry(key);
    return e != nullptr && e->kind == Kind::kInfo;
}

SettingsModel::SettingsModel(SettingsStore* store, AudioControl* audio)
    : store_(store), audio_(audio) {}

const SettingsModel::Entry& SettingsModel::At(size_t index) const {
    return index < kEntryCount ? kEntries[index] : kEmptyEntry;
}

void SettingsModel::set_visible_rows(int rows) {
    visible_rows_ = rows < 1 ? 1 : rows;
    UpdateWindow();
}

void SettingsModel::UpdateWindow() {
    if (selected_ < window_start_) {
        window_start_ = selected_;
    } else if (selected_ >= window_start_ + visible_rows_) {
        window_start_ = selected_ - visible_rows_ + 1;
    }
    if (window_start_ < 0) window_start_ = 0;
}

void SettingsModel::Next() {
    selected_ = (selected_ + 1) % static_cast<int>(kEntryCount);
    UpdateWindow();
}

void SettingsModel::Prev() {
    selected_ = (selected_ + static_cast<int>(kEntryCount) - 1) %
                static_cast<int>(kEntryCount);
    UpdateWindow();
}

void SettingsModel::SetSelected(int index) {
    if (index < 0) index = 0;
    if (index >= static_cast<int>(kEntryCount)) index = static_cast<int>(kEntryCount) - 1;
    selected_ = index;
    UpdateWindow();
}

// ---------- 当前值读取 ----------

int SettingsModel::CurrentInt(const Entry& e) const {
    if (std::strcmp(e.key, "volume") == 0) {
        int v = audio_ != nullptr ? audio_->GetVolume() : 0;
        if (v < e.min) v = e.min;
        if (v > e.max) v = e.max;
        return v;
    }
    if (std::strcmp(e.key, "contrast") == 0) {
        int v = store_ != nullptr
                    ? static_cast<int>(store_->GetInt(kSettingsNs, kContrastKey,
                                                      kContrastDefault))
                    : kContrastDefault;
        if (v < e.min) v = e.min;
        if (v > e.max) v = e.max;
        return v;
    }
    return 0;
}

std::string SettingsModel::CurrentString(const Entry& e) const {
    if (store_ == nullptr) {
        // 无存储：返回契约缺省值（与真机 NVS 空值时一致）
        if (std::strcmp(e.key, "menu_layout") == 0) return "slide";
        if (std::strcmp(e.key, "timezone") == 0) return kDefaultTimezone;
        if (std::strcmp(e.key, "hour_format") == 0) return kDefaultHourFormat;
        return "";
    }
    if (std::strcmp(e.key, "menu_layout") == 0) {
        return store_->GetString(kSettingsNs, MenuModel::kLayoutKey, "slide");
    }
    if (std::strcmp(e.key, "timezone") == 0) {
        return store_->GetString(kSettingsNs, kTimezoneKey, kDefaultTimezone);
    }
    if (std::strcmp(e.key, "hour_format") == 0) {
        return store_->GetString(kSettingsNs, kHourFormatKey, kDefaultHourFormat);
    }
    return "";
}

int SettingsModel::OptionIndexOf(const Entry& e, const std::string& value) const {
    for (size_t i = 0; i < e.option_count; ++i) {
        if (EqIgnoreCase(value, e.options[i].value)) return static_cast<int>(i);
    }
    return -1;
}

// ---------- 状态迁移 ----------

bool SettingsModel::Enter() {
    if (state_ != State::kList) return false;
    const Entry& e = At(static_cast<size_t>(selected_));
    if (e.key[0] == '\0') return false;
    if (e.kind == Kind::kInfo) {
        state_ = State::kInfo;
        return true;
    }
    if (e.kind == Kind::kInt) {
        edit_int_ = CurrentInt(e);
    } else {
        // kChoice：从当前存储值对应的选项起步（timezone 自定义串 → 从 0 起）；
        // kAction：从第一个动作起。
        int idx = (e.kind == Kind::kChoice) ? OptionIndexOf(e, CurrentString(e)) : -1;
        edit_option_ = idx >= 0 ? static_cast<size_t>(idx) : 0;
    }
    state_ = State::kEdit;
    return true;
}

void SettingsModel::Adjust(int delta) {
    if (state_ != State::kEdit) return;
    const Entry& e = At(static_cast<size_t>(selected_));
    if (e.kind == Kind::kInt) {
        int v = edit_int_ + delta * e.step;
        if (v < e.min) v = e.min;
        if (v > e.max) v = e.max;
        edit_int_ = v;
    } else if (e.option_count > 0) {
        const int n = static_cast<int>(e.option_count);
        int i = static_cast<int>(edit_option_) + delta;
        i %= n;
        if (i < 0) i += n;
        edit_option_ = static_cast<size_t>(i);
    }
}

bool SettingsModel::Confirm() {
    if (state_ != State::kEdit) return false;
    const Entry& e = At(static_cast<size_t>(selected_));
    bool ok = true;
    if (e.kind == Kind::kInt) {
        if (std::strcmp(e.key, "volume") == 0) {
            if (audio_ != nullptr) {
                audio_->SetVolume(edit_int_);  // codec 即持久化（NVS audio/output_volume）
            } else {
                ok = false;
            }
        } else if (store_ != nullptr) {
            store_->SetInt(kSettingsNs, kContrastKey, edit_int_);
        } else {
            ok = false;
        }
    } else if (e.kind == Kind::kChoice) {
        if (store_ != nullptr && edit_option_ < e.option_count) {
            const char* ns_key = (std::strcmp(e.key, "menu_layout") == 0)
                                     ? MenuModel::kLayoutKey
                                     : (std::strcmp(e.key, "timezone") == 0
                                            ? kTimezoneKey
                                            : kHourFormatKey);
            store_->SetString(kSettingsNs, ns_key, e.options[edit_option_].value);
        } else {
            ok = false;
        }
    }
    // kAction：不落盘；页面读 EditedKey/EditedValue 后执行硬件动作。
    state_ = State::kList;
    return ok;
}

void SettingsModel::Cancel() {
    if (state_ != State::kList) {
        state_ = State::kList;
    }
}

// ---------- 值显示 ----------

std::string SettingsModel::ValueText(size_t index) const {
    const Entry& e = At(index);
    if (e.key[0] == '\0') return "";
    switch (e.kind) {
        case Kind::kInt:
            return std::to_string(CurrentInt(e));
        case Kind::kChoice: {
            const std::string cur = CurrentString(e);
            const int idx = OptionIndexOf(e, cur);
            return idx >= 0 ? std::string(e.options[idx].label) : cur;  // 自定义 TZ 原样显示
        }
        case Kind::kAction: {
            std::string labels;
            for (size_t i = 0; i < e.option_count; ++i) {
                if (!labels.empty()) labels += "/";
                labels += e.options[i].label;
            }
            return labels;
        }
        case Kind::kInfo:
        default:
            return "查看>";
    }
}

std::string SettingsModel::EditValueText() const {
    if (state_ != State::kEdit) return "";
    const Entry& e = At(static_cast<size_t>(selected_));
    if (e.kind == Kind::kInt) return std::to_string(edit_int_);
    if (edit_option_ < e.option_count) return e.options[edit_option_].label;
    return "";
}

const char* SettingsModel::EditedKey() const {
    if (state_ != State::kEdit) return "";
    return At(static_cast<size_t>(selected_)).key;
}

std::string SettingsModel::EditedValue() const {
    if (state_ != State::kEdit) return "";
    const Entry& e = At(static_cast<size_t>(selected_));
    if (e.kind == Kind::kInt) return std::to_string(edit_int_);
    if (edit_option_ < e.option_count) return e.options[edit_option_].value;
    return "";
}

// ---------- 控制面共用入口 ----------

bool SettingsModel::SetValueFromString(const char* key, const char* value,
                                       std::string* error) {
    auto fail = [error](const std::string& msg) {
        if (error != nullptr) *error = msg;
        return false;
    };
    const Entry* e = FindEntry(key);
    if (e == nullptr) {
        return fail(std::string("未知设置项 '") + (key ? key : "") +
                    "'。可用: " + KeysList());
    }
    if (e->kind == Kind::kInfo) {
        return fail(std::string(key) + " 为只读信息项（用 get 查询）");
    }
    if (e->kind == Kind::kAction) {
        return fail(std::string(key) + " 为动作项，本入口不执行（串口/设置页触发）");
    }
    const std::string raw = (value != nullptr) ? value : "";

    if (e->kind == Kind::kInt) {
        int v = 0;
        if (!ParseIntStrict(raw, &v)) {
            return fail(std::string(key) + " 需要整数（范围 " +
                        std::to_string(e->min) + "-" + std::to_string(e->max) + "）");
        }
        if (v < e->min) v = e->min;  // 越界截断（与 AudioControl 语义一致）
        if (v > e->max) v = e->max;
        if (std::strcmp(e->key, "volume") == 0) {
            if (audio_ == nullptr) return fail("音频服务不可用");
            audio_->SetVolume(v);
        } else {
            if (store_ == nullptr) return fail("设置存储不可用");
            store_->SetInt(kSettingsNs, kContrastKey, v);
        }
        return true;
    }

    // kChoice：选项匹配（大小写不敏感，落盘规范值）；timezone 放行自定义 POSIX 串
    //（工单 51：先过 IsValidPosixTz 语法白名单——旧实现任意 ≤40 字符串直通
    // setenv/tzset，错误文案却声称有校验，审计 P2 判定"文案夸大校验"）
    int idx = OptionIndexOf(*e, raw);
    std::string canonical;
    if (idx >= 0) {
        canonical = e->options[idx].value;
    } else if (std::strcmp(e->key, "timezone") == 0 && !raw.empty() && raw.size() <= 40) {
        if (!IsValidPosixTz(raw)) {
            return fail(std::string("timezone POSIX TZ 语法无效 '") + raw +
                        "'（形如 GMT0BST,M3.5.0,M10.5.0；预设见 get timezone）");
        }
        canonical = raw;  // 预设外的 POSIX TZ 串校验通过后原样接受
    } else {
        std::string opts;
        for (size_t i = 0; i < e->option_count; ++i) {
            if (!opts.empty()) opts += "|";
            opts += e->options[i].value;
        }
        if (std::strcmp(e->key, "timezone") == 0) opts += "|<任意 POSIX TZ 串>";
        return fail(std::string(key) + " 取值无效 '" + raw + "'。可用: " + opts);
    }
    if (store_ == nullptr) return fail("设置存储不可用");
    const char* ns_key = (std::strcmp(e->key, "menu_layout") == 0)
                             ? MenuModel::kLayoutKey
                             : (std::strcmp(e->key, "timezone") == 0 ? kTimezoneKey
                                                                     : kHourFormatKey);
    store_->SetString(kSettingsNs, ns_key, canonical);
    return true;
}

std::string SettingsModel::GetValueAsString(const char* key) const {
    const Entry* e = FindEntry(key);
    if (e == nullptr || e->kind == Kind::kAction || e->kind == Kind::kInfo) return "";
    if (e->kind == Kind::kInt) return std::to_string(CurrentInt(*e));
    return CurrentString(*e);
}

}  // namespace rlcd_ui
