// Reads a network file made by train.cpp in place of the one compiled in.
#pragma once
#include <cstdio>
#include <cstdlib>

#include "../cpp/core/network.h"

inline void loadNetwork(const char* path) {
  static fry::Network loaded;
  std::FILE* f = std::fopen(path, "rb");
  if (!f || std::fread(&loaded, 1, sizeof loaded, f) != sizeof loaded) {
    std::fprintf(stderr, "cannot read network %s\n", path);
    std::exit(1);
  }
  std::fclose(f);
  fry::network = &loaded;
}
