#!/usr/bin/env python3
"""小智 MCP 控制语义的软件模拟客户端（M2 工程证据；不是真机/真实传输）。

做三件事：
1. 编译并驱动 ui/tests/english_mcp_sim.cc（与固件共用 english_model.* + english_tools.*）。
2. 按“小智会怎么调用”的顺序驱动 5 个 self.english.* 工具，校验单日闭环/打卡/非法输入/
   时间未同步/幂等，并把 JSON-RPC 形状的响应保存为 transcript。
3. 静态核对设备控制面只注册 5 个 self.english.* MCP 工具（grade/reset 仅本地串口）。

用法（在项目根目录）：
    python3 tools/english_mcp_sim.py --out docs/evidence/M2/english_mcp_transcript.jsonl
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

EXPECTED_TOOLS = [
    "self.english.open",
    "self.english.today",
    "self.english.answer",
    "self.english.next",
    "self.english.progress",
]


class Checker:
    def __init__(self) -> None:
        self.checks = 0
        self.failures: list[str] = []

    def check(self, cond: bool, label: str) -> None:
        self.checks += 1
        if not cond:
            self.failures.append(label)
            print(f"[FAIL] {label}")

    def eq(self, actual, expected, label: str) -> None:
        self.check(actual == expected, f"{label} (got {actual!r}, want {expected!r})")


def resolve_board(project_root: Path) -> Path:
    rel = Path("main/boards/waveshare-s3-rlcd-4.2")
    for base in (project_root / "repos/inkslate", project_root / "inkslate-overlay"):
        board = base / rel
        if (board / "ui/tests/english_mcp_sim.cc").is_file():
            return board
    raise RuntimeError(
        f"找不到 InkSlate 英语模块源（在 {project_root}/repos/inkslate 或 inkslate-overlay）")


def compile_driver(project_root: Path, workdir: Path) -> Path:
    board = resolve_board(project_root)
    gxx = shutil.which("g++")
    if not gxx:
        raise RuntimeError("需要 g++ 编译英语打卡模拟驱动")
    out = workdir / "english_mcp_sim"
    cmd = [
        gxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(board),
        str(board / "ui/apps/english_model.cc"),
        str(board / "ui/apps/english_tools.cc"),
        str(board / "ui/tests/english_mcp_sim.cc"),
        "-o", str(out),
    ]
    print("[build]", " ".join(cmd))
    subprocess.run(cmd, check=True)
    return out


class Client:
    def __init__(self, proc: subprocess.Popen, transcript: list[dict]) -> None:
        self.proc = proc
        self.transcript = transcript

    def send(self, command: str) -> dict:
        self.proc.stdin.write(command + "\n")
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            raise RuntimeError(f"模拟驱动无响应：{command}")
        return json.loads(line)

    def call(self, tool: str, argument: str | None = None, chk: Checker | None = None) -> tuple[dict, dict]:
        command = f"call {tool}" if argument is None else f"call {tool} {argument}"
        outer = self.send(command)
        result = outer.get("result") or {}
        content = result.get("content") or []
        inner = json.loads(content[0]["text"]) if content else {}
        self.transcript.append({
            "kind": "tools/call",
            "tool": tool,
            "arguments": {} if argument is None else {"answer": argument},
            "jsonrpc_response": outer,
            "tool_result": inner,
        })
        if chk is not None:
            chk.check(outer.get("jsonrpc") == "2.0", f"{tool} jsonrpc 2.0")
            chk.eq(len(content), 1, f"{tool} content[0]")
            chk.eq(content[0].get("type"), "text", f"{tool} text content")
            chk.check("phonetic" not in json.dumps(inner, ensure_ascii=False),
                      f"{tool} 返回不含 phonetic")
            chk.check(len(content[0]["text"].encode("utf-8")) <= 1400,
                      f"{tool} 单次返回 <=1400 bytes")
        return outer, inner


def audit_sources(project_root: Path, chk: Checker) -> None:
    board = resolve_board(project_root)
    src = (board / "ui/host/control/english_commands.cc").read_text(encoding="utf-8")
    ctrl = (board / "ui/host/control_plane.cc").read_text(encoding="utf-8")
    names = re.findall(r'AddTool\("(self\.english\.[^"]+)"', src)
    chk.eq(names, EXPECTED_TOOLS, "MCP 注册恰为 5 个 self.english.* 且顺序稳定")
    for bad in ("set_grade", "grade", "reset", "clear"):
        chk.check(not any(bad in n for n in names), f"无 MCP 管理工具 {bad}")
    chk.check("RegisterEnglishMcpTools()" in ctrl, "control_plane 调用 RegisterEnglishMcpTools")
    chk.check("RegisterEnglishCommands()" in ctrl, "control_plane 调用 RegisterEnglishCommands")
    chk.check((board / "ui/host/control/english_commands.cc").is_file(),
              "控制面适配文件存在")


def run(project_root: Path, driver: Path, out_path: Path | None) -> int:
    chk = Checker()
    transcript: list[dict] = []
    proc = subprocess.Popen(
        [str(driver)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=None,
        text=True, bufsize=1,
    )
    assert proc.stdin is not None and proc.stdout is not None
    client = Client(proc, transcript)
    try:
        # 1) tools/list
        outer = client.send("tools/list")
        transcript.append({"kind": "tools/list", "jsonrpc_response": outer})
        tools = [t["name"] for t in outer["result"]["tools"]]
        chk.eq(tools, EXPECTED_TOOLS, "tools/list 恰为 5 个 self.english.*")
        reset = client.send("env reset")
        chk.check(reset.get("ok") is True, "env reset")

        # 2) open -> 打开即学（导航 1 次；study）
        outer, inner = client.call("self.english.open", chk=chk)
        nav0 = outer["result"]["nav_count"]
        chk.eq(nav0, 1, "open 触发一次导航回调")
        chk.check(inner.get("ok") is True and inner.get("opened") is True, "open ok/opened")
        chk.eq(inner.get("phase"), "study", "打开即进入学习卡")
        chk.eq(inner.get("task", {}).get("word"), "apple", "首卡 apple")
        chk.check(inner.get("task", {}).get("options") == [], "学习卡无选项")
        chk.check(inner.get("checkin", {}).get("today_checked") is False, "打开不打卡")

        # 3) 单日闭环（首题故意答错，验证 retry/打卡时机；其余选对）
        wrong_tested = False
        steps = 0
        last = inner
        while last.get("phase") != "done" and steps < 80:
            steps += 1
            phase = last.get("phase")
            if phase == "study":
                outer, last = client.call("self.english.next", chk=chk)
                chk.eq(outer["result"]["nav_count"], nav0, "next 不导航")
                chk.eq(last.get("phase"), "quiz", "study --next--> quiz")
            elif phase == "quiz":
                hint = client.send("env correct")
                chk.eq(hint.get("phase"), "quiz", "env correct 处于 quiz")
                ci = hint["correct_index"]
                chk.check(0 <= ci < 3, "correct_index 合法")
                if not wrong_tested:
                    pick = (ci + 1) % 3
                    wrong_tested = True
                    expect_correct = False
                else:
                    pick = ci
                    expect_correct = True
                outer, last = client.call("self.english.answer", str(pick + 1), chk=chk)
                chk.eq(outer["result"]["nav_count"], nav0, "answer 不导航")
                chk.check(last.get("ok") is True, "answer ok")
                chk.eq(last.get("phase"), "feedback", "answer -> feedback")
                task = last.get("task", {})
                chk.eq(task.get("selected"), pick, "selected 与提交一致")
                chk.eq(task.get("answer"), ci, "feedback answer 正确下标")
                chk.eq(task.get("correct"), expect_correct, "correct 与预期一致")
                if not expect_correct:
                    chk.check(last.get("checkin", {}).get("today_checked") is False,
                              "答错且未完成时不打卡")
                    chk.check("稍后再练" in last.get("feedback", {}).get("detail", ""),
                              "答错反馈提示当天再练")
            elif phase == "feedback":
                outer, last = client.call("self.english.next", chk=chk)
                chk.eq(outer["result"]["nav_count"], nav0, "next 不导航")
                if last.get("phase") == "done":
                    chk.check(last.get("checkin", {}).get("just_completed") is True,
                              "最后 next 标记 just_completed")
                    chk.check(last.get("checkin", {}).get("today_checked") is True,
                              "最后 next 写入打卡")
                    break
            else:
                chk.check(False, f"未预期 phase: {phase}")
                break
        chk.check(wrong_tested, "闭环包含一次答错/retry")
        chk.check(steps < 80, "闭环在步数上限内")
        chk.eq(last.get("phase"), "done", "最终 phase=done")
        chk.eq(last.get("checkin", {}).get("streak"), 1, "streak=1")
        chk.eq(last.get("checkin", {}).get("total_days"), 1, "total_days=1")
        done_total = last.get("total")
        chk.eq(last.get("completed"), done_total, "全部任务 completed")
        chk.eq(done_total, 6, "5 新词 + 1 retry = 6")

        # 4) 完成态幂等 / 只读查询
        outer, again = client.call("self.english.next", chk=chk)
        chk.check(again.get("ok") is True and again.get("phase") == "done", "done 后 next 幂等")
        chk.check(again.get("checkin", {}).get("just_completed") is False,
                  "幂等 next 不再 just_completed")
        chk.eq(again.get("checkin", {}).get("total_days"), 1, "幂等 next 不重复打卡")
        outer, progress = client.call("self.english.progress", chk=chk)
        chk.eq(progress.get("today_checked"), True, "progress today_checked")
        chk.eq(progress.get("streak"), 1, "progress streak=1")
        chk.eq(progress.get("total_days"), 1, "progress total_days=1")
        chk.eq(progress.get("learned_words"), 5, "progress learned_words=5")
        chk.eq(progress.get("grade_words"), 20, "progress grade_words=20")
        outer, today = client.call("self.english.today", chk=chk)
        tasks = today.get("tasks", [])
        chk.eq(len(tasks), done_total, "today tasks 数量")
        chk.check(all(set(t.keys()) == {"position", "type", "kind", "status"} for t in tasks),
                  "today tasks 仅含 position/type/kind/status（不泄露单词）")
        chk.check(all(t.get("status") == "done" for t in tasks), "today tasks 全部 done")
        chk.eq(outer["result"]["nav_count"], nav0, "today/progress 不导航")

        # 5) quiz 阶段 answer 前的非法 next：用新的一天/新用户不必要；此处验证非法答案不改状态
        #    （对 done 态 answer 应返回 not_in_quiz 且 total_days 仍 1）
        outer, bad = client.call("self.english.answer", "1", chk=chk)
        chk.check(bad.get("ok") is False and bad.get("error") == "not_in_quiz",
                  "done 后 answer -> not_in_quiz")
        chk.eq(outer["result"]["nav_count"], nav0, "非法 answer 不导航")

        # 6) 时间未同步：全部工具拒绝、零导航、零打卡
        env = client.send("env synced 0")
        chk.check(env.get("ok") is True and env.get("synced") is False, "env synced 0")
        for tool, arg in [("self.english.open", None), ("self.english.today", None),
                          ("self.english.answer", "1"), ("self.english.next", None),
                          ("self.english.progress", None)]:
            outer, err = client.call(tool, arg, chk=chk)
            chk.eq(outer["result"]["nav_count"], nav0, f"{tool} 时间未同步不导航")
            chk.check(err.get("ok") is False and err.get("error") == "time_not_synced",
                      f"{tool} 时间未同步拒绝")
        env = client.send("env synced 1")
        chk.check(env.get("ok") is True and env.get("synced") is True, "env synced 1")
        outer, progress2 = client.call("self.english.progress", chk=chk)
        chk.eq(progress2.get("total_days"), 1, "时间未同步期间未改变打卡")
        chk.eq(progress2.get("today_checked"), True, "时间恢复后进度仍在")

        # 7) 本地 reset（env 驱动，不是 MCP 工具）
        reset = client.send("env reset")
        chk.check(reset.get("ok") is True, "env reset 2")
        outer, progress3 = client.call("self.english.progress", chk=chk)
        chk.eq(progress3.get("today_checked"), False, "reset 后 today_checked=false")
        chk.eq(progress3.get("total_days"), 0, "reset 后 total_days=0")
        chk.eq(progress3.get("learned_words"), 0, "reset 后 learned_words=0")
    finally:
        try:
            proc.stdin.write("quit\n")
            proc.stdin.flush()
        except Exception:
            pass
        proc.wait(timeout=10)

    audit_sources(project_root, chk)
    if out_path is not None:
        out_path.parent.mkdir(parents=True, exist_ok=True)
        with out_path.open("w", encoding="utf-8") as f:
            for record in transcript:
                f.write(json.dumps(record, ensure_ascii=False, separators=(",", ":")) + "\n")
        print(f"[out] {out_path} ({len(transcript)} records)")
    if chk.failures:
        print(f"ENGLISH MCP SIM: FAIL ({len(chk.failures)} failures / {chk.checks} checks)")
        return 1
    print(f"ENGLISH MCP SIM: PASS ({chk.checks} checks, 0 failures; "
          f"{len(transcript)} transcript records)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--driver", type=Path, default=None, help="已编译的 english_mcp_sim 可执行文件")
    ap.add_argument("--out", type=Path, default=None, help="JSONL transcript 输出路径")
    args = ap.parse_args()
    project_root = Path(__file__).resolve().parent.parent
    with tempfile.TemporaryDirectory(prefix="english_mcp_sim_") as td:
        driver = args.driver if args.driver is not None else compile_driver(project_root, Path(td))
        return run(project_root, driver, args.out)


if __name__ == "__main__":
    sys.exit(main())
