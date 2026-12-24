// One worker per Silver run. Translate only straight-line scalar
// expressions from the generated C AST. Never pass input source to OpenCL.
#define CL_TARGET_OPENCL_VERSION 120
#include <CL/cl.h>
#include <algorithm>
#include <source_location>
#include <bit>
#include <limits>
#include <clang/AST/Expr.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/Support/VirtualFileSystem.h>
#include <iostream>
#include <list>
#include <llvm/Support/MemoryBuffer.h>
#include <map>
#include <set>
#include <clang/AST/RecordLayout.h>
#include <string>
#include <vector>

using namespace clang;
using std::string;

namespace {
struct Unsupported {};
// A program the search could run, but with nothing an input could fail.
struct Nothing {};
struct DeviceError {};
// Why the last program was outside the search. Diagnostic text only: it
// goes to stderr and never into a reply.
string why;
void require(bool ok, const char* what = nullptr, std::source_location at = std::source_location::current()) {
  if (ok) return;
  if (what) why = what;
  else if (why.empty()) {
    llvm::StringRef file = at.file_name();
    why = ("a limit or form checked at " + file.substr(file.find_last_of('/') + 1) + ":" + llvm::Twine(at.line())).str();
  }
  throw Unsupported{};
}
[[noreturn]] void reject(const ASTContext& ctx, const Stmt* s, llvm::StringRef detail = "") {
  auto at = ctx.getSourceManager().getPresumedLoc(s->getBeginLoc());
  llvm::StringRef file = at.isValid() ? at.getFilename() : "?";
  why = (llvm::Twine(s->getStmtClassName()) + (detail.empty() ? "" : " ") + detail + " at " +
         file.substr(file.find_last_of('/') + 1) + ":" + llvm::Twine(at.isValid() ? at.getLine() : 0)).str();
  throw Unsupported{};
}

struct Lower {
  ASTContext& ctx;
  std::map<const ValueDecl*, string> vars;
  string body;
  unsigned next = 0, checks = 0;

  string type(QualType t) const {
    if (t->isSpecificBuiltinType(BuiltinType::Float)) return "float";
    if (t->isSpecificBuiltinType(BuiltinType::Double)) return "double";
    require(t->isIntegerType() && !t->isBooleanType());
    string sign = t->isUnsignedIntegerType() ? "u" : "";
    switch (ctx.getIntWidth(t)) {
    case 8:
      return sign + "char";
    case 16:
      return sign + "short";
    case 32:
      return sign + "int";
    case 64:
      return sign + "long";
    default:
      throw Unsupported{};
    }
  }

  string temp(const string& ty, const string& rhs) {
    require(++next <= 256);
    string name = "t" + std::to_string(next);
    body += ty + " " + name + " = (" + ty + ")(" + rhs + ");\n";
    return name;
  }

  void check(const string& bad) {
    ++checks;
    body += "if (" + bad + ") return 1;\n";
  }

  string expr(const Expr* e) {
    require(e);
    e = e->IgnoreParens();
    if (auto* d = dyn_cast<DeclRefExpr>(e)) {
      auto it = vars.find(d->getDecl());
      require(it != vars.end());
      return it->second;
    }
    if (auto* f = dyn_cast<FloatingLiteral>(e)) {
      auto t = type(f->getType());
      return temp(t, "as_" + t + "(" + std::to_string(f->getValue().bitcastToAPInt().getZExtValue()) +
                         (t == "double" ? "UL)" : "U)"));
    }
    if (auto* n = dyn_cast<IntegerLiteral>(e)) {
      require(n->getValue().getBitWidth() <= 64);
      return temp(type(n->getType()), std::to_string(n->getValue().getZExtValue()) + "UL");
    }
    if (auto* c = dyn_cast<CastExpr>(e)) {
      require(c->getCastKind() == CK_FloatingCast || c->getCastKind() == CK_IntegralToFloating ||
              c->getCastKind() == CK_IntegralCast || c->getCastKind() == CK_NoOp ||
              c->getCastKind() == CK_LValueToRValue);
      auto x = expr(c->getSubExpr());
      return temp(type(c->getType()), x);
    }
    if (auto* s = dyn_cast<StmtExpr>(e)) {
      auto* block = s->getSubStmt();
      require(!block->body_empty());
      for (auto* child : block->body()) {
        if (child == block->body_back()) return expr(dyn_cast<Expr>(child));
        stmt(child);
      }
    }
    if (auto* u = dyn_cast<UnaryOperator>(e)) {
      auto x = expr(u->getSubExpr());
      switch (u->getOpcode()) {
      case UO_LNot:
        return temp("int", "!" + x);
      case UO_Not:
        return temp(type(e->getType()), "~" + x);
      case UO_Minus:
        if (type(e->getType()) == "int") check(x + " == (-2147483647-1)");
        else require(type(e->getType()) == "uint" || e->getType()->isRealFloatingType());
        return temp(type(e->getType()), "-" + x);
      default:
        throw Unsupported{};
      }
    }
    auto* b = dyn_cast<BinaryOperator>(e);
    require(b);
    auto op = b->getOpcode();
    const string ty = type(b->getType());
    if (ty == "float" || ty == "double") {
      require(op == BO_Add || op == BO_Sub || op == BO_Mul || op == BO_Div);
      auto x = expr(b->getLHS());
      auto y = expr(b->getRHS());
      if (op == BO_Div) check(y + " == 0");
      auto result = temp(ty, x + " " + b->getOpcodeStr().str() + " " + y);
      check("!isfinite(" + result + ")");
      return result;
    }
    require(ty == "int" || ty == "uint");
    auto x = expr(b->getLHS());
    if (op == BO_LAnd || op == BO_LOr) {
      auto result = temp("int", "!!" + x);
      body += "if (" + string(op == BO_LOr ? "!" : "") + result + ") {\n";
      auto y = expr(b->getRHS());
      body += result + " = !!" + y + ";\n}\n";
      return result;
    }
    auto y = expr(b->getRHS());
    auto symbol = b->getOpcodeStr().str();
    if (op == BO_Add || op == BO_Sub || op == BO_Mul) {
      if (ty == "int") {
        auto wide = temp("long", "(long)" + x + symbol + "(long)" + y);
        check(wide + " < -2147483648L || " + wide + " > 2147483647L");
        return temp(ty, wide);
      }
    } else if (op == BO_Div || op == BO_Rem) {
      check(y + " == 0");
      if (ty == "int") check(x + " == (-2147483647-1) && " + y + " == -1");
    } else {
      require(b->isComparisonOp() || op == BO_And || op == BO_Or || op == BO_Xor);
    }
    return temp(ty, x + " " + symbol + " " + y);
  }

  void stmt(const Stmt* s) {
    if (auto* block = dyn_cast<CompoundStmt>(s)) {
      for (auto* child : block->body()) stmt(child);
    } else if (auto* d = dyn_cast<DeclStmt>(s)) {
      require(d->isSingleDecl());
      auto* v = dyn_cast<VarDecl>(d->getSingleDecl());
      require(v && v->hasInit() && !v->isStaticLocal());
      // An array is never read on the GPU. Its index check is emitted
      // separately by the translator in the subscript expression.
      if (v->getType()->isRecordType() && isa<CompoundLiteralExpr>(v->getInit()->IgnoreParenImpCasts())) return;
      vars[v] = temp(type(v->getType()), expr(v->getInit()));
    } else if (auto* call = dyn_cast<CallExpr>(s)) {
      auto* target = call->getDirectCallee();
      require(target && call->getNumArgs());
      string name = target->getNameAsString();
      auto c = expr(call->getArg(0));
      if (name == "__CPROVER_assume") body += "if (!" + c + ") return 0;\n";
      else if (name == "__CPROVER_assert") check("!" + c);
      else throw Unsupported{};
    } else if (auto* r = dyn_cast<ReturnStmt>(s)) {
      auto* v = r->getRetValue();
      if (v) {
        if (auto* index = dyn_cast<ArraySubscriptExpr>(v->IgnoreParenImpCasts())) expr(index->getIdx());
        else expr(v);
      }
      body += "return 0;\n";
    } else throw Unsupported{};
  }
};

// A grid of boundary pairs followed by independent bit patterns.
// The harness excludes infinities and NaNs at entry.
string floatingKernel(const string& t, const string& args, const string& body, bool two) {
  string bits = t == "double" ? "ulong" : "uint";
  string source = (t == "double" || body.find("double") != string::npos) ? "#pragma OPENCL EXTENSION cl_khr_fp64 : enable\n" : "";
  source += "#pragma OPENCL FP_CONTRACT OFF\n";
  source += "typedef " + t + " real_t; typedef " + bits + " word_t;\n";
  source += "static inline int fails(" + args + ") {\n" + body + "return 0;}\n";
  source += "constant word_t edges[]={";
  source += t == "double" ? "0UL,0x8000000000000000UL,1UL,0x0010000000000000UL,0x3ff0000000000000UL,"
                            "0xbff0000000000000UL,0x7fefffffffffffffUL,0xffefffffffffffffUL"
                          : "0U,0x80000000U,1U,0x00800000U,0x3f800000U,0xbf800000U,0x7f7fffffU,0xff7fffffU";
  source += "};\n__kernel void search(__global uint *out){\n"
            "uint i=get_global_id(0);\n"
            "word_t x=i<64?edges[i%8]:(word_t)(i*11400714819323198485UL);\n"
            "word_t y=i<64?edges[i/8]:(word_t)(i*14029467366897019727UL+17UL);\n";
  source += "real_t a=as_" + t + "(x), b=as_" + t + "(y);\n";
  source += "if(!isfinite(a)" + string(two ? "||!isfinite(b)" : "") + ")return;\n";
  source += "if(fails(" + string(two ? "a,b" : "a") +
            ") && atomic_cmpxchg(out,0u,1u)==0u){"
            "out[1]=(uint)x;out[2]=(uint)y;out[3]=(uint)((ulong)x>>32);out[4]=(uint)((ulong)y>>32);}}\n";
  return source;
}

string kernel(const FunctionDecl& entry) {
  Lower lower{entry.getASTContext(), {}, {}};
  string args;
  for (unsigned i = 0; i < entry.getNumParams(); ++i) {
    auto* p = entry.getParamDecl(i);
    auto t = lower.type(p->getType());
    if (p->getType()->isIntegerType()) require(lower.ctx.getIntWidth(p->getType()) <= 32);
    if (i && (p->getType()->isRealFloatingType() || entry.getParamDecl(0)->getType()->isRealFloatingType()))
      require(t == lower.type(entry.getParamDecl(0)->getType()));
    string name = i ? "b" : "a";
    lower.vars[p] = name;
    args += (i ? ", " : "") + t + " " + name;
  }
  lower.stmt(entry.getBody());
  require(lower.checks);
  auto t = lower.type(entry.getParamDecl(0)->getType());
  if (t == "float" || t == "double") return floatingKernel(t, args, lower.body, entry.getNumParams() == 2);
  require(lower.body.find("double") == string::npos && lower.body.find("float") == string::npos);
  auto u = entry.getNumParams() == 2 ? lower.type(entry.getParamDecl(1)->getType()) : "uint";
  return "static inline int fails(" + args + ") {\n" + lower.body +
         "return 0;\n}\n"
         "__kernel void search(__global uint *out) {\n"
         "uint i=get_global_id(0);\n"
         "uint x=i<65536u?i:(i<131072u?~(i-65536u):i*2654435761u);\n"
         "uint y=i<65536u?i:(i<131072u?i-65536u:i*2246822519u+17u);\n" +
         t + " a=(" + t + ")x; " + u + " b=(" + u +
         ")y;\n"
         "if (fails(" +
         string(entry.getNumParams() == 2 ? "a,b" : "a") +
         ")) {\n"
         "if (atomic_cmpxchg(out,0u,1u)==0u) {out[1]=(uint)a;out[2]=(uint)b;}\n"
         "}\n}\n";
}

// The helper reads no files: clang gets a file system that holds the
// program text and nothing else, so no directive in any spelling can
// open one.
std::unique_ptr<ASTUnit> parse(const string& text) {
  return tooling::buildASTFromCodeWithArgs(text, {"-xc", "-std=gnu11", "-nostdinc", "-w"}, "input.c", "clang-tool",
                                           std::make_shared<PCHContainerOperations>(),
                                           tooling::getClangStripDependencyFileAdjuster(), tooling::FileContentMappings(),
                                           nullptr, llvm::makeIntrusiveRefCnt<llvm::vfs::InMemoryFileSystem>());
}

string translate(llvm::StringRef program, unsigned& count) {
  require(program.size() <= 65536 && !program.contains("#include") && !program.contains("#embed"));
  string source = "void __CPROVER_assume(int); void __CPROVER_assert(int,const char*);\n";
  source += "int __CPROVER_isnand(double);int __CPROVER_isinfd(double);int __CPROVER_isnanf(float);int "
            "__CPROVER_isinff(float);int __CPROVER_isnanld(long double);int __CPROVER_isinfld(long double);\n";
  source += program.str();
  auto ast = parse(source);
  require(ast && !ast->getDiagnostics().hasErrorOccurred());
  for (auto* decl : ast->getASTContext().getTranslationUnitDecl()->decls()) {
    auto* h = dyn_cast<FunctionDecl>(decl);
    if (!h || h->getName() != "pork_harness" || !h->doesThisDeclarationHaveABody()) continue;
    auto* body = dyn_cast<CompoundStmt>(h->getBody());
    require(body && !body->body_empty());
    auto* call = dyn_cast<CallExpr>(body->body_back());
    require(call && (call->getNumArgs() == 1 || call->getNumArgs() == 2));
    auto* entry = call->getDirectCallee();
    require(entry && entry->getName().ends_with("__entry") && entry->hasBody() &&
            entry->getNumParams() == call->getNumArgs());
    count = call->getNumArgs();
    unsigned stride = entry->getParamDecl(0)->getType()->isRealFloatingType() ? 2 : 1;
    require(body->size() == count * stride + 1);
    for (unsigned i = 0; i < count; ++i) {
      auto* d = dyn_cast<DeclStmt>(body->body_begin()[i * stride]);
      require(d && d->isSingleDecl());
      auto* v = dyn_cast<VarDecl>(d->getSingleDecl());
      auto* ref = dyn_cast<DeclRefExpr>(call->getArg(i)->IgnoreParenImpCasts());
      require(v && ref && ref->getDecl() == v && v->getNameAsString() == "pork_a" + std::to_string(i) && v->hasInit() &&
              v->getType() == entry->getParamDecl(i)->getType());
      if (stride == 2) {
        auto* guard = dyn_cast<CallExpr>(body->body_begin()[i * stride + 1]);
        require(guard && guard->getDirectCallee() && guard->getDirectCallee()->getName() == "__CPROVER_assume");
      }
      auto* input = dyn_cast<CallExpr>(v->getInit()->IgnoreParenImpCasts());
      require(input && input->getDirectCallee() &&
              input->getDirectCallee()->getName().starts_with("__VERIFIER_nondet_pork_"));
    }
    return kernel(*entry->getDefinition());
  }
  throw Unsupported{};
}

#include "Structured.hpp"

void ok(cl_int err) {
  if (err != CL_SUCCESS) throw DeviceError{};
}

// Only the helper owns driver state. On a device error it exits and the
// parent continues with the ordinary prover.
class Device {
  cl_device_id device = nullptr;
  cl_context ctx = nullptr;
  cl_command_queue q = nullptr;
  cl_mem out = nullptr;
  std::list<std::pair<string, cl_kernel>> kernels;

  void init() {
    cl_uint n = 0;
    ok(clGetPlatformIDs(0, nullptr, &n));
    std::vector<cl_platform_id> platforms(n);
    ok(clGetPlatformIDs(n, platforms.data(), nullptr));
    for (auto platform : platforms)
      if (clGetDeviceIDs(platform, CL_DEVICE_TYPE_GPU, 1, &device, nullptr) == CL_SUCCESS) break;
    if (!device) throw DeviceError{};
    cl_int rc;
    ctx = clCreateContext(nullptr, 1, &device, nullptr, nullptr, &rc);
    ok(rc);
    q = clCreateCommandQueue(ctx, device, 0, &rc);
    ok(rc);
    out = clCreateBuffer(ctx, CL_MEM_READ_WRITE, 5 * sizeof(cl_uint), nullptr, &rc);
    ok(rc);
  }

  cl_kernel lookup(const string& code, bool& reused) {
    for (auto it = kernels.begin(); it != kernels.end(); ++it) {
      if (it->first != code) continue;
      kernels.splice(kernels.begin(), kernels, it);
      reused = true;
      return kernels.front().second;
    }
    cl_int rc;
    auto src = code.c_str();
    auto p = clCreateProgramWithSource(ctx, 1, &src, nullptr, &rc);
    ok(rc);
    if(clBuildProgram(p,1,&device,"-cl-std=CL1.2",nullptr,nullptr)!=CL_SUCCESS){
      char log[4096]={};
      clGetProgramBuildInfo(p,device,CL_PROGRAM_BUILD_LOG,sizeof log,log,nullptr);
      std::cerr<<log;clReleaseProgram(p);throw DeviceError{};
    }
    auto k = clCreateKernel(p, "search", &rc);
    ok(rc);
    clReleaseProgram(p); // The kernel retains its program.
    ok(clSetKernelArg(k, 0, sizeof out, &out));
    kernels.emplace_front(code, k);
    if (kernels.size() > 32) {
      clReleaseKernel(kernels.back().second);
      kernels.pop_back();
    }
    return k;
  }

public:
  ~Device() {
    for (auto& item : kernels) clReleaseKernel(item.second);
    if (out) clReleaseMemObject(out);
    if (q) clReleaseCommandQueue(q);
    if (ctx) clReleaseContext(ctx);
  }

  string structuredSearch(llvm::StringRef program,bool& reused) {
    using namespace structured;
    // The common spellings of a directive that names a file are refused
    // early. The empty file system in parse() covers the rest.
    require(program.size()<=524288 && !program.contains("#include") && !program.contains("#embed") &&
            !program.contains("%:") && !program.contains("?\?="),"a program over 512 KiB, or with a directive that names a file");
    string text="void __CPROVER_assume(int);void __CPROVER_assert(int,const char*);"
                "int __CPROVER_isnand(double);int __CPROVER_isinfd(double);"
                "int __CPROVER_isnanf(float);int __CPROVER_isinff(float);"
                "int __CPROVER_isnanld(long double);int __CPROVER_isinfld(long double);"
                "void *memcpy(void *,const void *,unsigned long);void *memset(void *,int,unsigned long);"
                "int memcmp(const void *,const void *,unsigned long);unsigned long strlen(const char *);\n";
    text+=program.str();
    auto ast=parse(text);
    require(ast&&!ast->getDiagnostics().hasErrorOccurred(),"a program that does not compile as C on its own");
    auto& ctx=ast->getASTContext();
    Builder model(ctx);
    auto pos=program.find("#define PORK_BOUND ");
    if(pos!=llvm::StringRef::npos){
      auto value=program.drop_front(pos+19);
      require(!value.consumeInteger(10,model.bound)&&model.bound<=128,"a size bound of the model over 128");
    }
    for(auto* d:ctx.getTranslationUnitDecl()->decls()){
      auto* h=dyn_cast<FunctionDecl>(d);
      if(!h||h->getName()!="pork_harness"||!h->doesThisDeclarationHaveABody())continue;
      model.stmt(h->getBody());model.emit(Stop);break;
    }
    if(model.inputs.empty()||!model.checks){
      why=model.inputs.empty()?"no input to sample":"no check that an input could fail";throw Nothing{};
    }
    model.finish();
    if(!this->ctx)init();
    if(model.fp){
      cl_device_fp_config fp=0;
      require(clGetDeviceInfo(device,CL_DEVICE_DOUBLE_FP_CONFIG,sizeof fp,&fp,nullptr)==CL_SUCCESS&&fp,"floating point on a device without double precision");
    }
    auto kernel=lookup(structured::source(model.fp),reused);
    const unsigned lanes=laneCount(model.cells);
    std::vector<uint64_t> rows(size_t(lanes)*model.cells);
    for(unsigned i=0;i<lanes;i++)model.fill(rows.data()+size_t(i)*model.cells,i);
    cl_uint result[2]={lanes,0};
    ok(clEnqueueWriteBuffer(q,out,CL_TRUE,0,sizeof result,result,0,nullptr,nullptr));
    cl_int rc;
    auto instructions=clCreateBuffer(this->ctx,CL_MEM_READ_ONLY|CL_MEM_COPY_HOST_PTR,model.code.size()*sizeof(Instruction),model.code.data(),&rc);ok(rc);
    auto memory=clCreateBuffer(this->ctx,CL_MEM_READ_WRITE|CL_MEM_COPY_HOST_PTR,rows.size()*sizeof(uint64_t),rows.data(),&rc);ok(rc);
    cl_uint length=model.code.size();
    ok(clSetKernelArg(kernel,1,sizeof instructions,&instructions));
    ok(clSetKernelArg(kernel,2,sizeof memory,&memory));
    ok(clSetKernelArg(kernel,3,sizeof model.cells,&model.cells));
    ok(clSetKernelArg(kernel,4,sizeof length,&length));
    size_t n=lanes;
    ok(clEnqueueNDRangeKernel(q,kernel,1,nullptr,&n,nullptr,0,nullptr,nullptr));
    ok(clEnqueueReadBuffer(q,out,CL_TRUE,0,sizeof result,result,0,nullptr,nullptr));
    clReleaseMemObject(memory);clReleaseMemObject(instructions);
    if(result[0]>=lanes)return "miss";
    string reply;
    model.fill(rows.data(),result[0],&reply);
    require(reply.size()<16384,"sampled inputs of 16384 bytes or more");
    return reply;
  }

  string search(const string& code, unsigned count, bool& reused) {
    if (!ctx) init();
    if (code.find("double") != string::npos) {
      cl_device_fp_config fp = 0;
      require(clGetDeviceInfo(device, CL_DEVICE_DOUBLE_FP_CONFIG, sizeof fp, &fp, nullptr) == CL_SUCCESS && fp);
    }
    auto k = lookup(code, reused);
    cl_uint result[5] = {};
    ok(clEnqueueWriteBuffer(q, out, CL_TRUE, 0, sizeof result, result, 0, nullptr, nullptr));
    size_t size = 1u << 20;
    ok(clEnqueueNDRangeKernel(q, k, 1, nullptr, &size, nullptr, 0, nullptr, nullptr));
    ok(clEnqueueReadBuffer(q, out, CL_TRUE, 0, sizeof result, result, 0, nullptr, nullptr));
    if (!result[0]) return "miss";
    string reply = std::to_string(result[1] | (cl_ulong(result[3]) << 32));
    if (count == 2) reply += " " + std::to_string(result[2] | (cl_ulong(result[4]) << 32));
    return reply;
  }
};

// Silver writes a floating-point product whose operands are plain as
// `({ __CPROVER_assert(!(...), "NaN on * in l * r"); (l * r); })`: the
// check for a zero times an infinity. The search samples finite inputs and
// looks at every result that is not finite itself, so here the product is
// read without that assertion.
string plainProducts(llvm::StringRef program) {
  string text = program.str();
  const string open = "({ __CPROVER_assert(!((", message = ", \"NaN on * in ", after = "\"); (";
  for (size_t at = text.rfind(open); at != string::npos; at = at == 0 ? string::npos : text.rfind(open, at - 1)) {
    size_t m = text.find(message, at);
    size_t next = text.find("__CPROVER_assert(", at + open.size());
    if (m == string::npos || (next != string::npos && next < m)) continue;
    size_t product = text.find(after, m);
    if (product == string::npos) continue;
    product += after.size() - 1;
    int depth = 0;
    size_t end = product;
    for (; end < text.size(); ++end) {
      if (text[end] == '(') ++depth;
      else if (text[end] == ')' && --depth == 0) break;
    }
    if (end == text.size() || text.compare(end + 1, 4, "; })") != 0) continue;
    text.erase(end + 1, 4);
    text.erase(at, product - at);
  }
  return text;
}

// The function a proof program is about, for the diagnostic line.
string entryName(llvm::StringRef program) {
  auto call = program.rfind("__entry(");
  if (call == llvm::StringRef::npos) return "?";
  auto start = call;
  while (start > 0 && (llvm::isAlnum(program[start - 1]) || program[start - 1] == '_')) --start;
  return program.slice(start, call).str();
}

string query(Device& device, llvm::StringRef program, bool& reused) try {
  why.clear();
  unsigned count = 0;
  string code;
  // The contract library that may follow the program is only for the
  // instruction interpreter.
  try {code=translate(plainProducts(program.substr(0,program.find("\n/* pork contract library */\n"))),count);}
  catch(const Unsupported&){why.clear();return device.structuredSearch(program,reused);}
  return device.search(code, count, reused);
} catch (const Nothing&) {
  if (std::getenv("PORK_GPU_WHY")) std::cerr << "pork-gpu-hunt: " << entryName(program) << ": nothing to search: " << why << std::endl;
  return "nothing";
} catch (const Unsupported&) {
  // The reply stays one fixed word. The reason is for a person.
  if (std::getenv("PORK_GPU_WHY")) std::cerr << "pork-gpu-hunt: " << entryName(program) << ": unsupported: " << why << std::endl;
  return "unsupported";
}
} // namespace

int main(int argc, char** argv) try {
  if (argc != 2) return 2;
  Device device;
  if (string(argv[1]) == "--serve") {
    unsigned n;
    while (std::cin >> n) {
      if (!n || n > 524288 || std::cin.get() != '\n') return 2;
      string program(n, '\0');
      if (!std::cin.read(program.data(), n)) return 2;
      bool reused = false;
      auto reply = query(device, program, reused);
      std::cout << (reused ? "H " : "N ") << reply << std::endl;
    }
    return 0;
  }
  auto file = llvm::MemoryBuffer::getFile(argv[1]);
  if (!file) return 2;
  bool reused = false;
  auto reply = query(device, (*file)->getBuffer(), reused);
  if (reply == "unsupported") return 2;
  if (reply == "nothing") return 5;
  if (reply == "miss") return 3;
  std::cout << reply << "\n";
  return 0;
} catch (const DeviceError&) {
  return 4;
}
