#pragma once

struct P {
  int x;
  int y;
};

void set_one(int& out);
void fill_all(P& p, int v);
void fill_half(P& p, int v);
void declared_only(int& out);
