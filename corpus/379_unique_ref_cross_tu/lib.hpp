#pragma once
#include <memory>

void touch(std::unique_ptr<int>& p);
void drop(std::unique_ptr<int>& p);
void maybe_drop(std::unique_ptr<int>& p, bool c);
void move_out(std::unique_ptr<int>& p);
void release_it(std::unique_ptr<int>& p);
void assign_null(std::unique_ptr<int>& p);
void swap_empty(std::unique_ptr<int>& p);
void touch_then_drop(std::unique_ptr<int>& p);
void touch_twice(std::unique_ptr<int>& p);
void declared_only(std::unique_ptr<int>& p);
