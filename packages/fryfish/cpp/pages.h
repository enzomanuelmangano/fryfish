// Memory straight from the system, and back to it at the end. `free` keeps a big
// block for the next one who asks, and an app would stay as heavy as during the game.
#pragma once
#include <sys/mman.h>

#include <new>

namespace fry {

inline void* takePages(size_t size) {
  void* pages = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (pages == MAP_FAILED) throw std::bad_alloc();
  return pages;
}
inline void givePages(void* pages, size_t size) { munmap(pages, size); }

// `new` and `delete` of the big things: the ones made of it.
struct InPages {
  static void* operator new(size_t size) { return takePages(size); }
  static void operator delete(void* pages, size_t size) { givePages(pages, size); }
};

}  // namespace fry
