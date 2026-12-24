// Bronze steg 1 (--flow), från idéunderlagets exempel (ej publicerat)
// (förväntat flöde i FORVANTAT.md). tests/check_flow.py.
struct Totals {
  int total;
  int stamp;

  // Den lokala referensen är ett andra namn på this->total.
  // flow: this.total <- amount, this.total (always written)
  void add(int amount) {
    int& target = total;
    target += amount;
  }
};

// De två observerbara fälten ska ha separata beroendemängder.
// flow: result.stamp <- stamp (always written)
// flow: result.total <- total (always written)
void update_fields(Totals& result, int total, int stamp) {
  result.total = total;
  result.stamp = stamp;
}

// stamp ändras inte och totalens gamla värde skrivs över.
// flow: result.total <- total (always written)
void replace_total(Totals& result, int total) {
  result.total = total;
}

// En initierare läser ett fält som redan är initierat (STN-66 c): y får
// beroendet från x, och standardinitieraren för z det från y.
struct Chained {
  int x;
  int y;
  int z = y * 2;
  int k;
  // flow: this.k <- b (always written)
  // flow: this.x <- a (always written)
  // flow: this.y <- a (always written)
  // flow: this.z <- a (always written)
  Chained(int a, int b) : x(a), y(x + 1), k(b) {}
};

// A copy from a parameter has no prior assignments to seed its fields.
// flow: return <- p.total
int copied_total(Totals p) {
  Totals q = p;
  return q.total;
}

// flow: return <- p.stamp
int copied_stamp(const Totals& p) {
  Totals q = p;
  return q.stamp;
}

// flow: return <- change, p.total, replacement
int replaced_copy(Totals p, bool change, int replacement) {
  Totals q = p;
  if (change) q.total = replacement;
  return q.total;
}

// flow: return <- a
int first_element(int a, int b) {
  int q[2]{a, b};
  return q[0];
}

// flow: return <- b
int second_element(int a, int b) {
  int q[2]{a, b};
  return q[1];
}

// flow: return <- a, b, i
int selected_element(int a, int b, bool i) {
  int q[2]{a, b};
  return q[i ? 1 : 0];
}

// flow: return <- a, b, i
int changed_element(int a, int b, bool i) {
  int q[2]{a, 0};
  q[i ? 1 : 0] = b;
  return q[0];
}

struct Report {
  Totals first, second;
};

// flow: return <- r.first.total
int copied_nested(Report r) {
  Report q = r;
  return q.first.total;
}

// flow: return <- r.second.stamp
int copied_member(const Report& r) {
  Totals q = r.second;
  return q.stamp;
}

// flow: return <- r.second.total
int reordered_report(const Report& r) {
  Report q{r.second, r.first};
  return q.first.total;
}

// flow: return <- change, r.first.total, value
int changed_report(Report r, bool change, int value) {
  if (change) r.first.total = value;
  Report q = r;
  return q.first.total;
}
