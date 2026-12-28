// 小智 MCP 控制语义的软件模拟驱动（M2 证据工具；不是真机/真实传输）。
// 与固件共用 ui/apps/english_model.* + english_tools.*（同一套 5 个工具语义/JSON）。
// 输入（stdin，逐行简单命令，由 tools/english_mcp_sim.py 充当“小智 MCP 客户端”）：
//   tools/list
//   call self.english.open|today|next|progress
//   call self.english.answer <1-3|A-C|选项原文>
//   env synced 0|1 | env reset | env correct
//   quit
// 输出（stdout，逐行 JSON）：tools/list 与 call 返回 JSON-RPC 2.0 形状响应（content[0].text
// 为设备工具层真实返回的 JSON 字符串，另附 nav_count 仅作模拟观测）；env 命令返回测试
// 驱动状态（不是 MCP 工具，不会出现在 tools/list）。
#include <iostream>
#include <sstream>
#include <string>

#include "ui/apps/english_model.h"
#include "ui/apps/english_tools.h"

namespace {

using rlcd_ui::EnglishLearningEngine;
using rlcd_ui::EnglishToolService;

std::string Trim(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' ||
                     s[e - 1] == '\n')) {
        --e;
    }
    return s.substr(b, e - b);
}

std::string Escape(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 16);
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

int SimDay() { return EnglishLearningEngine::DayNumber(2026, 12, 28); }

void PrintList(int id) {
    std::cout << "{\"jsonrpc\":\"2.0\",\"id\":" << id << ",\"result\":{\"tools\":[";
    for (size_t i = 0; i < 5; ++i) {
        if (i > 0) std::cout << ",";
        std::cout << "{\"name\":\"" << EnglishToolService::kToolNames[i] << "\"}";
    }
    std::cout << "]}}" << std::endl;
}

void PrintCall(int id, const std::string& text, int nav_count) {
    std::cout << "{\"jsonrpc\":\"2.0\",\"id\":" << id
              << ",\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"" << Escape(text)
              << "\"}],\"isError\":false,\"nav_count\":" << nav_count << "}}" << std::endl;
}

void PrintError(int id, int code, const std::string& message) {
    std::cout << "{\"jsonrpc\":\"2.0\",\"id\":" << id << ",\"error\":{\"code\":" << code
              << ",\"message\":\"" << Escape(message) << "\"}}" << std::endl;
}

}  // namespace

int main() {
    EnglishLearningEngine engine;
    bool synced = true;
    int nav_count = 0;
    EnglishToolService tools(&engine, &SimDay, [&] { return synced; },
                             [&] { ++nav_count; });
    int next_id = 0;
    std::string line;
    while (std::getline(std::cin, line)) {
        const std::string cmdline = Trim(line);
        if (cmdline.empty()) continue;
        std::istringstream ls(cmdline);
        std::string cmd;
        ls >> cmd;
        if (cmd == "quit") break;
        if (cmd == "tools/list") {
            PrintList(++next_id);
            continue;
        }
        if (cmd == "env") {
            std::string sub;
            ls >> sub;
            if (sub == "synced") {
                int v = 0;
                ls >> v;
                synced = (v != 0);
                std::cout << "{\"ok\":true,\"synced\":" << (synced ? "true" : "false") << "}"
                          << std::endl;
            } else if (sub == "reset") {
                engine.ResetAll();
                nav_count = 0;
                synced = true;
                std::cout << "{\"ok\":true,\"reset\":true}" << std::endl;
            } else if (sub == "correct") {
                const auto v = engine.View(SimDay());
                const bool has = v.has_task && v.phase != rlcd_ui::EnglishPhase::kStudy &&
                                 v.phase != rlcd_ui::EnglishPhase::kFeedback;
                std::cout << "{\"ok\":true,\"phase\":\""
                          << EnglishLearningEngine::PhaseName(v.phase) << "\",\"kind\":\""
                          << EnglishLearningEngine::TaskKindName(v.task.kind)
                          << "\",\"type\":\""
                          << EnglishLearningEngine::TaskTypeName(v.task.type)
                          << "\",\"correct_index\":" << (has ? v.task.correct_index : -1)
                          << ",\"has_task\":" << (v.has_task ? "true" : "false") << "}"
                          << std::endl;
            } else {
                std::cout << "{\"ok\":false,\"error\":\"bad_env\"}" << std::endl;
            }
            continue;
        }
        if (cmd == "call") {
            std::string tool;
            ls >> tool;
            std::string rest;
            std::getline(ls, rest);
            rest = Trim(rest);
            ++next_id;
            std::string out;
            bool known = true;
            if (tool == "self.english.open") {
                out = tools.Open();
            } else if (tool == "self.english.today") {
                out = tools.Today();
            } else if (tool == "self.english.answer") {
                out = tools.Answer(rest);
            } else if (tool == "self.english.next") {
                out = tools.Next();
            } else if (tool == "self.english.progress") {
                out = tools.Progress();
            } else {
                known = false;
            }
            if (known) {
                PrintCall(next_id, out, nav_count);
            } else {
                PrintError(next_id, -32601, "Unknown tool: " + tool);
            }
            continue;
        }
        std::cout << "{\"ok\":false,\"error\":\"bad_command\"}" << std::endl;
    }
    return 0;
}
