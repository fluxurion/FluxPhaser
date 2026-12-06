#pragma once

#include <string>

namespace phaser {

std::string GetAppDataDir();
std::string GetExeDir();
std::string OpenFileDialogSql(const std::string& title = "Open SQL File");
std::string SaveFileDialogSql(const std::string& default_name, const std::string& title = "Export SQL File");
bool ReadTextFileUtf8(const std::string& path, std::string& out_content, std::string& out_error);
bool WriteTextFileUtf8(const std::string& path, const std::string& content, std::string& out_error);
bool SetClipboardTextUtf8(const std::string& text);
std::string GetClipboardTextUtf8();
void AttachParentConsoleForCli();

} // namespace phaser
