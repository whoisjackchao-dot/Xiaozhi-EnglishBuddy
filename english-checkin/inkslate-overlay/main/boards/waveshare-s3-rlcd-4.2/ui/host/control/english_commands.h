#ifndef RLCD_UI_HOST_CONTROL_ENGLISH_COMMANDS_H
#define RLCD_UI_HOST_CONTROL_ENGLISH_COMMANDS_H

namespace rlcd_ui {
namespace host {
namespace control {

// 英语打卡控制面（M1/M2）：仅注册 5 个 MCP 工具 self.english.open/today/answer/
// next/progress + 等价串口命令；grade/reset 仅本地串口，不注册为 MCP。
// 在 InitializeControlPlane 现有域之后调用；help 片段追加在末尾。
void RegisterEnglishCommands();
void RegisterEnglishMcpTools();

}  // namespace control
}  // namespace host
}  // namespace rlcd_ui

#endif  // RLCD_UI_HOST_CONTROL_ENGLISH_COMMANDS_H
