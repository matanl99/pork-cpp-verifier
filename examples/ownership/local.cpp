// STN-244. Analysis inputs only. Never execute the rejected examples.
int balanced(int x) {
  int* p = new int(x);
  const int* q = p;
  int result = *q;
  delete p;
  return result;
}

void branches(bool early) {
  int* p = new int(42);
  if (early) {
    delete p;
    return;
  }
  delete p;
}

void missing_path(bool release) {
  int* p = new int(42);
  if (release) delete p;
}

void iterations() {
  for (int i = 0; i < 2; ++i) {
    int* p = new int(i);
    delete p;
  }
}

void skipped_cleanup(bool skip) {
  for (int i = 0; i < 2; ++i) {
    int* p = new int(i);
    if (skip) continue;
    delete p;
  }
}

void exceptional_exit(bool fail) {
  int* p = new int(42);
  if (fail) throw 1;
  delete p;
}

void cleaned_exit(bool fail) {
  int* p = new int(42);
  try {
    if (fail) throw 1;
  } catch (...) {
    delete p;
    throw;
  }
  delete p;
}

int ordinary_loan(int x) {
  const int* p = &x;
  return *p;
}
