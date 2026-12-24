// An instruction stream for bounded Silver models. No input text or native
// pointers enter the driver. Addresses are indices into a single lane's row.
namespace structured {
enum Op : unsigned {
  Lit, Copy, Load, Store, Move, Zero, Jump, Unless, Stop, Check, Add, Sub,
  Mul, Div, Rem, Eq, Ne, Lt, Le, Gt, Ge, And, Or, Xor, Cast, Neg, Not,
  IsInf, ToBool, Skip, Candidate, Shl, Shr, IntToFp, FpToInt, IsNan,
  FloatBits, BitsFloat
};
struct Instruction { unsigned op, d, x, y; };
static_assert(sizeof(Instruction)==16);
constexpr unsigned minLanes=64, maxLanes=16384, maxCells=65536, maxCode=65536, steps=131072;
// The elements of an array that have cells. A larger array runs with these
// first ones, and a lane that reaches past them stops without a finding.
constexpr unsigned maxElements=256;
// More lanes for small models and fewer for large ones, within 32 MiB of
// lane memory.
inline unsigned laneCount(unsigned cells){return std::clamp((1u<<22)/std::max(cells,1u),minLanes,maxLanes);}

string source(bool fp64) {
  string s=fp64 ? "#pragma OPENCL EXTENSION cl_khr_fp64 : enable\n#define FP64 1\n" : "";
  // Generate the opcode constants from the same enum as the host.
#define OP(n) s+="#define OP_" #n " "+std::to_string(n)+"\n";
  OP(Lit) OP(Copy) OP(Load) OP(Store) OP(Move) OP(Zero) OP(Jump) OP(Unless)
  OP(Stop) OP(Check) OP(Add) OP(Sub) OP(Mul) OP(Div) OP(Rem) OP(Eq) OP(Ne)
  OP(Lt) OP(Le) OP(Gt) OP(Ge) OP(And) OP(Or) OP(Xor) OP(Cast) OP(Neg)
  OP(Not) OP(IsInf) OP(ToBool) OP(Skip) OP(Candidate) OP(Shl) OP(Shr) OP(IntToFp) OP(FpToInt)
  OP(IsNan) OP(FloatBits) OP(BitsFloat)
#undef OP
  s+="#define STEPS "+std::to_string(steps)+"u\n";
  return s+R"CLC(
#pragma OPENCL FP_CONTRACT OFF
inline ulong narrow(ulong v,uint t) {
  uint bits=t&127;
  if(!bits || bits>=64) return v;
  ulong mask=(1UL<<bits)-1;
  v &= mask;
  return (t&128) && (v>>(bits-1)) ? v|~mask : v;
}
__kernel void search(__global uint *out, __global const uint4 *program,
                     __global ulong *memory, uint cells, uint length) {
  uint lane=get_global_id(0);
  __global ulong *r=memory+lane*cells;
  for(uint pc=0,fuel=STEPS;pc<length && fuel;--fuel) {
    uint4 ins=program[pc++];
    uint op=ins.x&255,t=ins.x>>8,d=ins.y,x=ins.z,y=ins.w;
    // Register indices are compiler allocated. Only indirect memory
    // references depend on sampled values.
    if(op==OP_Jump){pc=d;continue;}
    if(op==OP_Unless){if(!r[x]) pc=d;continue;}
    if(op==OP_Stop)return;
    if(op==OP_Lit){r[d]=((ulong)y<<32)|x;continue;}
    if(op==OP_Check){if(!r[x])goto found;continue;}
    if(op==OP_Skip){if(!r[x])return;continue;}
    if(op==OP_Candidate)goto found;
    if(op==OP_Zero){for(uint j=0;j<x;++j)r[d+j]=0;continue;}
    ulong a=r[x];
    if(op==OP_Move){
      ulong dest=r[d];
      if(!a||!dest||a>cells-y||dest>cells-y)return;
      if(fuel<=y)return;
      fuel-=y;
      for(uint k=0;k<y;k++)r[dest+k]=r[a+k];
      continue;
    }
    if(op==OP_Load){if(!a||a>=cells)return;r[d]=r[a];continue;}
    if(op==OP_Store){if(!r[d]||r[d]>=cells)return;r[r[d]]=a;continue;}
    if(op==OP_Copy){r[d]=a;continue;}
    ulong b=r[y],v=0;
#ifdef FP64
    // A cell holds a float as the double of the same value. Type 257
    // rounds every result to float, which gives the float operation.
    if(op==OP_FpToInt){
      // Truncation outside the target range is undefined.
      double u=as_double(a);
      uint bits=t&127;
      if(!isfinite(u))goto found;
      if(t&128){
        if(!(u>-ldexp(1.,(int)bits-1)-1.&&u<ldexp(1.,(int)bits-1)))goto found;
        r[d]=narrow((ulong)(long)u,t);
      }else{
        if(!(u>-1.&&u<ldexp(1.,(int)bits)))goto found;
        r[d]=narrow((ulong)u,t);
      }
      continue;
    }
    // The object representation of a float, which its cell does not hold.
    if(op==OP_FloatBits){r[d]=narrow((ulong)as_uint((float)as_double(a)),t);continue;}
    if(op==OP_BitsFloat){r[d]=as_ulong((double)as_float((uint)a));continue;}
    if(t>=256){
      double u=as_double(a),w=as_double(b),z=0.;
      switch(op){
        // y carries the sign of the integer source.
        case OP_IntToFp:z=y?(double)as_long(a):(double)a;u=w=0.;break;
        case OP_Cast:z=u;w=0.;break;
        case OP_Add:z=u+w;break;case OP_Sub:z=u-w;break;
        case OP_Mul:z=u*w;break;case OP_Div:if(w==0.)goto found;z=u/w;break;
        case OP_Neg:z=-u;w=0.;break;
        case OP_Eq:r[d]=u==w;continue;case OP_Ne:r[d]=u!=w;continue;
        case OP_Lt:r[d]=u<w;continue;case OP_Le:r[d]=u<=w;continue;
        case OP_Gt:r[d]=u>w;continue;case OP_Ge:r[d]=u>=w;continue;
        case OP_ToBool:r[d]=u!=0.;continue;
        case OP_IsInf:r[d]=isinf(u);continue;
        case OP_IsNan:r[d]=isnan(u);continue;
        default:return;
      }
      if(t==257)z=(double)(float)z;
      // An overflow or a new NaN is a finding. An infinity or a NaN that
      // an operand already was is a value that is carried along.
      if(isnan(z)?!isnan(u)&&!isnan(w):isinf(z)&&isfinite(u)&&isfinite(w))goto found;
      r[d]=as_ulong(z);continue;
    }
#endif
    long sa=as_long(a),sb=as_long(b);
    uint sign=t&128;
    switch(op){
      case OP_Add:v=a+b;if(t==192 && ((a^v)&(b^v))>>63)goto found;break;
      case OP_Sub:v=a-b;if(t==192 && ((a^b)&(a^v))>>63)goto found;break;
      case OP_Neg:v=0UL-a;if(t==192&&a==(1UL<<63))goto found;break;
      case OP_Mul:v=a*b;if(t==192 && mul_hi(sa,sb)!=(as_long(v)>>63))goto found;break;
      case OP_Div:case OP_Rem:
        if(!b||(sign&&a==(1UL<<63)&&b==~0UL))goto found;
        if(sign)v=op==OP_Div?(ulong)(sa/sb):(ulong)(sa%sb);
        else v=op==OP_Div?a/b:a%b;
        break;
      case OP_Eq:v=a==b;break;case OP_Ne:v=a!=b;break;
      case OP_Lt:v=sign?sa<sb:a<b;break;case OP_Le:v=sign?sa<=sb:a<=b;break;
      case OP_Gt:v=sign?sa>sb:a>b;break;case OP_Ge:v=sign?sa>=sb:a>=b;break;
      // A count outside the promoted width is undefined.
      case OP_Shl:if(b>=(t&127))goto found;v=a<<b;break;
      case OP_Shr:if(b>=(t&127))goto found;v=sign?(ulong)(sa>>b):a>>b;break;
      case OP_And:v=a&b;break;case OP_Or:v=a|b;break;case OP_Xor:v=a^b;break;
      case OP_Cast:v=a;break;case OP_Not:v=~a;break;case OP_ToBool:v=a!=0;break;
      default:return;
    }
    if(sign && op>=OP_Add && op<=OP_Rem && narrow(v,t)!=v)goto found;
    r[d]=narrow(v,t);
  }
  atomic_inc(out+1);
  return;
found:
  atomic_min(out,lane);
}
)CLC";
}

struct Input { unsigned start; QualType type; };
struct Builder {
  ASTContext& ctx;
  std::vector<Instruction> code;
  std::map<const ValueDecl*,unsigned> vars;
  std::vector<Input> inputs,internals;
  std::map<uint64_t,unsigned> constants;
  std::vector<uint64_t> hints;
  std::vector<int64_t> pool,exact;
  std::vector<string> texts;
  // The bytes of the string literals: cells with a value from the start.
  std::map<const clang::StringLiteral*,unsigned> strings;
  std::vector<std::pair<unsigned,uint64_t>> fixed;
  // Variables with static storage that the program may write: one object
  // each for the whole run, with its initializer in place from the start.
  std::map<const VarDecl*,unsigned> statics;
  // goto: the jumps that wait for their label, and the labels passed.
  std::map<const LabelDecl*,std::vector<unsigned>> gotos;
  std::set<const LabelDecl*> placed;
  // Arrays of bytes whose size is decided at run time and that are never
  // written: free bytes, which the model copies over what it lets change.
  std::set<const VarDecl*> freeBytes;
  string alphabet="0x1-+9aAfF.eE \t\r\"'\\";
  std::vector<unsigned> returns,breaks,continues;
  std::map<const SwitchCase*,unsigned> cases;
  unsigned cells=1,ret=0,depth=0,checks=0,bound=16;
  bool fp=false, harness=true;
  explicit Builder(ASTContext& c):ctx(c){}
  unsigned alloc(unsigned n=1){
    require(n && n<=maxCells-cells,"a model of more than 65536 cells");unsigned v=cells;cells+=n;return v;
  }
  unsigned emit(Op op,unsigned d=0,unsigned x=0,unsigned y=0,unsigned t=0){
    require(code.size()<maxCode,"a model of more than 65536 instructions");
    code.push_back({op|(t<<8),d,x,y});return code.size()-1;
  }
  // One cell per constant value, written into every lane before the run
  // and never by an instruction: a constant costs no instruction, and a
  // value that occurs a thousand times costs one cell.
  unsigned literal(uint64_t u){
    auto [it,fresh]=constants.try_emplace(u,0);
    if(fresh)it->second=alloc();
    return it->second;
  }
  unsigned binary(Op op,unsigned x,unsigned y=0,unsigned t=64){
    unsigned d=alloc();emit(op,d,x,y,t);return d;
  }
  void patch(unsigned j){code.at(j).d=code.size();}
  void patchAll(std::vector<unsigned>& js){for(auto j:js)patch(j);js.clear();}
  unsigned kind(QualType t){
    if(t->isPointerType())return 64;
    // long double only widens a range check in the model. Run it as double.
    if(t->isSpecificBuiltinType(BuiltinType::Double)||t->isSpecificBuiltinType(BuiltinType::LongDouble)){fp=true;return 256;}
    if(t->isSpecificBuiltinType(BuiltinType::Float)){fp=true;return 257;}
    if(!t->isIntegerType()||ctx.getIntWidth(t)>64){why="a value of type '"+t.getAsString()+"'";throw Unsupported{};}
    return t->isBooleanType()?1:ctx.getIntWidth(t)+(t->isSignedIntegerType()?128:0);
  }
  unsigned width(QualType t){
    if(auto* a=ctx.getAsConstantArrayType(t)){
      require(!a->getSize().isZero(),"an array of no elements");
      auto size=uint64_t(extent(a))*width(a->getElementType());require(size<=maxCells,"an object of more than 65536 cells");return size;
    }
    if(auto* r=t->getAsRecordDecl()){
      // The members of a union lie side by side. Reading another member
      // than the one written does not see its bytes, which the model's
      // tagged unions never do.
      require(r->isCompleteDefinition(),"a struct that is only declared");
      unsigned n=0;
      for(auto* f:r->fields()){require(!f->isUnnamedBitField(),"an unnamed bit-field");n+=width(f->getType());require(n<=maxCells,"an object of more than 65536 cells");}
      return std::max(n,1u);
    }
    kind(t);return 1;
  }
  static unsigned extent(const ConstantArrayType* a){return unsigned(std::min<uint64_t>(a->getSize().getLimitedValue(),maxElements));}
  static bool aggregate(QualType t){return t->isRecordType()||t->isArrayType();}
  // The names of the inputs that pork sets in the replay: the receiver, a
  // parameter pork_a<n>, its storage pork_a<n>__<part>, and what a
  // reference in an input refers to, pork_r<n> (GpuHuntProver.cpp).
  static bool replayed(llvm::StringRef id){
    if(id=="self")return true;
    if(!id.consume_front("pork_a")&&!id.consume_front("pork_r"))return false;
    auto digits=id.find_first_not_of("0123456789");
    return !id.empty()&&digits!=0&&(digits==llvm::StringRef::npos||id.substr(digits).starts_with("__"));
  }
  // Nothing in a value of the type is an address.
  static bool pointerFree(QualType t){
    t=t.getCanonicalType();
    if(auto* a=dyn_cast<ArrayType>(t.getTypePtr()))return pointerFree(a->getElementType());
    if(auto* r=t->getAsRecordDecl()){
      if(!r->isCompleteDefinition())return false;
      for(auto* f:r->fields())if(!pointerFree(f->getType()))return false;
      return true;
    }
    return t->isArithmeticType()||t->isEnumeralType();
  }
  // A bit-field has a cell of its own and holds a value of its width.
  unsigned fieldKind(const FieldDecl* f){
    unsigned k=kind(f->getType());
    if(!f->isBitField()||k==1)return k;
    unsigned bits=f->getBitWidthValue();
    require(k<256&&bits&&bits<=(k&127),"a bit-field of no width or wider than its type");
    return bits+(k&128);
  }
  // Store through an lvalue. A bit-field keeps the low bits, and that is
  // the value of the assignment.
  unsigned assign(const Expr* l,unsigned ptr,unsigned val){
    if(auto* f=l->getSourceBitField())val=binary(Cast,val,0,fieldKind(f));
    write(ptr,val,l->getType());return val;
  }
  void write(unsigned addr,unsigned value,QualType t){
    if(aggregate(t))emit(Move,addr,value,width(t));
    else emit(Store,addr,value);
  }
  unsigned read(unsigned addr,QualType t){
    return aggregate(t)?addr:binary(Load,addr);
  }
  void initialize(unsigned base,QualType t,const Expr* e){
    if(!e||isa<ImplicitValueInitExpr>(e))return;
    if(auto* text=dyn_cast<clang::StringLiteral>(e->IgnoreParens())){
      auto* a=ctx.getAsConstantArrayType(t);
      require(a&&text->getCharByteWidth()==1&&text->getLength()<=a->getSize().getLimitedValue(),"a string literal that does not fit the array it initializes");
      remember(text->getBytes().str());
      for(unsigned j=0;j<text->getLength();++j)
        emit(Store,literal(base+j),literal(uint64_t(int64_t(int8_t(text->getBytes()[j])))));
      return;
    }
    if(auto* list=dyn_cast<InitListExpr>(e->IgnoreParens())){
      if(auto* a=ctx.getAsConstantArrayType(t)){
        if(a->getElementType()->isCharType()){
          // The bytes of a string constant are candidate input text.
          string bytes;
          for(auto* item:list->inits()){
            auto* n=dyn_cast<IntegerLiteral>(item->IgnoreParenImpCasts());
            if(!n||n->getValue().getActiveBits()>7||n->getValue().isZero())break;
            bytes+=char(n->getValue().getZExtValue());
          }
          remember(bytes);
        }
        unsigned w=width(a->getElementType());unsigned offset=0;
        for(auto* item:list->inits()){
          require(offset+w<=width(t),"more initializers than the array has elements");initialize(base+offset,a->getElementType(),item);offset+=w;
        }
      } else if(auto* r=t->getAsRecordDecl();r&&r->isUnion()){
        auto* active=list->getInitializedFieldInUnion();
        if(active&&list->getNumInits())
          for(auto* f:r->fields()){
            if(f==active){initialize(base,f->getType(),list->getInit(0));break;}
            base+=width(f->getType());
          }
      } else if(auto* r=t->getAsRecordDecl()){
        unsigned i=0;
        for(auto* f:r->fields()){
          if(i==list->getNumInits())break;
          auto* item=list->getInit(i++);
          if(f->isBitField()){
            if(item&&!isa<ImplicitValueInitExpr>(item))
              emit(Store,literal(base),binary(Cast,expr(item),0,fieldKind(f)));
          }else initialize(base,f->getType(),item);
          base+=width(f->getType());
        }
      }else if(list->getNumInits())initialize(base,t,list->getInit(0));
      return;
    }
    write(literal(base),expr(e),t);
  }
  // The initializer of a variable with static storage, which C wants
  // constant: numbers, null pointers, string constants in arrays, and
  // lists of them. The cells get their values without an instruction.
  void preset(unsigned base,QualType t,const Expr* e){
    if(!e||isa<ImplicitValueInitExpr>(e))return;
    e=e->IgnoreParens();
    if(auto* text=dyn_cast<clang::StringLiteral>(e);text&&t->isArrayType()){
      auto* a=ctx.getAsConstantArrayType(t);
      require(a&&text->getCharByteWidth()==1&&text->getLength()<=a->getSize().getLimitedValue(),"a string literal that does not fit the array it initializes");
      for(unsigned j=0;j<text->getLength();++j)fixed.push_back({base+j,uint64_t(int64_t(int8_t(text->getBytes()[j])))});
      return;
    }
    if(auto* list=dyn_cast<InitListExpr>(e)){
      if(auto* a=ctx.getAsConstantArrayType(t)){
        unsigned w=width(a->getElementType()),offset=0;
        for(auto* item:list->inits()){
          require(offset+w<=width(t),"more initializers than the array has elements");preset(base+offset,a->getElementType(),item);offset+=w;
        }
      }else if(auto* r=t->getAsRecordDecl();r&&r->isUnion()){
        auto* active=list->getInitializedFieldInUnion();
        if(active&&list->getNumInits())
          for(auto* f:r->fields()){
            if(f==active){preset(base,f->getType(),list->getInit(0));break;}
            base+=width(f->getType());
          }
      }else if(auto* r=t->getAsRecordDecl()){
        unsigned i=0;
        for(auto* f:r->fields()){
          if(i==list->getNumInits())break;
          auto* item=list->getInit(i++);
          require(!f->isBitField()||!item||isa<ImplicitValueInitExpr>(item),"a bit-field with an initializer in a variable with static storage");
          preset(base,f->getType(),item);base+=width(f->getType());
        }
      }else if(list->getNumInits())preset(base,t,list->getInit(0));
      return;
    }
    Expr::EvalResult value;
    require(!aggregate(t)&&e->EvaluateAsRValue(value,ctx),"an initializer of a variable with static storage that is no constant");
    uint64_t bits=0;unsigned k=kind(t);
    if(value.Val.isInt()&&k<256){
      auto n=value.Val.getInt();
      bits=k==1?uint64_t(!n.isZero()):n.isSigned()?uint64_t(n.getSExtValue()):n.getZExtValue();
    }else if(value.Val.isFloat()&&k>=256){
      auto f=value.Val.getFloat();bool inexact=false;
      f.convert(llvm::APFloat::IEEEdouble(),llvm::APFloat::rmNearestTiesToEven,&inexact);
      bits=std::bit_cast<uint64_t>(f.convertToDouble());
    }else require(value.Val.isNullPointer(),"an initializer of a variable with static storage that is an address or of another type");
    if(bits)fixed.push_back({base,bits});
  }
  void remember(const string& text){
    if(text.empty()||text.size()>64||texts.size()>=32)return;
    if(std::find(texts.begin(),texts.end(),text)==texts.end())texts.push_back(text);
  }
  // After compilation: constants below 128 join the byte alphabet, and
  // small constants are also tried as decimal text.
  void finish(){
    for(auto h:hints){
      if(h<128&&alphabet.find(char(h))==string::npos)alphabet+=char(h);
      if(h<1000000)remember(std::to_string(h));
    }
    // The pool: fixed edge values, every constant with its neighbours and
    // its negation, and the small numbers. The exact set: the constants.
    auto add=[](std::vector<int64_t>& to,int64_t v){
      if(std::find(to.begin(),to.end(),v)==to.end())to.push_back(v);
    };
    for(int64_t v:{0LL,1LL,-1LL,2LL,3LL,7LL,8LL,15LL,16LL,31LL,32LL,127LL,128LL,255LL,256LL,32767LL,65535LL,2147483647LL,-2147483648LL})add(pool,v);
    add(exact,0);add(exact,1);
    for(auto h:hints){
      auto v=std::bit_cast<int64_t>(h);
      add(exact,v);add(pool,v);add(pool,std::bit_cast<int64_t>(h-1));add(pool,std::bit_cast<int64_t>(h+1));
      if(v>0)add(pool,-v);
    }
    for(int64_t v=0;v<=20;++v)add(pool,v);
  }
  // One value for a scalar input. The first lanes give every input the
  // same pool value. Later lanes choose per input: a constant, a pool
  // value, a boundary of the type, a small number, a power of two or its
  // neighbour, or random bits.
  int64_t pick(unsigned lane,uint64_t mix,unsigned k)const{
    if(lane<pool.size())return pool[lane];
    unsigned r=mix%16,w=k&127;uint64_t m=mix>>8;
    if(r<6)return exact[m%exact.size()];
    if(r<10)return pool[m%pool.size()];
    if(r<12){
      bool sg=k&128;
      uint64_t max=sg?(~uint64_t(0)>>(65-w)):(~uint64_t(0)>>(64-w));
      int64_t low=sg?-std::bit_cast<int64_t>(max)-1:0;
      switch(m%4){
      case 0:return low;
      case 1:return std::bit_cast<int64_t>(max);
      case 2:return low+1;
      default:return std::bit_cast<int64_t>(max-1);
      }
    }
    if(r==12)return int64_t(m%64);
    if(r==13)return std::bit_cast<int64_t>((uint64_t(1)<<(m%w))+(m>>8)%3-1);
    return std::bit_cast<int64_t>((mix^(mix>>29))*0x94d049bb133111ebULL);
  }
  // A quarter of the lanes past the edge values carry one of the texts:
  // as it is, one byte longer or one byte shorter.
  const string* text(unsigned lane,unsigned& variant)const{
    if(texts.empty()||lane<40)return nullptr;
    unsigned j=lane-40;
    if(j>=texts.size()*3){
      uint64_t h=uint64_t(lane)*0xd6e8feb86659fd93ULL;h^=h>>32;
      if(h%4)return nullptr;
      j=unsigned(h>>8);
    }
    variant=j%3;return &texts[(j/3)%texts.size()];
  }
  unsigned variable(const VarDecl* v){
    auto it=vars.find(v);if(it!=vars.end())return it->second;
    if(auto known=statics.find(v->getCanonicalDecl());known!=statics.end())return known->second;
    require(!freeBytes.contains(v),"an array of a size decided at run time that is used other than as the source of a memcpy");
    if(!v->hasGlobalStorage()){why="variable '"+v->getNameAsString()+"', which is no local of the function that uses it";throw Unsupported{};}
    if(!v->hasInit()||!v->getType().isConstQualified()){
      // A variable the program may write (a global, a static local) starts
      // every lane as its initializer, or as zero without one, which is
      // what CBMC gives it. No instruction writes that start value.
      auto* def=v->getDefinition();
      if(!def)def=v->getActingDefinition();
      if(!def){why="variable '"+v->getNameAsString()+"', which is only declared";throw Unsupported{};}
      auto base=alloc(width(v->getType()));statics[v->getCanonicalDecl()]=base;
      preset(base,v->getType(),def->getInit());return base;
    }
    auto base=alloc(width(v->getType()));vars[v]=base;
    initialize(base,v->getType(),v->getInit());return base;
  }
  unsigned address(const Expr* e){
    require(e,"an expression that is missing");e=e->IgnoreParens();
    // A temporary and the end of its full expression, where a compound
    // literal goes out of scope, are nothing to run: a cell is never taken
    // back.
    if(auto* full=dyn_cast<FullExpr>(e))return address(full->getSubExpr());
    if(auto* temporary=dyn_cast<MaterializeTemporaryExpr>(e))return address(temporary->getSubExpr());
    // A string literal is an array of its own: cells that hold its bytes
    // from the start of every lane, and a zero after them.
    if(auto* text=dyn_cast<clang::StringLiteral>(e)){
      auto [it,fresh]=strings.try_emplace(text,0);
      if(fresh){
        require(text->getCharByteWidth()==1&&text->getLength()<4096,"a string literal of wide characters or of 4096 bytes or more");
        it->second=alloc(text->getLength()+1);remember(text->getBytes().str());
        for(unsigned j=0;j<text->getLength();++j)
          fixed.push_back({it->second+j,uint64_t(int64_t(int8_t(text->getBytes()[j])))});
      }
      return literal(it->second);
    }
    if(auto* d=dyn_cast<DeclRefExpr>(e)){
      auto* v=dyn_cast<VarDecl>(d->getDecl());require(v,"a name that is no variable");return literal(variable(v));
    }
    if(auto* m=dyn_cast<MemberExpr>(e)){
      auto t=m->getBase()->getType();if(m->isArrow())t=t->getPointeeType();
      auto* r=t->getAsRecordDecl();require(r,"a member of something that is no struct");
      auto base=expr(m->getBase());unsigned off=0;
      for(auto* f:r->fields()){
        if(f==m->getMemberDecl())return off?binary(Add,base,literal(off)):base;
        off+=width(f->getType());
      }
    }
    if(auto* a=dyn_cast<ArraySubscriptExpr>(e)){
      unsigned base=expr(a->getBase()),i=expr(a->getIdx());
      if(auto* ar=ctx.getAsConstantArrayType(a->getBase()->IgnoreParenImpCasts()->getType())){
        emit(Check,0,binary(Lt,i,literal(ar->getSize().getLimitedValue())));++checks;
        if(ar->getSize().getLimitedValue()>maxElements)emit(Skip,0,binary(Lt,i,literal(maxElements)));
      }
      return binary(Add,base,binary(Mul,i,literal(width(a->getType()))));
    }
    if(auto* u=dyn_cast<UnaryOperator>(e);u && u->getOpcode()==UO_Deref)return expr(u->getSubExpr());
    if(auto* b=dyn_cast<BinaryOperator>(e);b && b->getOpcode()==BO_Comma){expr(b->getLHS());return address(b->getRHS());}
    if(isa<CompoundLiteralExpr>(e)||isa<StmtExpr>(e))return expr(e);
    reject(ctx,e);
  }
  // A region of elements with sampled contents, for storage whose size the
  // run decides: at least 64 elements, and twice the model's size bound.
  unsigned open(QualType elem,unsigned& count){
    require(!elem->isIncompleteType()&&ctx.getTypeSizeInChars(elem).getQuantity(),"storage of elements of an incomplete type");
    count=std::max(64u,2*bound);
    unsigned w=width(elem);
    require(uint64_t(count)*w<=8192,"storage of a size decided at run time whose elements take more than 8192 cells");
    auto base=alloc(count*w);
    require(internals.size()<256,"more than 256 values left open inside the model");
    internals.push_back({base,ctx.getConstantArrayType(elem,llvm::APInt(64,count),nullptr,ArraySizeModifier::Normal,0)});
    return base;
  }
  // The number of elements in a size in bytes. A lane that asks for more
  // than the region holds stops without a finding.
  unsigned elements(const Expr* bytes,QualType elem,unsigned count){
    auto n=binary(Div,expr(bytes),literal(uint64_t(ctx.getTypeSizeInChars(elem).getQuantity())));
    auto j=emit(Unless,0,binary(Eq,binary(Le,n,literal(count)),literal(0)));
    emit(Stop);patch(j);
    return n;
  }
  // malloc of a constant number of scalars, cast to its element type. The
  // call site owns a region of blocks and a counter, zero at the start of
  // a lane, so that each run of the site gets the next block. A lane that
  // asks for more blocks than the region holds stops without a finding.
  // The contents are sampled like the model's other open values and are
  // not part of the reply: CBMC keeps them free during replay.
  unsigned heap(const CallExpr* c,QualType pointer){
    require(c->getNumArgs()==1&&pointer->isPointerType(),"malloc that is not one size cast to a pointer");
    auto elem=pointer->getPointeeType();
    Expr::EvalResult bytes;
    if(!c->getArg(0)->EvaluateAsInt(bytes,ctx)){
      // A size that the run decides, as for a vector or a span whose size
      // is an input: the call site owns one region and hands out its
      // elements in order. A lane that asks for more stops.
      unsigned count=0;auto base=open(elem,count);
      auto used=alloc(),n=elements(c->getArg(0),elem,count);
      auto end=binary(Add,used,n);
      auto j=emit(Unless,0,binary(Eq,binary(Le,end,literal(count)),literal(0)));
      emit(Stop);patch(j);
      auto p=binary(Add,literal(base),binary(Mul,used,literal(width(elem))));
      emit(Copy,used,end);
      return p;
    }
    require(!aggregate(elem)&&width(elem)==1&&c->getArg(0)->EvaluateAsInt(bytes,ctx),"malloc of other than a constant number of scalars");
    uint64_t size=ctx.getTypeSizeInChars(elem).getQuantity(),n=bytes.Val.getInt().getZExtValue();
    require(size&&n&&n%size==0&&n/size<=4096,"malloc of more than 4096 elements, or of a size that is no multiple of the element");
    unsigned count=n/size,blocks=std::min<unsigned>(64,8192/count);
    auto counter=alloc(),base=alloc(count*blocks);
    require(internals.size()<256,"more than 256 values left open inside the model");
    internals.push_back({base,ctx.getConstantArrayType(elem,llvm::APInt(64,count*blocks),nullptr,ArraySizeModifier::Normal,0)});
    auto j=emit(Unless,0,binary(Eq,binary(Lt,counter,literal(blocks)),literal(0)));
    emit(Stop);patch(j);
    auto p=binary(Add,literal(base),binary(Mul,counter,literal(count)));
    emit(Add,counter,counter,literal(1),64);
    return p;
  }
  // memcpy of one whole object onto another of the same size: the same
  // type, or a scalar read as another scalar, as when the bits of a
  // floating-point value are read as an integer and back. A cell holds a
  // value and no bytes, so nothing else is a copy the model can make.
  // The numbers of an object with the bytes they lie in: where a cell
  // holds a value, memcpy and memset between different types move bytes.
  struct Piece { uint64_t offset; unsigned size,cell,kind; };
  void pieces(QualType t,uint64_t offset,unsigned cell,std::vector<Piece>& out){
    if(auto* a=ctx.getAsConstantArrayType(t)){
      auto elem=a->getElementType();
      require(a->getSize().getLimitedValue()<=maxElements,"bytes copied to or from an array of more than 256 elements");
      for(unsigned j=0;j<extent(a);++j)
        pieces(elem,offset+j*uint64_t(ctx.getTypeSizeInChars(elem).getQuantity()),cell+j*width(elem),out);
      return;
    }
    if(auto* r=t->getAsRecordDecl()){
      require(r->isCompleteDefinition()&&!r->isUnion(),"bytes copied to or from a union");
      auto& layout=ctx.getASTRecordLayout(r);unsigned i=0;
      for(auto* f:r->fields()){
        require(!f->isBitField(),"bytes copied to or from a bit-field");
        pieces(f->getType(),offset+layout.getFieldOffset(i++)/8,cell,out);cell+=width(f->getType());
      }
      return;
    }
    require(!t->isPointerType(),"bytes copied to or from a pointer");
    out.push_back({offset,unsigned(ctx.getTypeSizeInChars(t).getQuantity()),cell,kind(t)});
  }
  // The object representation of the number in a cell.
  unsigned bitsOf(unsigned value,const Piece& p){
    if(p.kind==257)return binary(FloatBits,value,0,32);
    if(p.kind>=256||p.size>=8)return value;
    return binary(Cast,value,0,p.size*8);
  }
  // Write the first n bytes of an object, each from byteAt(offset): a cell
  // that holds the byte, or zero for none.
  template<class F> void writeBytes(unsigned dest,QualType to,uint64_t n,F byteAt){
    std::vector<Piece> out;pieces(to,0,0,out);
    for(auto& p:out){
      if(p.offset>=n)continue;
      auto at=p.cell?binary(Add,dest,literal(p.cell)):dest;
      // A number that the bytes cover only in part keeps its other bytes.
      unsigned bits=p.offset+p.size<=n?literal(0):bitsOf(binary(Load,at),p);
      for(unsigned b=0;b<p.size&&p.offset+b<n;++b){
        if(p.offset+p.size>n)bits=binary(And,bits,literal(~(uint64_t(255)<<(8*b))));
        if(auto byte=byteAt(p.offset+b))bits=binary(Or,bits,b?binary(Shl,byte,literal(8*b)):byte);
      }
      unsigned value=p.kind==257?binary(BitsFloat,bits,0,257):p.kind==256?bits:p.kind==1?binary(ToBool,bits,0,64):binary(Cast,bits,0,p.kind);
      emit(Store,at,value);
    }
  }
  unsigned copyBytes(const CallExpr* c,QualType to,QualType from,uint64_t n){
    require(n<=uint64_t(ctx.getTypeSizeInChars(to).getQuantity())&&n<=uint64_t(ctx.getTypeSizeInChars(from).getQuantity())&&n<=256,
            "memcpy of more bytes than an object has, or of more than 256");
    auto dest=expr(c->getArg(0)),src=expr(c->getArg(1));
    std::vector<Piece> in;pieces(from,0,0,in);
    // Read the source before the first store.
    std::vector<unsigned> bits;
    for(auto& p:in)bits.push_back(p.offset<n?bitsOf(binary(Load,p.cell?binary(Add,src,literal(p.cell)):src),p):0);
    writeBytes(dest,to,n,[&](uint64_t offset)->unsigned{
      for(unsigned i=0;i<in.size();++i)
        if(offset>=in[i].offset&&offset<in[i].offset+in[i].size){
          unsigned k=8*unsigned(offset-in[i].offset);
          return binary(And,k?binary(Shr,bits[i],literal(k)):bits[i],literal(255));
        }
      return 0;  // padding
    });
    return dest;
  }
  unsigned copyObject(const CallExpr* c){
    require(c->getNumArgs()==3,"memcpy without three arguments");
    // Free bytes copied over elements: every element gets a sampled value,
    // which CBMC keeps free in the replay.
    if(auto* d=dyn_cast<DeclRefExpr>(c->getArg(1)->IgnoreParenCasts()))
      if(auto* v=dyn_cast<VarDecl>(d->getDecl());v&&freeBytes.contains(v)){
        auto t=c->getArg(0)->IgnoreParenCasts()->getType();
        require(t->isPointerType(),"memcpy onto something that is no pointer");
        auto elem=t->getPointeeType().getUnqualifiedType();
        unsigned count=0;auto base=open(elem,count);
        auto cells=binary(Mul,elements(c->getArg(2),elem,count),literal(width(elem)));
        auto dest=expr(c->getArg(0)),i=alloc();
        emit(Copy,i,literal(0));
        auto start=code.size();
        auto done=emit(Unless,0,binary(Lt,i,cells));
        emit(Store,binary(Add,dest,i),binary(Load,binary(Add,literal(base),i)));
        emit(Add,i,i,literal(1),64);emit(Jump,start);patch(done);
        return dest;
      }
    auto object=[&](const Expr* a){
      auto t=a->IgnoreParenCasts()->getType();
      // An array that decays is the object itself.
      if(t->isArrayType())return t.getUnqualifiedType();
      require(t->isPointerType()&&!t->getPointeeType()->isIncompleteType(),"memcpy of an object of an incomplete type");
      return t->getPointeeType().getUnqualifiedType();
    };
    auto to=object(c->getArg(0)),from=object(c->getArg(1));
    Expr::EvalResult bytes;
    require(c->getArg(2)->EvaluateAsInt(bytes,ctx),"memcpy of a size that is no constant");
    auto n=bytes.Val.getInt().getZExtValue();
    bool whole=n==uint64_t(ctx.getTypeSizeInChars(to).getQuantity())&&n==uint64_t(ctx.getTypeSizeInChars(from).getQuantity());
    // Part of an object, or two different types that are not both numbers:
    // the bytes move.
    if(!whole||(!ctx.hasSameType(to,from)&&(aggregate(to)||aggregate(from)||to->isBooleanType()||from->isBooleanType())))
      return copyBytes(c,to,from,n);
    auto dest=expr(c->getArg(0)),src=expr(c->getArg(1));
    if(ctx.hasSameType(to,from)){
      if(aggregate(to))emit(Move,dest,src,width(to));
      else emit(Store,dest,binary(Load,src));
      return dest;
    }
    require(!aggregate(to)&&!aggregate(from)&&!to->isPointerType()&&!from->isPointerType(),
            "memcpy between two different types that are not both numbers");
    unsigned kt=kind(to),kf=kind(from);
    require(kt!=1&&kf!=1,"memcpy between bool and another type");
    auto value=binary(Load,src);
    if(kf==257){require(kt<256,"memcpy between two different floating-point types");value=binary(FloatBits,value,0,kt);}
    else if(kt==257){require(kf<256,"memcpy between two different floating-point types");value=binary(BitsFloat,value,0,257);}
    // A double's cell is its bits.
    else if(kt<256)value=binary(Cast,value,0,kt);
    else require(kf<256,"memcpy between two different floating-point types");
    emit(Store,dest,value);
    return dest;
  }
  unsigned call(const CallExpr* c){
    auto* f=c->getDirectCallee();require(f,"a call through a pointer to a function");
    string name=f->getNameAsString();
    if(name=="__CPROVER_assert"||name=="__CPROVER_assume"){
      require(c->getNumArgs(),"an assertion or assumption without a condition");
      bool limit=false;
      if(name=="__CPROVER_assert"&&c->getNumArgs()==2)
        if(auto* msg=dyn_cast<clang::StringLiteral>(c->getArg(1)->IgnoreParenImpCasts()))
          limit=msg->getString().contains("may grow beyond")||msg->getString().contains("unrolling limit");
      if(name=="__CPROVER_assume"||limit)emit(Skip,0,expr(c->getArg(0)));
      else {emit(Check,0,expr(c->getArg(0)));++checks;}
      return 0;
    }
    if(name=="free"&&!f->getDefinition()){for(auto* a:c->arguments())expr(a);return 0;}
    if(name=="__CPROVER_isnand"||name=="__CPROVER_isnanf"||name=="__CPROVER_isnanld")return binary(IsNan,expr(c->getArg(0)),0,256);
    if(name=="__CPROVER_isinfd"||name=="__CPROVER_isinff"||name=="__CPROVER_isinfld")return binary(IsInf,expr(c->getArg(0)),0,256);
    // The infinity as a value. A float cell holds it as the double.
    if(name=="__builtin_inf"||name=="__builtin_inff"||name=="__builtin_huge_val"||name=="__builtin_huge_valf"){
      require(!c->getNumArgs()&&kind(c->getType())>=256,"an infinity that takes arguments");
      return literal(std::bit_cast<uint64_t>(std::numeric_limits<double>::infinity()));
    }
    if(name=="memcpy"&&!f->getDefinition())return copyObject(c);
    // memset of zeros over one whole object: every cell of it is zero.
    if(name=="memset"&&!f->getDefinition()){
      require(c->getNumArgs()==3,"memset without three arguments");
      auto t=c->getArg(0)->IgnoreParenCasts()->getType();
      Expr::EvalResult value,bytes;
      auto object=t->isArrayType()?t:t->getPointeeType();
      require((t->isArrayType()||t->isPointerType())&&!object->isIncompleteType()&&
              c->getArg(1)->EvaluateAsInt(value,ctx)&&c->getArg(2)->EvaluateAsInt(bytes,ctx),
              "memset of a byte or a size that is no constant");
      uint64_t n=bytes.Val.getInt().getZExtValue(),size=ctx.getTypeSizeInChars(object).getQuantity();
      auto dest=expr(c->getArg(0));
      if(!value.Val.getInt().isZero()||n!=size){
        // Another byte, or part of the object: each number gets its bytes.
        require(n<=size&&n<=256,"memset of more bytes than the object has, or of more than 256");
        auto byte=literal(value.Val.getInt().getZExtValue()&255);
        writeBytes(dest,object,n,[&](uint64_t)->unsigned{return byte;});
        return dest;
      }
      unsigned w=width(object);
      // A block that nothing writes is zero in every lane.
      emit(Move,dest,literal(alloc(w)),w);
      return dest;
    }
    // A call through an interface that gives nothing back: the model
    // leaves it open, and CBMC lets such a call write nothing.
    if(name.starts_with("pork_ic_")&&!f->getDefinition()&&c->getType()->isVoidType()){
      for(auto* a:c->arguments())expr(a);
      return 0;
    }
    // So does a call through an interface, which the model leaves open
    // (pork_ic_...): its result is sampled and its arguments are untouched.
    // And so does a function the program only declares, as a trusted one
    // without a contract: CBMC leaves its result free. Only with numbers
    // in and a number out, so that nothing it could write is missed.
    bool numbers=!f->getDefinition()&&(c->getType()->isVoidType()||pointerFree(c->getType()));
    for(auto* a:c->arguments())numbers=numbers&&pointerFree(a->getType());
    if(numbers&&c->getType()->isVoidType()){
      for(auto* a:c->arguments())expr(a);
      return 0;
    }
    // A free value of the harness that is no initializer of an input (the
    // choice of a null pointer, the size of an initializer list) is open
    // in the same way.
    if(name.starts_with("__VERIFIER_nondet_pork_")||name.starts_with("nondet_")||numbers||
       (name.starts_with("pork_ic_")&&!f->getDefinition()&&!c->getType()->isVoidType())){
      for(auto* a:c->arguments())expr(a);
      // An unconstrained value inside the model gets one sampled value
      // per call site and lane. It is not part of the reply: CBMC still
      // quantifies over its original domain during replay.
      auto t=c->getType();auto v=alloc(width(t));
      require(internals.size()<256,"more than 256 values left open inside the model");internals.push_back({v,t});return read(literal(v),t);
    }
    f=f->getDefinition();
    if(!f){why="a call of '"+name+"', which has no body";throw Unsupported{};}
    require(f->getNumParams()==c->getNumArgs(),"a call with another number of arguments than the function has parameters");
    require(depth<12,"calls nested more than 12 deep");
    std::vector<unsigned> args;
    for(auto* a:c->arguments())args.push_back(expr(a));
    auto oldRet=ret;auto oldJumps=std::move(returns);returns.clear();
    auto oldVars=vars;
    auto oldGotos=std::move(gotos);gotos.clear();auto oldPlaced=std::move(placed);placed.clear();
    bool was=harness;harness=false;++depth;
    for(unsigned i=0;i<args.size();++i){
      auto* param=f->getParamDecl(i);auto t=param->getType();unsigned v=alloc(width(t));
      vars[param]=v;write(literal(v),args[i],t);
    }
    auto t=f->getReturnType();
    ret=t->isVoidType()?0:alloc(width(t));
    if(ret)emit(Zero,ret,width(t));
    stmt(f->getBody());patchAll(returns);
    require(gotos.empty(),"a goto without its label in the function");
    gotos=std::move(oldGotos);placed=std::move(oldPlaced);
    auto result=ret?read(literal(ret),t):0;
    --depth;harness=was;vars=std::move(oldVars);returns=std::move(oldJumps);ret=oldRet;
    return result;
  }
  unsigned expr(const Expr* e){
    require(e,"an expression that is missing");e=e->IgnoreParens();
    if(auto* full=dyn_cast<FullExpr>(e))return expr(full->getSubExpr());
    if(auto* temporary=dyn_cast<MaterializeTemporaryExpr>(e))return expr(temporary->getSubExpr());
    if(auto* n=dyn_cast<IntegerLiteral>(e)){
      require(n->getValue().getBitWidth()<=64,"an integer literal wider than 64 bits");auto v=n->getValue().getZExtValue();
      if(v>1 && hints.size()<128 && std::find(hints.begin(),hints.end(),v)==hints.end())hints.push_back(v);
      return literal(v);
    }
    if(auto* n=dyn_cast<CharacterLiteral>(e))return literal(n->getValue());
    if(auto* n=dyn_cast<FloatingLiteral>(e)){
      require(kind(e->getType())>=256,"a floating-point literal of another type");
      // A whole constant is a candidate for a floating-point input too.
      auto value=n->getValue();bool inexact=false;
      value.convert(llvm::APFloat::IEEEdouble(),llvm::APFloat::rmNearestTiesToEven,&inexact);
      double whole=value.convertToDouble();
      if(whole>1&&whole<1e15&&whole==double(uint64_t(whole))&&hints.size()<128&&
         std::find(hints.begin(),hints.end(),uint64_t(whole))==hints.end())hints.push_back(uint64_t(whole));
      return literal(std::bit_cast<uint64_t>(kind(e->getType())==257?double(float(whole)):whole));
    }
    if(auto* c=dyn_cast<CastExpr>(e)){
      if(auto* m=dyn_cast<CallExpr>(c->getSubExpr()->IgnoreParens());m&&c->getCastKind()==CK_BitCast)
        if(auto* f=m->getDirectCallee();f&&f->getName()=="malloc"&&!f->getDefinition())return heap(m,e->getType());
      auto x=expr(c->getSubExpr());
      switch(c->getCastKind()){
      // A pointer is a cell index whatever it points to.
      case CK_LValueToRValue:case CK_NoOp:case CK_ToVoid:case CK_ArrayToPointerDecay:case CK_NullToPointer:
      case CK_BitCast:return x;
      case CK_IntegralCast:return binary(Cast,x,0,kind(e->getType()));
      case CK_IntegralToBoolean:case CK_PointerToBoolean:case CK_FloatingToBoolean:
        return binary(ToBool,x,0,kind(c->getSubExpr()->getType()));
      case CK_IntegralToFloating:{
        unsigned from=kind(c->getSubExpr()->getType());
        return binary(IntToFp,x,from&128?1:0,kind(e->getType()));
      }
      case CK_FloatingToIntegral:{
        require(!e->getType()->isBooleanType(),"a floating-point value converted to bool as an integer");
        ++checks;return binary(FpToInt,x,0,kind(e->getType()));
      }
      case CK_FloatingCast:{
        unsigned from=kind(c->getSubExpr()->getType()),to=kind(e->getType());
        if(to==256)return x;
        if(to==257)++checks;
        return binary(Cast,x,0,to);
      }
      default:reject(ctx,c,c->getCastKindName());
      }
    }
    if(isa<UnaryExprOrTypeTraitExpr>(e)){
      // sizeof and _Alignof are constants of the C program.
      Expr::EvalResult size;
      require(e->EvaluateAsInt(size,ctx),"a sizeof that is no constant");return literal(size.Val.getInt().getZExtValue());
    }
    if(auto* c=dyn_cast<CallExpr>(e))return call(c);
    if(auto* c=dyn_cast<CompoundLiteralExpr>(e)){
      auto t=e->getType();unsigned v=alloc(width(t));emit(Zero,v,width(t));
      initialize(v,t,c->getInitializer());return literal(v);
    }
    if(auto* s=dyn_cast<StmtExpr>(e)){
      auto* block=s->getSubStmt();
      for(auto* child:block->body()){
        if(child==block->body_back() && isa<Expr>(child))return expr(cast<Expr>(child));
        stmt(child);
      }
      return 0;
    }
    if(auto* q=dyn_cast<ConditionalOperator>(e)){
      auto j=emit(Unless,0,expr(q->getCond()));auto d=alloc();
      emit(Copy,d,expr(q->getTrueExpr()));auto exit=emit(Jump);
      patch(j);emit(Copy,d,expr(q->getFalseExpr()));patch(exit);return d;
    }
    if(auto* u=dyn_cast<UnaryOperator>(e)){
      auto* a=u->getSubExpr();
      if(u->getOpcode()==UO_AddrOf)return address(a);
      if(u->getOpcode()==UO_Deref)return read(expr(a),e->getType());
      if(u->isIncrementDecrementOp()){
        auto ptr=address(a),old=read(ptr,a->getType());
        auto one=kind(a->getType())>=256?literal(std::bit_cast<uint64_t>(1.0)):literal(1);
        if(kind(a->getType())>128)++checks;
        auto val=binary(u->isIncrementOp()?Add:Sub,old,one,kind(a->getType()));
        val=assign(a,ptr,val);return u->isPostfix()?old:val;
      }
      auto x=expr(a);
      switch(u->getOpcode()){
      case UO_LNot:return binary(Eq,x,literal(0),kind(a->getType()));
      case UO_Not:return binary(Not,x,0,kind(e->getType()));
      // Negating the smallest signed value, or a floating-point result
      // that is not finite, is a check of its own.
      case UO_Minus:if(kind(e->getType())>128)++checks;return binary(Neg,x,0,kind(e->getType()));
      case UO_Plus:return x;
      default:reject(ctx,u,UnaryOperator::getOpcodeStr(u->getOpcode()));
      }
    }
    if(auto* b=dyn_cast<BinaryOperator>(e)){
      auto* l=b->getLHS();auto* r=b->getRHS();auto op=b->getOpcode();
      if(op==BO_Comma){expr(l);return expr(r);}
      if(op==BO_Assign){auto p=address(l);return assign(l,p,expr(r));}
      auto ptr=b->isCompoundAssignmentOp()?address(l):0;
      auto x=ptr?read(ptr,l->getType()):expr(l);
      if(op==BO_LAnd||op==BO_LOr){
        auto d=binary(ToBool,x,0,kind(l->getType()));
        auto j=emit(Unless,0,op==BO_LAnd?d:binary(Eq,d,literal(0)));
        emit(Copy,d,binary(ToBool,expr(r),0,kind(r->getType())));patch(j);return d;
      }
      auto y=expr(r);Op ins;
      switch(op){
      case BO_Add:case BO_AddAssign:ins=Add;break;
      case BO_Sub:case BO_SubAssign:ins=Sub;break;
      case BO_Mul:case BO_MulAssign:ins=Mul;break;
      case BO_Div:case BO_DivAssign:ins=Div;break;
      case BO_Rem:case BO_RemAssign:ins=Rem;break;
      case BO_LT:ins=Lt;break;case BO_GT:ins=Gt;break;
      case BO_LE:ins=Le;break;case BO_GE:ins=Ge;break;
      case BO_EQ:ins=Eq;break;case BO_NE:ins=Ne;break;
      case BO_And:case BO_AndAssign:ins=And;break;
      case BO_Or:case BO_OrAssign:ins=Or;break;
      case BO_Xor:case BO_XorAssign:ins=Xor;break;
      case BO_Shl:case BO_ShlAssign:ins=Shl;break;
      case BO_Shr:case BO_ShrAssign:ins=Shr;break;
      default:reject(ctx,b,b->getOpcodeStr());
      }
      auto t=kind(l->getType());
      if(ins==Shl||ins==Shr||ins==Rem||ins==And||ins==Or||ins==Xor)require(t<256,"a shift, remainder or bit operator on floating-point values");
      if(ins==Div||ins==Rem||ins==Shl||ins==Shr||((ins==Mul||ins==Add||ins==Sub)&&t>128))++checks;
      auto val=binary(ins,x,y,t);if(ptr)val=assign(l,ptr,val);return val;
    }
    return read(address(e),e->getType());
  }

  void loop(const Expr* cond,const Stmt* body,const Expr* inc){
    auto oldB=std::move(breaks),oldC=std::move(continues);breaks.clear();continues.clear();
    auto start=code.size();
    if(cond)breaks.push_back(emit(Unless,0,expr(cond)));
    stmt(body);patchAll(continues);if(inc)expr(inc);emit(Jump,start);patchAll(breaks);
    breaks=std::move(oldB);continues=std::move(oldC);
  }
  void stmt(const Stmt* s){
    if(!s||isa<NullStmt>(s))return;
    if(auto* b=dyn_cast<CompoundStmt>(s)){for(auto* child:b->body())stmt(child);return;}
    if(auto* d=dyn_cast<DeclStmt>(s)){
      for(auto* decl:d->decls()){
        auto* v=dyn_cast<VarDecl>(decl);require(v,"a declaration in a function that is no variable");
        // A static local is one object for the whole run (variable()).
        if(v->isStaticLocal()){variable(v);continue;}
        if(v->getType()->isVariableArrayType()){
          require(!v->hasInit()&&v->getType()->getAsArrayTypeUnsafe()->getElementType()->isCharType(),
                  "an array of a size decided at run time that is no array of free bytes");
          freeBytes.insert(v);continue;
        }
        auto t=v->getType();auto base=alloc(width(t));vars[v]=base;
        if(harness&&v->hasInit()){
          auto* c=dyn_cast<CallExpr>(v->getInit()->IgnoreParenImpCasts());
          if(c&&c->getDirectCallee()&&c->getDirectCallee()->getName().starts_with("__VERIFIER_nondet_pork_")){
            // The reply sets the inputs by position, and pork puts them
            // back by name: one it would not know must not be sampled.
            if(!replayed(v->getName())){why="input '"+v->getNameAsString()+"', which the replay does not set";throw Unsupported{};}
            require(inputs.size()<12,"more than 12 inputs");inputs.push_back({base,t});continue;
          }
        }
        emit(Zero,base,width(t));initialize(base,t,v->getInit());
      }
      return;
    }
    if(auto* i=dyn_cast<IfStmt>(s)){
      auto j=emit(Unless,0,expr(i->getCond()));stmt(i->getThen());
      if(i->getElse()){auto done=emit(Jump);patch(j);stmt(i->getElse());patch(done);}
      else patch(j);
      return;
    }
    if(auto* f=dyn_cast<ForStmt>(s)){stmt(f->getInit());loop(f->getCond(),f->getBody(),f->getInc());return;}
    if(auto* w=dyn_cast<WhileStmt>(s)){loop(w->getCond(),w->getBody(),nullptr);return;}
    if(auto* d=dyn_cast<DoStmt>(s)){
      auto oldB=std::move(breaks),oldC=std::move(continues);breaks.clear();continues.clear();
      auto start=code.size();
      stmt(d->getBody());patchAll(continues);
      // Unless leaves when the condition is zero. Otherwise jump back.
      breaks.push_back(emit(Unless,0,expr(d->getCond())));emit(Jump,start);patchAll(breaks);
      breaks=std::move(oldB);continues=std::move(oldC);
      return;
    }
    if(auto* w=dyn_cast<SwitchStmt>(s)){
      // Compare with every label, then run the body with its labels as
      // jump targets. continue still belongs to the enclosing loop.
      require(!w->getInit()&&!w->getConditionVariable(),"a switch with an initializer or a condition variable");
      auto value=expr(w->getCond());auto t=kind(w->getCond()->getType());
      unsigned other=0;bool hasDefault=false;
      std::vector<const SwitchCase*> labels;
      for(auto* c=w->getSwitchCaseList();c;c=c->getNextSwitchCase())labels.push_back(c);
      require(labels.size()<=64,"a switch with more than 64 labels");
      for(auto* c:labels){
        if(isa<DefaultStmt>(c)){hasDefault=true;continue;}
        auto* k=cast<CaseStmt>(c);require(!k->getRHS(),"a case with a range");
        auto n=k->getLHS()->EvaluateKnownConstInt(ctx);
        cases[c]=emit(Unless,0,binary(Ne,value,literal(n.isSigned()?uint64_t(n.getSExtValue()):n.getZExtValue()),t));
      }
      other=emit(Jump);
      auto oldB=std::move(breaks);breaks.clear();
      if(hasDefault)for(auto* c:labels)if(isa<DefaultStmt>(c))cases[c]=other;
      stmt(w->getBody());
      if(!hasDefault)patch(other);
      patchAll(breaks);breaks=std::move(oldB);
      for(auto* c:labels)cases.erase(c);
      return;
    }
    if(auto* c=dyn_cast<SwitchCase>(s)){
      auto it=cases.find(c);require(it!=cases.end(),"a case label outside its switch");
      patch(it->second);stmt(c->getSubStmt());return;
    }
    if(isa<ContinueStmt>(s)){continues.push_back(emit(Jump));return;}
    if(isa<BreakStmt>(s)){breaks.push_back(emit(Jump));return;}
    if(auto* r=dyn_cast<ReturnStmt>(s)){
      if(auto* v=r->getRetValue()){
        auto x=expr(v);if(ret)write(literal(ret),x,v->getType());
      }
      returns.push_back(emit(Jump));return;
    }
    // A jump forward to a label of the same function, as the model's way
    // into a catch handler and past it. A jump back would be a loop.
    if(auto* l=dyn_cast<LabelStmt>(s)){
      if(auto waiting=gotos.find(l->getDecl());waiting!=gotos.end()){patchAll(waiting->second);gotos.erase(waiting);}
      placed.insert(l->getDecl());stmt(l->getSubStmt());return;
    }
    if(auto* g=dyn_cast<GotoStmt>(s)){
      require(!placed.contains(g->getLabel()),"a goto to a label before it");
      gotos[g->getLabel()].push_back(emit(Jump));return;
    }
    if(auto* e=dyn_cast<Expr>(s)){expr(e);return;}
    reject(ctx,s);
  }
  // Each object is materialised before dispatch. Recreate only the winning
  // row as numeric initializers for CBMC. No text from the source is returned.
  struct Row {
    uint64_t* data;
    unsigned lane,sequence=0;
    string* reply;
    bool internal=false;
    unsigned choice=0;
    void append(const string& s){if(reply)*reply+=s;}
  };
  void sample(Row& row,unsigned base,QualType t,bool size=false,unsigned bytes=0,unsigned bits=0){
    unsigned i=row.lane;
    if(auto* r=t->getAsRecordDecl();r&&r->isUnion()){
      // One member holds a value, the one its tag chose. The reply names
      // it by position, and only members called a<position> are sampled.
      std::vector<const FieldDecl*> members(r->field_begin(),r->field_end());
      require(!members.empty(),"a union without members");
      unsigned c=std::min<unsigned>(row.choice,members.size()-1);row.choice=0;
      require(members[c]->getName()=="a"+std::to_string(c)&&!members[c]->isBitField(),
              "a union input whose members are not the model's a0, a1, ...");
      for(unsigned j=0;j<c;++j)base+=width(members[j]->getType());
      row.append("{."+std::to_string(c)+"=");sample(row,base,members[c]->getType());row.append("}");
      return;
    }
    if(auto* r=t->getAsRecordDecl()){
      // A struct with a union and a field called index is a tagged union:
      // the tag is sampled within the members and picks the one to fill.
      unsigned members=0;
      for(auto* f:r->fields())
        if(auto* u=f->getType()->getAsRecordDecl();u&&u->isUnion())
          members=std::distance(u->field_begin(),u->field_end());
      row.append("{");bool first=true;
      for(auto* f:r->fields()){
        if(!first)row.append(",");
        first=false;
        if(members&&f->getName()=="index"&&!f->isBitField()&&f->getType()->isIntegerType()){
          uint64_t h=(uint64_t(i)+1)*0xc2b2ae3d27d4eb4fULL+uint64_t(base)*0x165667b19e3779f9ULL;h^=h>>31;
          row.choice=unsigned(h%members);row.data[base]=row.choice;row.append(std::to_string(row.choice));
          base+=1;continue;
        }
        sample(row,base,f->getType(),f->getName()=="size",0,f->isBitField()?fieldKind(f):0);
        base+=width(f->getType());
      }
      if(first)row.append("0");
      row.append("}");return;
    }
    if(auto* a=ctx.getAsConstantArrayType(t)){
      row.append("{");auto elem=a->getElementType();unsigned w=width(elem);
      for(unsigned j=0;j<extent(a);++j){
        if(j)row.append(",");
        sample(row,base+j*w,elem,false,elem->isCharType()?j+1:0);
      }
      row.append("}");return;
    }
    unsigned k=bits?bits:kind(t);
    uint64_t mix=uint64_t(i+1)*0x9e3779b97f4a7c15ULL+uint64_t(base)*0xbf58476d1ce4e5b9ULL;
    mix^=mix>>33;
    int64_t n=0;
    unsigned variant=0;
    auto* known=row.internal?nullptr:text(i,variant);
    if(size&&known){
      n=std::min<int64_t>(bound,int64_t(known->size())+(variant==1)-(variant==2));
    }else if(size){
      auto slot=row.sequence++;
      if(i<8)n=slot<2?std::min(bound,i):0;
      else if(i<24)n=std::min(bound,i-8);
      else if(i<40)n=slot?0:std::min(bound,i-24);
      else n=mix%(bound+1);
    }else if(row.internal){
      // Zero in every fourth lane. Otherwise zero, a small value or the
      // largest value, chosen per call site: a capacity wants the largest,
      // an index into a short container a small one.
      unsigned pick=i%4?unsigned((mix>>40)%3):0;
      if(t->isPointerType()||!pick)n=0;
      else if(k>=256){
        row.data[base]=std::bit_cast<uint64_t>(pick==1?1.0:double(int(mix%17)-8));return;
      }
      else if(pick==1)n=int64_t((mix>>8)%5);
      else n=std::bit_cast<int64_t>(~uint64_t(0)>>(64-(k&127)+(k&128?1:0)));
    }else if(t->isPointerType()){
      // A pointer input is null. The harness binds the ones it uses, as
      // it does for the data of a string_view.
    }else if(bytes&&known&&bytes<=known->size()){
      n=int8_t((*known)[bytes-1]);
    }else if(bytes){
      if(i>=8 && i<24)n=alphabet[(i-8)%alphabet.size()];
      else if(i>=24)n=alphabet[mix%alphabet.size()];
    }else if(k>=256){
      // The reply carries whole numbers only, exact in the type.
      const int64_t most=int64_t(1)<<(k==257?24:53);
      n=std::clamp<int64_t>(pick(i,mix,192),-most,most);
      row.data[base]=std::bit_cast<uint64_t>(double(n));
      row.append(std::to_string(n));return;
    }else n=pick(i,mix,k);
    if(t->isBooleanType())n=n!=0;
    unsigned w=k&127;
    if(w<64){
      auto mask=(uint64_t(1)<<w)-1;uint64_t v=uint64_t(n)&mask;
      if((k&128)&&(v>>(w-1)))v|=~mask;
      n=std::bit_cast<int64_t>(v);
    }
    row.data[base]=uint64_t(n);row.append(std::to_string(n));
  }
  void fill(uint64_t* memory,unsigned lane,string* reply=nullptr){
    for(auto [value,cell]:constants)memory[cell]=value;
    for(auto [cell,value]:fixed)memory[cell]=value;
    Row row{memory,lane,0,reply};
    for(auto& input:inputs){
      row.append("|");sample(row,input.start,input.type);
    }
    Row inner{memory,lane,0,nullptr,true};
    for(auto& input:internals)sample(inner,input.start,input.type);
  }
};
} // namespace structured
