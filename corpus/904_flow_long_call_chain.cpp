// BRZ-5: the flow of a function does not depend on the names of the
// functions or on the length of a chain of calls. Here every function
// calls the next one in name order (f000 -> f001 -> ... -> f119), longer
// than the bound on fixpoint rounds; the flow is computed callees first.
#include <pork/annotations.hpp>

// rules: BRZ-5
// expect: bronze
int independent(int x) {
  PORK_DEPENDS_RESULT(x);
  return x;
}

// rules: STN-23
// expect: stone
int f119(int x) { return x; }
// rules: STN-23
// expect: stone
int f118(int x) { return f119(x); }
// rules: STN-23
// expect: stone
int f117(int x) { return f118(x); }
// rules: STN-23
// expect: stone
int f116(int x) { return f117(x); }
// rules: STN-23
// expect: stone
int f115(int x) { return f116(x); }
// rules: STN-23
// expect: stone
int f114(int x) { return f115(x); }
// rules: STN-23
// expect: stone
int f113(int x) { return f114(x); }
// rules: STN-23
// expect: stone
int f112(int x) { return f113(x); }
// rules: STN-23
// expect: stone
int f111(int x) { return f112(x); }
// rules: STN-23
// expect: stone
int f110(int x) { return f111(x); }
// rules: STN-23
// expect: stone
int f109(int x) { return f110(x); }
// rules: STN-23
// expect: stone
int f108(int x) { return f109(x); }
// rules: STN-23
// expect: stone
int f107(int x) { return f108(x); }
// rules: STN-23
// expect: stone
int f106(int x) { return f107(x); }
// rules: STN-23
// expect: stone
int f105(int x) { return f106(x); }
// rules: STN-23
// expect: stone
int f104(int x) { return f105(x); }
// rules: STN-23
// expect: stone
int f103(int x) { return f104(x); }
// rules: STN-23
// expect: stone
int f102(int x) { return f103(x); }
// rules: STN-23
// expect: stone
int f101(int x) { return f102(x); }
// rules: STN-23
// expect: stone
int f100(int x) { return f101(x); }
// rules: STN-23
// expect: stone
int f099(int x) { return f100(x); }
// rules: STN-23
// expect: stone
int f098(int x) { return f099(x); }
// rules: STN-23
// expect: stone
int f097(int x) { return f098(x); }
// rules: STN-23
// expect: stone
int f096(int x) { return f097(x); }
// rules: STN-23
// expect: stone
int f095(int x) { return f096(x); }
// rules: STN-23
// expect: stone
int f094(int x) { return f095(x); }
// rules: STN-23
// expect: stone
int f093(int x) { return f094(x); }
// rules: STN-23
// expect: stone
int f092(int x) { return f093(x); }
// rules: STN-23
// expect: stone
int f091(int x) { return f092(x); }
// rules: STN-23
// expect: stone
int f090(int x) { return f091(x); }
// rules: STN-23
// expect: stone
int f089(int x) { return f090(x); }
// rules: STN-23
// expect: stone
int f088(int x) { return f089(x); }
// rules: STN-23
// expect: stone
int f087(int x) { return f088(x); }
// rules: STN-23
// expect: stone
int f086(int x) { return f087(x); }
// rules: STN-23
// expect: stone
int f085(int x) { return f086(x); }
// rules: STN-23
// expect: stone
int f084(int x) { return f085(x); }
// rules: STN-23
// expect: stone
int f083(int x) { return f084(x); }
// rules: STN-23
// expect: stone
int f082(int x) { return f083(x); }
// rules: STN-23
// expect: stone
int f081(int x) { return f082(x); }
// rules: STN-23
// expect: stone
int f080(int x) { return f081(x); }
// rules: STN-23
// expect: stone
int f079(int x) { return f080(x); }
// rules: STN-23
// expect: stone
int f078(int x) { return f079(x); }
// rules: STN-23
// expect: stone
int f077(int x) { return f078(x); }
// rules: STN-23
// expect: stone
int f076(int x) { return f077(x); }
// rules: STN-23
// expect: stone
int f075(int x) { return f076(x); }
// rules: STN-23
// expect: stone
int f074(int x) { return f075(x); }
// rules: STN-23
// expect: stone
int f073(int x) { return f074(x); }
// rules: STN-23
// expect: stone
int f072(int x) { return f073(x); }
// rules: STN-23
// expect: stone
int f071(int x) { return f072(x); }
// rules: STN-23
// expect: stone
int f070(int x) { return f071(x); }
// rules: STN-23
// expect: stone
int f069(int x) { return f070(x); }
// rules: STN-23
// expect: stone
int f068(int x) { return f069(x); }
// rules: STN-23
// expect: stone
int f067(int x) { return f068(x); }
// rules: STN-23
// expect: stone
int f066(int x) { return f067(x); }
// rules: STN-23
// expect: stone
int f065(int x) { return f066(x); }
// rules: STN-23
// expect: stone
int f064(int x) { return f065(x); }
// rules: STN-23
// expect: stone
int f063(int x) { return f064(x); }
// rules: STN-23
// expect: stone
int f062(int x) { return f063(x); }
// rules: STN-23
// expect: stone
int f061(int x) { return f062(x); }
// rules: STN-23
// expect: stone
int f060(int x) { return f061(x); }
// rules: STN-23
// expect: stone
int f059(int x) { return f060(x); }
// rules: STN-23
// expect: stone
int f058(int x) { return f059(x); }
// rules: STN-23
// expect: stone
int f057(int x) { return f058(x); }
// rules: STN-23
// expect: stone
int f056(int x) { return f057(x); }
// rules: STN-23
// expect: stone
int f055(int x) { return f056(x); }
// rules: STN-23
// expect: stone
int f054(int x) { return f055(x); }
// rules: STN-23
// expect: stone
int f053(int x) { return f054(x); }
// rules: STN-23
// expect: stone
int f052(int x) { return f053(x); }
// rules: STN-23
// expect: stone
int f051(int x) { return f052(x); }
// rules: STN-23
// expect: stone
int f050(int x) { return f051(x); }
// rules: STN-23
// expect: stone
int f049(int x) { return f050(x); }
// rules: STN-23
// expect: stone
int f048(int x) { return f049(x); }
// rules: STN-23
// expect: stone
int f047(int x) { return f048(x); }
// rules: STN-23
// expect: stone
int f046(int x) { return f047(x); }
// rules: STN-23
// expect: stone
int f045(int x) { return f046(x); }
// rules: STN-23
// expect: stone
int f044(int x) { return f045(x); }
// rules: STN-23
// expect: stone
int f043(int x) { return f044(x); }
// rules: STN-23
// expect: stone
int f042(int x) { return f043(x); }
// rules: STN-23
// expect: stone
int f041(int x) { return f042(x); }
// rules: STN-23
// expect: stone
int f040(int x) { return f041(x); }
// rules: STN-23
// expect: stone
int f039(int x) { return f040(x); }
// rules: STN-23
// expect: stone
int f038(int x) { return f039(x); }
// rules: STN-23
// expect: stone
int f037(int x) { return f038(x); }
// rules: STN-23
// expect: stone
int f036(int x) { return f037(x); }
// rules: STN-23
// expect: stone
int f035(int x) { return f036(x); }
// rules: STN-23
// expect: stone
int f034(int x) { return f035(x); }
// rules: STN-23
// expect: stone
int f033(int x) { return f034(x); }
// rules: STN-23
// expect: stone
int f032(int x) { return f033(x); }
// rules: STN-23
// expect: stone
int f031(int x) { return f032(x); }
// rules: STN-23
// expect: stone
int f030(int x) { return f031(x); }
// rules: STN-23
// expect: stone
int f029(int x) { return f030(x); }
// rules: STN-23
// expect: stone
int f028(int x) { return f029(x); }
// rules: STN-23
// expect: stone
int f027(int x) { return f028(x); }
// rules: STN-23
// expect: stone
int f026(int x) { return f027(x); }
// rules: STN-23
// expect: stone
int f025(int x) { return f026(x); }
// rules: STN-23
// expect: stone
int f024(int x) { return f025(x); }
// rules: STN-23
// expect: stone
int f023(int x) { return f024(x); }
// rules: STN-23
// expect: stone
int f022(int x) { return f023(x); }
// rules: STN-23
// expect: stone
int f021(int x) { return f022(x); }
// rules: STN-23
// expect: stone
int f020(int x) { return f021(x); }
// rules: STN-23
// expect: stone
int f019(int x) { return f020(x); }
// rules: STN-23
// expect: stone
int f018(int x) { return f019(x); }
// rules: STN-23
// expect: stone
int f017(int x) { return f018(x); }
// rules: STN-23
// expect: stone
int f016(int x) { return f017(x); }
// rules: STN-23
// expect: stone
int f015(int x) { return f016(x); }
// rules: STN-23
// expect: stone
int f014(int x) { return f015(x); }
// rules: STN-23
// expect: stone
int f013(int x) { return f014(x); }
// rules: STN-23
// expect: stone
int f012(int x) { return f013(x); }
// rules: STN-23
// expect: stone
int f011(int x) { return f012(x); }
// rules: STN-23
// expect: stone
int f010(int x) { return f011(x); }
// rules: STN-23
// expect: stone
int f009(int x) { return f010(x); }
// rules: STN-23
// expect: stone
int f008(int x) { return f009(x); }
// rules: STN-23
// expect: stone
int f007(int x) { return f008(x); }
// rules: STN-23
// expect: stone
int f006(int x) { return f007(x); }
// rules: STN-23
// expect: stone
int f005(int x) { return f006(x); }
// rules: STN-23
// expect: stone
int f004(int x) { return f005(x); }
// rules: STN-23
// expect: stone
int f003(int x) { return f004(x); }
// rules: STN-23
// expect: stone
int f002(int x) { return f003(x); }
// rules: STN-23
// expect: stone
int f001(int x) { return f002(x); }

// rules: BRZ-5
// expect: bronze
int f000(int x) {
  PORK_DEPENDS_RESULT(x);
  return f001(x);
}
