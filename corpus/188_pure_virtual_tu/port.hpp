#pragma once

struct Port {
  // rules: STN-52
  // expect: stone
  virtual ~Port() = default;
  virtual unsigned get() const = 0;
};

unsigned read(const Port& p);

struct ViaMember : Port {
  unsigned cached;
  ViaMember();
  unsigned helper() const;
};
