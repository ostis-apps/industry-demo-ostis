#pragma once

#include <chrono>
#include <ctime>
#include <fstream>
#include <string>

namespace utils
{
inline void AppendLog(std::string const & file, std::string const & line)
{
  std::ofstream out(file, std::ios::app);   // <-- дозапись, не перезапись
  if (!out.is_open())
    return;
  auto const now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
  out << "[" << buf << "] " << line << "\n";
}
}  // namespace utils
