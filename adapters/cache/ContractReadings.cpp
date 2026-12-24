#include "ContractReadings.hpp"

#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/Process.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/raw_ostream.h>

namespace pork {

namespace {
// Each part with its length first, so no two lists of parts are one text.
void part(llvm::SHA256& sha, llvm::StringRef text) {
  std::string length = std::to_string(text.size()) + ":";
  sha.update(length);
  sha.update(text);
}
}  // namespace

std::optional<std::string> ContractReadings::key(const std::string& reading, const std::vector<std::string>& programs,
                                                 std::string_view preprocessed) {
  llvm::SHA256 sha;
  part(sha, "pork contract reading 1");
  part(sha, reading);
  for (const std::string& program : programs) {
    std::string found = program;
    if (!llvm::sys::path::is_absolute(program)) {
      auto where = llvm::sys::findProgramByName(program);
      if (!where) return std::nullopt;
      found = *where;
    }
    llvm::SmallString<256> real;
    if (llvm::sys::fs::real_path(found, real)) return std::nullopt;
    llvm::sys::fs::file_status status;
    if (llvm::sys::fs::status(real, status)) return std::nullopt;
    part(sha, real);
    part(sha, std::to_string(status.getSize()));
    part(sha, std::to_string(status.getLastModificationTime().time_since_epoch().count()));
  }
  llvm::StringRef rest(preprocessed.data(), preprocessed.size());
  while (!rest.empty()) {
    auto [line, tail] = rest.split('\n');
    rest = tail;
    // `# 12 "file"`, with flags after it: where the text came from.
    llvm::StringRef marker = line;
    if (marker.consume_front("# ") && !marker.empty() && llvm::isDigit(marker.front())) {
      marker = marker.drop_while(llvm::isDigit);
      if (marker.starts_with(" \"")) continue;
    }
    part(sha, line);
  }
  return llvm::toHex(sha.final(), /*LowerCase=*/true);
}

std::string ContractReadings::path(const std::string& key) const {
  llvm::SmallString<256> p(dir_);
  llvm::sys::path::append(p, "contracts", key.substr(0, 2), key + ".txt");
  return std::string(p);
}

std::optional<std::set<std::string>> ContractReadings::saved(const std::string& key) const {
  if (readNothing_ || dir_.empty()) return std::nullopt;
  auto text = llvm::MemoryBuffer::getFile(path(key));
  if (!text) return std::nullopt;
  llvm::StringRef rest = (*text)->getBuffer();
  // The first line marks a whole file: a file cut short is not read.
  if (!rest.consume_front("pork contract names\n") || !rest.ends_with("end\n")) return std::nullopt;
  rest = rest.drop_back(4);
  std::set<std::string> names;
  while (!rest.empty()) {
    auto [line, tail] = rest.split('\n');
    names.insert(line.str());
    rest = tail;
  }
  return names;
}

void ContractReadings::save(const std::string& key, const std::set<std::string>& names) const {
  if (dir_.empty()) return;
  std::string target = path(key);
  if (llvm::sys::fs::create_directories(llvm::sys::path::parent_path(target))) return;
  // Written beside it and renamed: a reader sees all of it or nothing.
  std::string temp = target + ".tmp" + std::to_string(llvm::sys::Process::getProcessId());
  {
    std::error_code ec;
    llvm::raw_fd_ostream out(temp, ec);
    if (ec) return;
    out << "pork contract names\n";
    for (const std::string& name : names) out << name << "\n";
    out << "end\n";
    out.close();
    if (out.has_error()) {
      out.clear_error();
      llvm::sys::fs::remove(temp);
      return;
    }
  }
  if (llvm::sys::fs::rename(temp, target)) llvm::sys::fs::remove(temp);
}

}  // namespace pork
