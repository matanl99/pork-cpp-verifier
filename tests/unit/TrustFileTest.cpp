#include "TrustFile.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <sstream>

TEST(TrustFile, OneNamePerLineWithCommentsAndWhitespace) {
  std::istringstream in(
      "# betrodda\n"
      "std::fabs\n"
      "\n"
      "  hypot  # libm\n"
      "\tstd::clamp\r\n");
  EXPECT_EQ(pork::parseTrustList(in).names,
            (std::set<std::string>{"std::fabs", "hypot", "std::clamp"}));
}

TEST(TrustFile, TypeLinesGoToTypes) {
  std::istringstream in(
      "type std::optional\n"
      "type   std::variant  # flera blanksteg\n"
      "std::optional::*\n");
  auto list = pork::parseTrustList(in);
  EXPECT_EQ(list.types, (std::set<std::string>{"std::optional", "std::variant"}));
  EXPECT_EQ(list.names, (std::set<std::string>{"std::optional::*"}));
}

TEST(TrustFile, ArgumentsLinesAreTrustedAndWriteOnlyArguments) {
  std::istringstream in(
      "arguments lib::lookup\n"
      "arguments   lib::Table::*  # alla medlemmar\n"
      "lib::bump\n");
  auto list = pork::parseTrustList(in);
  EXPECT_EQ(list.names, (std::set<std::string>{"lib::lookup", "lib::Table::*", "lib::bump"}));
  EXPECT_TRUE(list.writesOnlyArguments("lib::lookup"));
  EXPECT_TRUE(list.writesOnlyArguments("lib::Table::find"));
  EXPECT_FALSE(list.writesOnlyArguments("lib::bump"));
}

TEST(TrustFile, MissingFileIsError) {
  auto r = pork::loadTrustList("/nonexistent/pork-trust.txt");
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error(), "cannot read trust file '/nonexistent/pork-trust.txt': cannot open it");
}

TEST(TrustFile, MergeAddsEveryKind) {
  std::istringstream a("std::fabs\ntype std::optional\n"), b("arguments lib::lookup\nstd::clamp\n");
  auto list = pork::parseTrustList(a);
  pork::mergeTrustList(list, pork::parseTrustList(b));
  EXPECT_EQ(list.names, (std::set<std::string>{"std::fabs", "std::clamp", "lib::lookup"}));
  EXPECT_EQ(list.types, (std::set<std::string>{"std::optional"}));
  EXPECT_EQ(list.argumentsOnly, (std::set<std::string>{"lib::lookup"}));
}

// Spärr: den inbyggda std-trust får inte betro trådar eller
// exekveringspolicyer (STN-169). De ska fortsätta underkännas; läggs de till
// av bekvämlighet faller det här testet. std::function betros bara med de
// medlemmar STN-199 nämner: inte en joker, inte target.
TEST(BuiltinStdTrust, LeavesOutFunctionThreadsAndPolicies) {
  const pork::TrustList list = pork::builtinStdTrust();
  ASSERT_TRUE(list.types.contains("std::vector"));
  ASSERT_TRUE(list.names.contains("std::vector::*"));
  for (const auto* set : {&list.names, &list.types, &list.argumentsOnly})
    for (const std::string& entry : *set) {
      for (const char* banned : {"std::thread", "std::async", "std::jthread"})
        EXPECT_FALSE(entry == banned || entry.starts_with(std::string(banned) + "::")) << entry;
      EXPECT_FALSE(entry == "std::function::*") << entry;
      EXPECT_FALSE(entry.starts_with("std::execution")) << entry;
      EXPECT_FALSE(entry == "std::*") << entry;
    }
  // Funktionerna i spärren betros inte heller genom en joker.
  for (const char* f : {"std::function::target", "std::function::target_type", "std::thread::thread", "std::async",
                        "std::jthread::jthread", "std::execution::par"})
    EXPECT_FALSE(list.trustsFunction(f)) << f;
}

// STN-173: `view U S` med S std::basic_string_view eller std::span.
TEST(TrustFile, ViewLinesGoToViews) {
  std::istringstream in(
      "view leveldb::Slice std::basic_string_view\n"
      "view double_conversion::Vector std::span  # skrivbar\n");
  pork::TrustList list = pork::parseTrustList(in);
  EXPECT_EQ(list.views, (std::map<std::string, std::string>{{"leveldb::Slice", "std::basic_string_view"},
                                                            {"double_conversion::Vector", "std::span"}}));
  EXPECT_TRUE(list.names.empty());
  EXPECT_TRUE(list.problems.empty());
}

TEST(TrustFile, MalformedViewLinesAreProblems) {
  std::istringstream in(
      "view leveldb::Slice\n"
      "view X std::vector\n"
      "view X std::span extra\n");
  pork::TrustList list = pork::parseTrustList(in);
  EXPECT_TRUE(list.views.empty());
  EXPECT_EQ(list.problems.size(), 3u);
}

// STN-180: `fields C`, one class per line; not a trusted function.
TEST(TrustFile, FieldsLinesGoToFields) {
  std::istringstream in(
      "fields Json::Value\n"
      "fields  fmt::detail::buffer  # tag\n");
  pork::TrustList list = pork::parseTrustList(in);
  EXPECT_EQ(list.fields, (std::set<std::string>{"Json::Value", "fmt::detail::buffer"}));
  EXPECT_TRUE(list.names.empty());
  EXPECT_TRUE(list.problems.empty());
  EXPECT_TRUE(list.assumesFields("Json::Value"));
  EXPECT_FALSE(list.assumesFields("Json::Reader"));
  list.allFields = true;
  EXPECT_TRUE(list.assumesFields("Json::Reader"));
}

TEST(TrustFile, MalformedFieldsLinesAreProblems) {
  std::istringstream in("fields A B\n");
  pork::TrustList list = pork::parseTrustList(in);
  EXPECT_TRUE(list.fields.empty());
  EXPECT_EQ(list.problems.size(), 1u);
}

// STN-207: `queue C`, one interface per line; not a trusted function.
TEST(TrustFile, QueueLinesGoToQueues) {
  std::istringstream in(
      "queue net::IDataOut\n"
      "queue  IAudit  # tag\n"
      "queue A B\n");
  pork::TrustList list = pork::parseTrustList(in);
  EXPECT_EQ(list.queues, (std::set<std::string>{"net::IDataOut", "IAudit"}));
  EXPECT_TRUE(list.names.empty());
  EXPECT_EQ(list.problems.size(), 1u);
  pork::TrustList into;
  pork::mergeTrustList(into, list);
  EXPECT_EQ(into.queues, list.queues);
}

TEST(TrustFile, MergeAddsFields) {
  pork::TrustList into, more;
  more.fields.insert("C");
  more.allFields = true;
  pork::mergeTrustList(into, more);
  EXPECT_EQ(into.fields, (std::set<std::string>{"C"}));
  EXPECT_TRUE(into.allFields);
}

TEST(TrustFile, ADirectoryIsAnErrorNotAnEmptyList) {
  auto r = pork::loadTrustList(std::filesystem::temp_directory_path().string());
  ASSERT_FALSE(r.has_value());
  EXPECT_TRUE(r.error().ends_with(": it is a directory")) << r.error();
}
