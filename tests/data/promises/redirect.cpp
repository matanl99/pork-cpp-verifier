int helper() asm("_Z5otherv");
int use_asm() { return 10 / helper(); }
#pragma redefine_extname helper2 _Z5otherv
extern "C" int helper2();
int use_pragma() { return 10 / helper2(); }
