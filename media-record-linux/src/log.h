// 日志：极简分级输出到 stderr，避免依赖第三方库。
#pragma once

#include <cstdarg>
#include <cstdio>
#include <string>

enum class LogLevel { kError = 0, kWarn = 1, kInfo = 2, kDebug = 3 };

inline LogLevel& log_level() {
  static LogLevel level = LogLevel::kInfo;
  return level;
}

inline bool log_set_level(const std::string& name) {
  if (name == "error") log_level() = LogLevel::kError;
  else if (name == "warn") log_level() = LogLevel::kWarn;
  else if (name == "info") log_level() = LogLevel::kInfo;
  else if (name == "debug") log_level() = LogLevel::kDebug;
  else return false;
  return true;
}

inline void log_msg(LogLevel level, const char* fmt, ...) {
  if (static_cast<int>(level) > static_cast<int>(log_level())) return;
  const char* tag = "[E]";
  switch (level) {
    case LogLevel::kError: tag = "[E]"; break;
    case LogLevel::kWarn:  tag = "[W]"; break;
    case LogLevel::kInfo:  tag = "[I]"; break;
    case LogLevel::kDebug: tag = "[D]"; break;
  }
  std::fprintf(stderr, "%s ", tag);
  va_list ap;
  va_start(ap, fmt);
  std::vfprintf(stderr, fmt, ap);
  va_end(ap);
  std::fputc('\n', stderr);
}

#define LOG_ERROR(...) log_msg(LogLevel::kError, __VA_ARGS__)
#define LOG_WARN(...)  log_msg(LogLevel::kWarn, __VA_ARGS__)
#define LOG_INFO(...)  log_msg(LogLevel::kInfo, __VA_ARGS__)
#define LOG_DEBUG(...) log_msg(LogLevel::kDebug, __VA_ARGS__)
