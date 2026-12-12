// Only the declaration of Panel::LIMIT is seen here.
#define WIDE_PANEL
#include "panel.hpp"

// rules: STN-94
// expect: stone
unsigned through_panel(const Panel& p) { return p.twice() + limit_plus(1); }

// rules: STN-94
// expect: not-stone: calls non-stone 'columns'
unsigned wide() { return columns(); }
