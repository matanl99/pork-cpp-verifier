#pragma once

#include <expected>
#include <filesystem>
#include <fstream>
#include <string>

namespace pork {

// The whole text of a file pork reads (a trust file, a summaries file), or
// why not: it cannot be opened, it is a directory, or reading it failed
// before its end. A file that is read only in part is an error, never a
// shorter text.
inline std::expected<std::string, std::string> readTextFile(const std::string& path) {
  std::error_code ec;
  if (std::filesystem::is_directory(path, ec)) return std::unexpected("it is a directory");
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::unexpected("cannot open it");
  std::string text;
  char buffer[1 << 16];
  // a read error ends the read with badbit (the stream catches what the
  // buffer throws), the end of the file with eofbit only
  while (true) {
    in.read(buffer, sizeof buffer);
    text.append(buffer, static_cast<std::size_t>(in.gcount()));
    if (!in) break;
  }
  if (in.bad() || !in.eof()) return std::unexpected("reading it failed");
  return text;
}

}  // namespace pork
