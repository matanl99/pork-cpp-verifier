#include "GpuHuntProver.hpp"
#include "ProverProcess.hpp"
#include <charconv>
#include <cstdlib>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>

#ifdef __linux__
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace pork {
GpuHuntProver::~GpuHuntProver() {
#ifdef __linux__
  if (socket_ >= 0) {
    // Let a healthy helper finish releasing OpenCL objects on EOF.
    shutdown(socket_, SHUT_WR);
    pollfd fd{socket_, POLLIN, 0};
    poll(&fd, 1, 100);
    stopWorker();
  }
#endif
}

#ifdef __linux__
void GpuHuntProver::stopWorker() {
  if (socket_ < 0) return;
  close(socket_);
  socket_ = -1;
  // Do not wait for driver teardown on a stuck request.
  int status;
  do {
    status = waitpid(pid_, nullptr, WNOHANG);
  } while (status < 0 && errno == EINTR);
  if (status != 0) return;
  kill(pid_, SIGKILL);
  while (waitpid(pid_, nullptr, 0) < 0 && errno == EINTR) {
  }
}

bool GpuHuntProver::startWorker() {
  int pair[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair)) return false;
  posix_spawn_file_actions_t actions;
  bool init = posix_spawn_file_actions_init(&actions) == 0;
  char mode[] = "--serve";
  char* args[] = {helper_.data(), mode, nullptr};
  // The helper's standard error is the driver's chatter, except when a
  // person asked for the reason a program was outside the search.
  const bool reasons = std::getenv("PORK_GPU_WHY") != nullptr;
  bool started = init && pair[1] > STDOUT_FILENO &&
                 !posix_spawn_file_actions_adddup2(&actions, pair[1], STDIN_FILENO) &&
                 !posix_spawn_file_actions_adddup2(&actions, pair[1], STDOUT_FILENO) &&
                 (reasons || !posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0)) &&
                 !posix_spawn(&pid_, args[0], &actions, nullptr, args, environ);
  if (init) posix_spawn_file_actions_destroy(&actions);
  close(pair[1]);
  if (!started) {
    close(pair[0]);
    return false;
  }
  socket_ = pair[0];
  return true;
}

std::string GpuHuntProver::exchange(const std::string& p) {
  using namespace std::chrono;
  const auto deadline = steady_clock::now() + seconds(5);
  if (socket_ < 0 && !startWorker()) return {};
  std::string request = std::to_string(p.size()) + "\n" + p, reply;
  size_t sent = 0;
  while (reply.size() < 16390) {
    auto left = ceil<milliseconds>(deadline - steady_clock::now()).count();
    if (left <= 0) break;
    bool writing = sent < request.size();
    pollfd fd{socket_, static_cast<short>(writing ? POLLOUT : POLLIN), 0};
    int ready = poll(&fd, 1, static_cast<int>(left));
    if (ready < 0 && errno == EINTR) continue;
    if (ready <= 0 || !(fd.revents & fd.events)) break;
    char buf[4096];
    auto n = writing ? send(socket_, request.data() + sent, request.size() - sent, MSG_DONTWAIT | MSG_NOSIGNAL)
                     : recv(socket_, buf, sizeof buf, MSG_DONTWAIT);
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
    if (n <= 0) break;
    if (writing) sent += n;
    else {
      reply.append(buf, n);
      if (reply.ends_with('\n')) return reply;
    }
  }
  return {};
}
#endif

namespace {
// Parse a bounded tree of integers. Re-emit every number from its value.
// The worker cannot provide declarations, identifiers, or C operators.
// The smallest 64-bit value has no literal in C and is written as a
// fixed expression.
bool initializer(std::string_view& in, std::string& out, unsigned depth=0) {
  if(in.empty()||depth>16)return false;
  if(in.front()=='{'){
    in.remove_prefix(1);out+="{";
    // A union member by position. The name is written here: a<position>.
    if(!in.empty()&&in.front()=='.'){
      in.remove_prefix(1);
      unsigned member;
      auto [end,ec]=std::from_chars(in.data(),in.data()+in.size(),member);
      if(ec!=std::errc{}||member>63||end==in.data()+in.size()||*end!='=')return false;
      in.remove_prefix(end-in.data()+1);
      out+=".a"+std::to_string(member)+"=";
    }
    while(true){
      if(!initializer(in,out,depth+1)||in.empty())return false;
      char sep=in.front();in.remove_prefix(1);
      if(sep=='}'){out+="}";return true;}
      if(sep!=',')return false;
      out+=",";
    }
  }
  std::int64_t n;
  auto [end,ec]=std::from_chars(in.data(),in.data()+in.size(),n);
  if(ec!=std::errc{})return false;
  in.remove_prefix(end-in.data());
  out+=n==INT64_MIN?"(-9223372036854775807-1)":std::to_string(n);
  return true;
}

std::string sampledHarness(const std::string& p,size_t main,size_t call,std::string_view reply){
  if(reply.size()>16384||reply.back()!='\n')return {};
  reply.remove_suffix(1);
  size_t cursor=main,scan=main;
  std::string result=p.substr(0,main);
  constexpr std::string_view marker=" = __VERIFIER_nondet_pork_";
  unsigned count=0;
  while(true){
    auto start=p.find(marker,scan);
    if(start>=call)break;
    // A free value that is assigned, not declared (`pork_a0.size = ...`),
    // is no input of the search: the helper samples it without a reply,
    // and it stays free here.
    auto first=p.find_first_not_of(" \t",p.rfind('\n',start)+1);
    if(p.find(' ',first)==start){scan=start+marker.size();continue;}
    auto end=p.find("();",start+marker.size());
    if(end>=call||reply.empty()||reply.front()!='|'||++count>12)return {};
    if(p.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_",start+marker.size())!=end)return {};
    auto line=p.rfind('\n',start);
    auto name=p.rfind(' ',start-1);
    if(name<=line || name>=start)return {};
    auto id=std::string_view(p).substr(name+1,start-name-1);
    // An input is the receiver, a parameter pork_a<n>, the storage the
    // harness declares for one, pork_a<n>__<part>, or what a reference in
    // an input refers to, pork_r<n>. The helper refuses a program with an
    // input of another name (Structured.hpp, replayed).
    if(id!="self"){
      auto rest=id;
      if(!rest.starts_with("pork_a")&&!rest.starts_with("pork_r"))return {};
      rest.remove_prefix(6);
      auto digits=rest.find_first_not_of("0123456789");
      if(rest.empty()||!digits||(digits!=rest.npos&&!rest.substr(digits).starts_with("__")))return {};
    }
    result.append(p,cursor,start+3-cursor);
    reply.remove_prefix(1);
    if(!initializer(reply,result))return {};
    cursor=end+2;scan=cursor;
  }
  if(!count||!reply.empty())return {};
  return result+p.substr(cursor);
}
}

std::string GpuHuntProver::library(const std::vector<std::string>& contracts, const std::vector<std::string>& includeDirs) {
  std::vector<std::string> files;
  for (const auto& d : includeDirs) files.push_back(d + "/pork_contracts.h");
  files.insert(files.end(), contracts.begin(), contracts.end());
  std::string out = "\n/* pork contract library */\n";
  for (const auto& file : files) {
    auto buf = llvm::MemoryBuffer::getFile(file);
    if (!buf) continue;
    out += "#line 1 \"" + llvm::sys::path::filename(file).str() + "\"\n";
    llvm::StringRef rest = (*buf)->getBuffer();
    while (!rest.empty()) {
      auto [line, tail] = rest.split('\n');
      rest = tail;
      // The helper's compiler has no file system. A line that would name
      // a file becomes empty so that it is not an error there.
      if (line.contains("#include") || line.contains("#embed") || line.contains("#pragma") || line.contains("%:") ||
          line.contains("?\?="))
        line = "";
      out += line.str() + "\n";
    }
  }
  return out.size() > 100000 ? std::string() : out;
}

std::string GpuHuntProver::restrictInputs(const std::string& p, std::string_view reply) {
  // Constrain the original nondeterministic inputs, preserving source lines,
  // contracts, and checks. Only accept the two supported direct call shapes.
  const auto main = p.rfind("\nvoid pork_harness(void)\n{\n");
  const auto call = p.rfind("__entry(");
  if (reply.empty() || main == p.npos || call == p.npos || call <= main) return {};
  if(reply.starts_with("|"))return sampledHarness(p,main,call,reply);
  if(reply.size()>42)return {};
  std::string_view tail(p.data() + call, p.size() - call);
  unsigned count = tail.starts_with("__entry(pork_a0);") ? 1 : tail.starts_with("__entry(pork_a0, pork_a1);") ? 2 : 0;
  if (!count) return {};
  std::string assumptions;
  for (unsigned i = 0; i < count; ++i) {
    std::uint64_t x;
    auto [end, ec] = std::from_chars(reply.data(), reply.data() + reply.size(), x);
    if (ec != std::errc{} || end == reply.data() + reply.size() || *end != (i + 1 == count ? '\n' : ' ')) return {};
    reply.remove_prefix(end - reply.data() + 1);
    const auto name = "pork_a" + std::to_string(i);
    const auto harness = std::string_view(p).substr(main, call - main);
    const bool fp64 = harness.contains("  double " + name + " = __VERIFIER_nondet_pork_double();");
    const bool fp32 = harness.contains("  float " + name + " = __VERIFIER_nondet_pork_float();");
    if (!fp64 && x > UINT32_MAX) return {};
    if (fp64 || fp32) {
      if (fp64 ? ((x >> 52) & 2047) == 2047 : ((x >> 23) & 255) == 255) return {};
      // Compare the object representation, preserving negative zero.
      const auto tmp = "pork_bits" + std::to_string(i);
      assumptions += "  union { " + std::string(fp64 ? "double v; unsigned long long" : "float v; unsigned int") +
                     " u; } " + tmp + " = {" + name + "}; __CPROVER_assume(" + tmp + ".u == " + std::to_string(x) +
                     "ULL);";
    } else {
      assumptions += "  __CPROVER_assume((unsigned int)" + name + " == " + std::to_string(x) + "u);";
    }
  }
  if (!reply.empty()) return {};
  return std::string(p).insert(p.rfind('\n', call) + 1, assumptions);
}

ProofResult GpuHuntProver::prove(const std::string& p) {
  auto skip = []() -> ProofResult { return std::unexpected(ProverError{"no confirmed GPU finding"}); };
  if (!isProofProgram(p) || p.size() > 393216 || p.find("__entry(") == p.npos) {
    ++unsupported;
    return skip();
  }
  std::unique_lock lock(device_);
  if (disabled_ || helper_.empty()) {
    ++unavailable;
    return skip();
  }
#ifdef __linux__
  auto answer = exchange(p + library_);
  std::string replay;
  if (answer.starts_with("H ") || answer.starts_with("N ")) {
    // H: the kernel came from the helper's cache. Every answer can follow it.
    if (answer[0] == 'H') ++reused;
    auto payload = std::string_view(answer).substr(2);
    if (payload == "unsupported\n") {
      ++unsupported;
      return skip();
    }
    if (payload == "nothing\n") {
      ++nothing;
      return skip();
    }
    if (payload == "miss\n") {
      ++misses;
      return skip();
    }
    replay = restrictInputs(p, payload);
  }
  if (replay.empty()) {
    ++unavailable;
    disabled_ = true;
    stopWorker();
    return skip();
  }
  lock.unlock();
#else
  process::TempFile src, out, err;
  if (!process::writeProgram(src, p + library_, "", serial_) || !process::makeTemp(out, "out") || !process::makeTemp(err, "err")) {
    ++unavailable;
    return skip();
  }
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, out.path.str(), err.path.str()};
  auto rc = process::run("OpenCL hunt", helper_, {helper_, src.path.str()}, redirects, {5, 0, process::proofLabel(p)});
  if (!rc || *rc != 0) {
    if (rc && *rc == 2) ++unsupported;
    else if (rc && *rc == 5) ++nothing;
    else if (rc && *rc == 3) ++misses;
    else {
      ++unavailable;
      disabled_ = true;
    }
    return skip();
  }
  lock.unlock();
  auto answer = llvm::MemoryBuffer::getFile(out.path);
  if (!answer) return skip();
  auto replay = restrictInputs(p, (*answer)->getBuffer());
  if (replay.empty()) {
    ++unavailable;
    return skip();
  }
#endif
  ++candidates;
  auto result = cbmc_.prove(replay);
  // A crash/retry note belongs to the constrained program. Let the ordinary
  // prover own the original verdict and its cache policy in this case.
  if (!result || result->empty() || !cbmc_.noteFor(replay).empty()) return skip();
  return result;
}
} // namespace pork
