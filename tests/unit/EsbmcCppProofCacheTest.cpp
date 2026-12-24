#include "CppProofCache.hpp"

#include <gtest/gtest.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/raw_ostream.h>

#include <fstream>
#include <set>
#include <thread>

using namespace pork::esbmc_cpp;

namespace {

Query query(const std::string& body = "return 0;") {
  Query q;
  q.program = "extern \"C\" int pork_cpp_probe() { " + body + " }\n";
  return q;
}

ProofContext context() { return {"test-domain-v1", "1", "x86_64-unknown-linux-gnu", {"c++23"}}; }

ToolIdentity someTool() { return {"/opt/esbmc", "ESBMC version 0.0.0 scripted", 100, 200}; }

std::string read(const std::string& path) {
  auto buffer = llvm::MemoryBuffer::getFile(path, false, false);
  return buffer ? (*buffer)->getBuffer().str() : std::string();
}

void write(const std::string& path, const std::string& text) {
  std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

class EsbmcCppProofCache : public ::testing::Test {
 protected:
  llvm::SmallString<128> dir_;
  void SetUp() override { ASSERT_FALSE(llvm::sys::fs::createUniqueDirectory("pork-cppcache", dir_)); }
  void TearDown() override { llvm::sys::fs::remove_directories(dir_); }

  std::string in(const std::string& name) const {
    llvm::SmallString<128> path(dir_);
    llvm::sys::path::append(path, name);
    return std::string(path);
  }
  std::string cacheDir() const { return in("cache"); }

  // A tool that answers every run the way a complete proof needs, states
  // `version`, and writes one line per run (not per --version) to "calls".
  Options tool(const std::string& version = "0.0.0", const std::string& safety = "ok") {
    std::string path = in("esbmc");
    write(path,
          "#!/bin/sh\n"
          "if [ \"$1\" = --version ]; then echo 'ESBMC version " + version + " scripted'; exit 0; fi\n"
          "echo run >> '" + in("calls") + "'\n"
          "src=\"$1\"\nfn=\"$5\"\n"
          "marker=$(grep -o '\"pork_cpp_[a-z]*_[0-9a-f_]*\"' \"$src\" | tr -d '\"' | tail -n 1)\n"
          "ok() { echo \"Parsing $src\"; echo; echo '** Results:'; echo \"$src, function $fn\";\n"
          "  echo \"  PASSED  [$fn.assertion.1]  line 4  $marker\"; echo; echo '** 0 of 1 properties failed, 1 passed';\n"
          "  echo; echo 'VERIFICATION SUCCESSFUL'; echo 'ESBMC version " + version + " scripted'; exit 0; }\n"
          "bare() { echo 'VERIFICATION SUCCESSFUL'; echo 'ESBMC version " + version + " scripted'; exit 0; }\n"
          "reached() { echo \"Parsing $src\"; echo 'Violated property:'; echo \"  file $src line 4 column 3 function $fn\";\n"
          "  echo \"  $marker\"; echo '  0'; echo; echo '** Results:'; echo \"$src, function $fn\";\n"
          "  echo \"  FAILED  [$fn.assertion.1]  line 4  $marker\"; echo; echo '** 1 of 1 properties failed';\n"
          "  echo; echo 'VERIFICATION FAILED'; echo 'ESBMC version " + version + " scripted'; exit 1; }\n"
          "case \"$marker\" in pork_cpp_safety_*) " + safety + ";; *) reached;; esac\n");
    EXPECT_FALSE(llvm::sys::fs::setPermissions(path, llvm::sys::fs::all_all));
    Options options;
    options.esbmc = path;
    options.timeoutSeconds = 20;
    return options;
  }

  unsigned calls() const {
    std::ifstream file(in("calls"));
    unsigned n = 0;
    for (std::string line; std::getline(file, line);) ++n;
    return n;
  }

  unsigned files(const std::string& part) const {
    unsigned n = 0;
    std::error_code ec;
    for (llvm::sys::fs::recursive_directory_iterator it(cacheDir() + "/standalone-cpp/" + part, ec), end;
         !ec && it != end; it.increment(ec))
      if (!llvm::sys::fs::is_directory(it->path())) ++n;
    return n;
  }
};

}  // namespace

TEST(EsbmcCppProofSubject, EveryPartOfTheQuestionIsInTheKey) {
  Options options;
  std::set<std::string> keys;
  auto add = [&](const Query& q, const Options& o, const ProofContext& c, const ToolIdentity& t) {
    auto subject = describe(q, o, c, t);
    ASSERT_TRUE(subject);
    EXPECT_TRUE(keys.insert(subject->key).second) << "a change left the key unchanged: " << keys.size();
    EXPECT_EQ(subject->key.size(), 64u);
  };
  add(query(), options, context(), someTool());

  Query q = query("return 1;");
  add(q, options, context(), someTool());  // the typed code
  q = query();
  q.flags = {"-D", "N=1"};
  add(q, options, context(), someTool());  // a macro
  q.flags = {"-D", "N=2"};
  add(q, options, context(), someTool());
  q.flags = {"--unsigned-overflow-check"};
  add(q, options, context(), someTool());  // a check setting
  q = query();
  q.unwind = 2;
  add(q, options, context(), someTool());
  q = query();
  q.expectedAssertions = {"a requirement"};
  add(q, options, context(), someTool());  // the requirements
  q = query();
  q.returns = 2;
  q.pathVariable = "path";
  add(q, options, context(), someTool());
  q = query();
  q.witnessBound = 4;
  add(q, options, context(), someTool());

  ProofContext c = context();
  c.domain = "test-domain-v2";
  add(query(), options, c, someTool());
  c = context();
  c.modelVersion = "2";
  add(query(), options, c, someTool());
  c = context();
  c.target = "aarch64-unknown-linux-gnu";
  add(query(), options, c, someTool());
  c = context();
  c.buildChoices = {"c++23", "wrapping overflow"};
  add(query(), options, c, someTool());

  Options o = options;
  o.solver = "z3";
  add(query(), o, context(), someTool());

  ToolIdentity t = someTool();
  t.version = "ESBMC version 0.0.1 scripted";
  add(query(), options, context(), t);
  t = someTool();
  t.size = 101;
  add(query(), options, context(), t);
  t = someTool();
  t.modified = 201;
  add(query(), options, context(), t);
}

TEST(EsbmcCppProofSubject, TheLimitsAreNotInTheKey) {
  Options options;
  auto plain = describe(query(), options, context(), someTool());
  options.timeoutSeconds = 7;
  options.memoryLimitMB = 512;
  auto limited = describe(query(), options, context(), someTool());
  ASSERT_TRUE(plain && limited);
  EXPECT_EQ(plain->key, limited->key);
  EXPECT_EQ(plain->runs, 2u);
}

TEST(EsbmcCppProofSubject, FieldsCannotBeMovedBetweenEachOther) {
  ProofContext a = context(), b = context();
  a.domain = "d\ntarget 1\nx";
  b.target = "x";
  auto first = describe(query(), {}, a, someTool());
  auto second = describe(query(), {}, b, someTool());
  ASSERT_TRUE(first && second);
  EXPECT_NE(first->key, second->key);
  a = context();
  b = context();
  a.buildChoices = {"ab", "c"};
  b.buildChoices = {"a", "bc"};
  EXPECT_NE(describe(query(), {}, a, someTool())->key, describe(query(), {}, b, someTool())->key);
}

TEST(EsbmcCppProofSubject, AQuestionThatCannotBePreparedHasNoKey) {
  Query q = query();
  q.flags = {"--no-bounds-check"};
  EXPECT_FALSE(describe(q, {}, context(), someTool()));
  ToolIdentity unknown = someTool();
  unknown.version.clear();
  EXPECT_FALSE(describe(query(), {}, context(), unknown));
}

TEST_F(EsbmcCppProofCache, AColdCacheAsksAndAWarmOneDoesNot) {
  Options options = tool();
  ProofCache cache({cacheDir()});
  auto cold = ask(query(), options, context(), cache);
  EXPECT_TRUE(cold.result.proved()) << cold.result.detail;
  EXPECT_FALSE(cold.fromCache);
  EXPECT_EQ(calls(), 2u);
  EXPECT_EQ(cache.stored(), 1u);
  EXPECT_EQ(files("proofs"), 1u);

  ProofCache later({cacheDir()});
  auto warm = ask(query(), options, context(), later);
  EXPECT_TRUE(warm.result.proved());
  EXPECT_TRUE(warm.fromCache);
  EXPECT_EQ(warm.result.identity, cold.result.identity);
  EXPECT_EQ(warm.result.toolVersion, cold.result.toolVersion);
  EXPECT_EQ(calls(), 2u);
  EXPECT_EQ(later.hits(), 1u);
  EXPECT_EQ(later.misses(), 0u);
}

TEST_F(EsbmcCppProofCache, AChangeOfCodeMacroContextOrLimitsOfTheChecks) {
  Options options = tool();
  ProofCache cache({cacheDir()});
  ASSERT_TRUE(ask(query(), options, context(), cache).result.proved());
  ASSERT_EQ(calls(), 2u);

  EXPECT_FALSE(ask(query("return 2;"), options, context(), cache).fromCache);
  Query macro = query();
  macro.flags = {"-D", "N=1"};
  EXPECT_FALSE(ask(macro, options, context(), cache).fromCache);
  Query checks = query();
  checks.flags = {"--unsigned-overflow-check"};
  EXPECT_FALSE(ask(checks, options, context(), cache).fromCache);
  ProofContext other = context();
  other.domain = "test-domain-v2";
  EXPECT_FALSE(ask(query(), options, other, cache).fromCache);
  EXPECT_EQ(calls(), 10u);

  // A proof holds whatever the limits were.
  options.timeoutSeconds = 5;
  options.memoryLimitMB = 2048;
  EXPECT_TRUE(ask(query(), options, context(), cache).fromCache);
  EXPECT_TRUE(ask(macro, options, context(), cache).fromCache);
  EXPECT_EQ(calls(), 10u);
}

TEST_F(EsbmcCppProofCache, AnotherVersionOfTheToolIsAskedAgain) {
  ProofCache cache({cacheDir()});
  Options first = tool("1.0.0");
  ASSERT_TRUE(ask(query(), first, context(), cache).result.proved());
  EXPECT_TRUE(ask(query(), first, context(), cache).fromCache);
  auto next = ask(query(), tool("1.0.1"), context(), cache);
  EXPECT_TRUE(next.result.proved());
  EXPECT_FALSE(next.fromCache);
  EXPECT_EQ(calls(), 4u);
  EXPECT_EQ(files("proofs"), 2u);
}

TEST_F(EsbmcCppProofCache, ASavedProofDoesNotReplaceAMissingOrBrokenTool) {
  Options options = tool();
  ProofCache cache({cacheDir()});
  ASSERT_TRUE(ask(query(), options, context(), cache).result.proved());

  // The same file name, but a tool that proves nothing.
  auto broken = ask(query(), tool("0.0.0", "bare"), context(), cache);
  EXPECT_FALSE(broken.result.proved());
  EXPECT_FALSE(broken.fromCache);

  ASSERT_FALSE(llvm::sys::fs::remove(in("esbmc")));
  auto missing = ask(query(), options, context(), cache);
  EXPECT_EQ(missing.result.status, Status::toolError);
  EXPECT_FALSE(missing.fromCache);
}

TEST_F(EsbmcCppProofCache, OnlyACompleteProofIsSaved) {
  ProofCache cache({cacheDir()});
  auto refused = ask(query(), tool("0.0.0", "bare"), context(), cache);
  EXPECT_EQ(refused.result.status, Status::toolError);
  auto finding = ask(query(), tool("0.0.0", "reached"), context(), cache);
  EXPECT_FALSE(finding.result.proved());
  EXPECT_EQ(cache.stored(), 0u);
  EXPECT_EQ(files("proofs"), 0u);

  // save() itself refuses everything but the complete proof of the subject.
  Options options = tool();
  auto id = identify(options.esbmc);
  ASSERT_TRUE(id);
  auto subject = describe(query(), options, context(), *id);
  ASSERT_TRUE(subject);
  Result proof = ask(query(), options);
  ASSERT_TRUE(proof.proved()) << proof.detail;

  Result r = proof;
  r.status = Status::interrupted;
  EXPECT_FALSE(cache.save(*subject, r));
  r = proof;
  r.answers.pop_back();
  EXPECT_FALSE(cache.save(*subject, r)) << "a witness is missing";
  r = proof;
  r.answers.clear();
  EXPECT_FALSE(cache.save(*subject, r));
  r = proof;
  r.answers.back().cls = AnswerClass::missingWitness;
  EXPECT_FALSE(cache.save(*subject, r));
  r = proof;
  r.answers.front().cls = AnswerClass::verifiedWitness;
  EXPECT_FALSE(cache.save(*subject, r));
  r = proof;
  r.identity = "0000000000000000";
  EXPECT_FALSE(cache.save(*subject, r)) << "the proof of another question";
  r = proof;
  r.toolVersion = "ESBMC version 9.9.9 scripted";
  EXPECT_FALSE(cache.save(*subject, r)) << "the proof of another tool";
  r = proof;
  r.answers.back().toolVersion.clear();
  EXPECT_FALSE(cache.save(*subject, r));
  EXPECT_FALSE(cache.save(*describe(query("return 3;"), options, context(), *id), proof));
  EXPECT_EQ(files("proofs"), 0u);
  EXPECT_FALSE(cache.find(*subject));

  EXPECT_TRUE(cache.save(*subject, proof));
  EXPECT_TRUE(cache.find(*subject));
}

TEST_F(EsbmcCppProofCache, ProvingAgainReadsNothingAndStillSaves) {
  Options options = tool();
  ProofCache again({cacheDir(), true});
  EXPECT_FALSE(ask(query(), options, context(), again).fromCache);
  EXPECT_FALSE(ask(query(), options, context(), again).fromCache);
  EXPECT_EQ(calls(), 4u);
  EXPECT_EQ(again.hits(), 0u);
  EXPECT_EQ(again.stored(), 2u);

  ProofCache reading({cacheDir()});
  EXPECT_TRUE(ask(query(), options, context(), reading).fromCache);
  EXPECT_EQ(calls(), 4u);
}

TEST_F(EsbmcCppProofCache, ACutOffOrForeignFileIsNoProof) {
  Options options = tool();
  ProofCache cache({cacheDir()});
  auto id = identify(options.esbmc);
  ASSERT_TRUE(id);
  auto subject = describe(query(), options, context(), *id);
  auto other = describe(query("return 4;"), options, context(), *id);
  ASSERT_TRUE(subject && other);
  ASSERT_TRUE(ask(query(), options, context(), cache).result.proved());
  ASSERT_TRUE(ask(query("return 4;"), options, context(), cache).result.proved());
  const std::string path = cache.pathOf(*subject);
  const std::string whole = read(path);
  ASSERT_FALSE(whole.empty());

  for (std::size_t keep : {std::size_t{0}, std::size_t{10}, whole.size() / 2, whole.size() - 1}) {
    write(path, whole.substr(0, keep));
    EXPECT_FALSE(cache.find(*subject)) << keep;
  }
  write(path, whole + "x");
  EXPECT_FALSE(cache.find(*subject));
  // The proof of another question under this name.
  write(path, read(cache.pathOf(*other)));
  EXPECT_FALSE(cache.find(*subject));
  // An answer in the format of the ordinary prover's cache.
  write(path, "{\"failures\":[],\"format\":6,\"seconds\":0.1}");
  EXPECT_FALSE(cache.find(*subject));
  // An interrupted writer leaves a temporary file beside it.
  ASSERT_FALSE(llvm::sys::fs::remove(path));
  write(path + ".tmp-12345678", whole);
  EXPECT_FALSE(cache.find(*subject));

  unsigned before = calls();
  auto repaired = ask(query(), options, context(), cache);
  EXPECT_TRUE(repaired.result.proved());
  EXPECT_FALSE(repaired.fromCache);
  EXPECT_EQ(calls(), before + 2);
  EXPECT_EQ(read(path), whole);
  EXPECT_TRUE(cache.find(*subject));
}

TEST_F(EsbmcCppProofCache, AnswersSavedByOtherProversAreNotRead) {
  Options options = tool("0.0.0", "bare");
  // A directory filled the way the ordinary cache and the winner files of
  // the race are, and nothing below standalone-cpp.
  ASSERT_FALSE(llvm::sys::fs::create_directories(cacheDir() + "/ab"));
  ASSERT_FALSE(llvm::sys::fs::create_directories(cacheDir() + "/winners"));
  write(cacheDir() + "/ab/" + std::string(64, 'a') + ".json", "{\"failures\":[],\"format\":6,\"seconds\":0.1}");
  write(cacheDir() + "/winners/" + std::string(64, 'b') + ".txt", "v1 cbmc:bitwuzla growth=0\n");
  ProofCache cache({cacheDir()});
  auto answer = ask(query(), options, context(), cache);
  EXPECT_FALSE(answer.result.proved());
  EXPECT_FALSE(answer.fromCache);
  EXPECT_EQ(calls(), 1u);
}

TEST_F(EsbmcCppProofCache, CompetingWorkersLeaveOneWholeProof) {
  Options options = tool();
  ProofCache cache({cacheDir()});
  std::vector<std::thread> workers;
  std::atomic<unsigned> proved = 0;
  for (int i = 0; i < 8; ++i)
    workers.emplace_back([&] {
      // Two questions, so that workers write the same file and others.
      for (const char* body : {"return 0;", "return 5;"})
        if (ask(query(body), options, context(), cache).result.proved()) ++proved;
    });
  for (auto& worker : workers) worker.join();
  EXPECT_EQ(proved, 16u);
  EXPECT_EQ(cache.hits() + cache.misses(), 16u);
  EXPECT_EQ(files("proofs"), 2u) << "a temporary file was left behind";

  unsigned before = calls();
  ProofCache later({cacheDir()});
  EXPECT_TRUE(ask(query(), options, context(), later).fromCache);
  EXPECT_TRUE(ask(query("return 5;"), options, context(), later).fromCache);
  EXPECT_EQ(calls(), before);
}

TEST_F(EsbmcCppProofCache, APreferenceNamesOnlyAConfiguredParticipant) {
  ProofCache::Options options{cacheDir()};
  WinnerPreference preference(options, "/src/a.cpp", "c:@F@half#I#");
  EXPECT_FALSE(preference.read({"esbmc-cpp-native:bitwuzla"}));
  ASSERT_TRUE(preference.save("esbmc-cpp-native:bitwuzla"));
  EXPECT_EQ(preference.read({"cbmc:minisat", "esbmc-cpp-native:bitwuzla"}), "esbmc-cpp-native:bitwuzla");
  EXPECT_FALSE(preference.read({"cbmc:minisat"}));
  EXPECT_FALSE(preference.read({}));
  EXPECT_FALSE(WinnerPreference(options, "/src/b.cpp", "c:@F@half#I#").read({"esbmc-cpp-native:bitwuzla"}));
  EXPECT_FALSE(WinnerPreference(options, "/src/a.cpp", "c:@F@other#I#").read({"esbmc-cpp-native:bitwuzla"}));

  // A later winner replaces it.
  ASSERT_TRUE(preference.save("cbmc:minisat"));
  EXPECT_EQ(preference.read({"cbmc:minisat", "esbmc-cpp-native:bitwuzla"}), "cbmc:minisat");

  EXPECT_FALSE(preference.save(""));
  EXPECT_FALSE(preference.save("two words"));
  EXPECT_FALSE(preference.save("a\nv1 b"));
  write(preference.path(), "v1 cbmc:minisat\nv1 esbmc-cpp-native:bitwuzla\n");
  EXPECT_FALSE(preference.read({"cbmc:minisat", "esbmc-cpp-native:bitwuzla"}));
  write(preference.path(), "v2 cbmc:minisat\n");
  EXPECT_FALSE(preference.read({"cbmc:minisat"}));

  // A run that reads nothing has no preference, and may still leave one.
  WinnerPreference again({cacheDir(), true}, "/src/a.cpp", "c:@F@half#I#");
  ASSERT_TRUE(again.save("cbmc:minisat"));
  EXPECT_FALSE(again.read({"cbmc:minisat"}));
  EXPECT_EQ(preference.read({"cbmc:minisat"}), "cbmc:minisat");
}

TEST_F(EsbmcCppProofCache, APreferenceIsNeverAProof) {
  // Every function has a preference for the standalone participant, and
  // the tool proves nothing.
  Options options = tool("0.0.0", "bare");
  ProofCache::Options where{cacheDir()};
  ASSERT_TRUE(WinnerPreference(where, "/src/a.cpp", "c:@F@half#I#").save("esbmc-cpp-native:bitwuzla"));
  EXPECT_EQ(files("winners"), 1u);
  EXPECT_EQ(files("proofs"), 0u);
  ProofCache cache(where);
  auto answer = ask(query(), options, context(), cache);
  EXPECT_FALSE(answer.result.proved());
  EXPECT_FALSE(answer.fromCache);
  EXPECT_EQ(calls(), 1u);
  EXPECT_EQ(files("proofs"), 0u);
}
