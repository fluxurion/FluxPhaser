#pragma once

#include <string>

namespace phaser {

std::string GetAppDataDir();
std::string GetFluxSaiConfigPath();
std::string GetExeDir();
std::string OpenFileDialogSql(const std::string& title = "Import Phasing SQL");
std::string SaveFileDialogSql(const std::string& default_name, const std::string& title = "Export Phasing SQL Update");
bool ReadTextFileUtf8(const std::string& path, std::string& out_content, std::string& out_error);
bool WriteTextFileUtf8(const std::string& path, const std::string& content, std::string& out_error);
bool SetClipboardTextUtf8(const std::string& text);
void AttachParentConsoleForCli();

} // namespace phaser
