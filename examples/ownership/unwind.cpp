void released_throw(bool fail) {
  int* p = new int(3);
  delete p;
  if (fail) throw 1;
}
void handler_missing(bool fail) {
  int* p = new int(3);
  try {
    if (fail) throw 1;
  } catch (...) {
    throw;
  }
  delete p;
}
void handler_both(bool fail) {
  int* p = new int(3);
  try {
    if (fail) throw 1;
  } catch (...) {
    delete p;
    throw;
  }
}
