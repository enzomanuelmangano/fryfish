// Feeds train.py: boards read from many places of the files, mixed, and turned
// into the inputs that are on.
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

#include "sample.h"

namespace {

constexpr int MEN = 32, KINGS = 4, INPUTS = KINGS * 768;
constexpr uint16_t NOTHING = INPUTS;
constexpr size_t BLOCK = 2048;     // boards read together from one place
constexpr size_t POOL = 1 << 22;   // boards that wait to leave at random

struct File {
  const Sample* boards;
  size_t count;  // without the last 1%, never trained on
  size_t held;
  double share;
};

// A batch, for the side to move. `index` has the inputs that are on, two rows of
// MEN a board: its own point of view, then the other's. `rows` and `start` are the
// same the other way round: for each input, the rows it is on in.
struct Batch {
  std::vector<uint16_t> index, rows;
  std::vector<uint32_t> start;
  std::vector<uint8_t> bucket, result;
  std::vector<int16_t> score;
};

// `homeOf` in network.cpp, for a king seen from its own side on the a–d files.
int homeOf(int king) { return king < 8 ? king / 2 : king < 16 ? 2 : 3; }

void decode(const Sample& s, uint16_t* index, uint8_t& bucket, int16_t& score, uint8_t& result) {
  uint8_t pieces[MEN], squares[MEN];
  int kings[2] = {0, 0}, men = 0;
  for (uint64_t b = s.occupied; b; b &= b - 1, men++) {
    const int square = std::countr_zero(b);
    const uint8_t piece = s.pieces[men / 2] >> (men % 2 * 4) & 15;
    pieces[men] = piece, squares[men] = uint8_t(square);
    if (piece % 6 == 5) kings[piece / 6] = square;
  }
  for (int v = 0; v < 2; v++, index += MEN) {
    const int view = s.side ^ v, flip = (view ? 56 : 0) ^ (kings[view] % 8 >= 4 ? 7 : 0);
    const int home = homeOf(kings[view] ^ flip) * 768;
    for (int i = 0; i < men; i++) index[i] = uint16_t(home + ((pieces[i] / 6 != view) * 6 + pieces[i] % 6) * 64 + (squares[i] ^ flip));
    std::fill(index + men, index + MEN, NOTHING);
  }
  bucket = uint8_t((men - 2) / 4);
  score = s.side ? int16_t(-s.score) : s.score;
  result = s.side ? uint8_t(2 - s.result) : s.result;
}

void turn(Batch& b) {
  b.start.assign(INPUTS + 1, 0);
  for (uint16_t f : b.index)
    if (f != NOTHING) b.start[f + 1u]++;
  for (size_t f = 0; f < INPUTS; f++) b.start[f + 1] += b.start[f];
  std::vector<uint32_t> at(b.start.begin(), b.start.end() - 1);
  for (size_t i = 0; i < b.index.size(); i++)
    if (b.index[i] != NOTHING) b.rows[at[b.index[i]]++] = uint16_t(i / MEN);
}

struct Loader {
  std::vector<File> files;
  size_t batch;
  std::mutex mutex;
  std::condition_variable filled, wanted;
  std::deque<Batch*> ready, free;

  void fill(std::vector<Sample>& to, size_t want, std::mt19937_64& random) const {
    while (to.size() < want) {
      double x = std::uniform_real_distribution<double>(0, 1)(random);
      size_t k = 0;
      while (k + 1 < files.size() && x >= files[k].share) x -= files[k++].share;
      const File& f = files[k];
      const size_t from = std::min<size_t>(random() % f.count, f.count > BLOCK ? f.count - BLOCK : 0);
      to.insert(to.end(), f.boards + from, f.boards + std::min(from + BLOCK, f.count));
    }
  }

  [[noreturn]] void work(uint64_t seed) {
    std::mt19937_64 random(seed);
    std::vector<Sample> pool, coming;
    fill(pool, POOL, random);
    for (size_t next = 0;;) {
      Batch* b;
      {
        std::unique_lock lock(mutex);
        wanted.wait(lock, [&] { return !free.empty(); });
        b = free.front(), free.pop_front();
      }
      for (size_t i = 0; i < batch; i++) {
        if (next == coming.size()) {
          coming.clear(), next = 0;
          fill(coming, 1 << 16, random);
          std::shuffle(coming.begin(), coming.end(), random);
        }
        Sample& leaving = pool[random() % POOL];
        decode(leaving, &b->index[i * 2 * MEN], b->bucket[i], b->score[i], b->result[i]);
        leaving = coming[next++];
      }
      turn(*b);
      std::lock_guard lock(mutex);
      ready.push_back(b);
      filled.notify_one();
    }
  }
};

}  // namespace

extern "C" {

Loader* loader_open(const char* const* paths, const double* shares, int count, size_t batch, int threads, uint64_t seed) {
  auto* l = new Loader;
  l->batch = batch;
  for (int i = 0; i < count; i++) {
    const int fd = open(paths[i], O_RDONLY);
    struct stat info;
    if (fd < 0 || fstat(fd, &info)) return nullptr;
    const size_t n = size_t(info.st_size) / sizeof(Sample);
    void* boards = mmap(nullptr, n * sizeof(Sample), PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (n < 100 || boards == MAP_FAILED) return nullptr;
    madvise(boards, n * sizeof(Sample), MADV_RANDOM);
    l->files.push_back({static_cast<const Sample*>(boards), n - n / 100, n / 100, shares[i]});
  }
  for (int i = 0; i < threads * 3; i++) {
    auto* b = new Batch;
    b->index.resize(batch * 2 * MEN), b->rows.resize(batch * 2 * MEN), b->bucket.resize(batch), b->score.resize(batch), b->result.resize(batch);
    l->free.push_back(b);
  }
  for (int i = 0; i < threads; i++) std::thread([l, i, seed] { l->work(seed * 100 + uint64_t(i)); }).detach();
  return l;
}

void loader_next(Loader* l, uint16_t* index, uint16_t* rows, uint32_t* start, uint8_t* bucket, int16_t* score, uint8_t* result) {
  Batch* b;
  {
    std::unique_lock lock(l->mutex);
    l->filled.wait(lock, [&] { return !l->ready.empty(); });
    b = l->ready.front(), l->ready.pop_front();
  }
  const auto give = [](const auto& from, auto* to) { std::memcpy(to, from.data(), from.size() * sizeof from[0]); };
  give(b->index, index), give(b->rows, rows), give(b->start, start), give(b->bucket, bucket), give(b->score, score), give(b->result, result);
  std::lock_guard lock(l->mutex);
  l->free.push_back(b);
  l->wanted.notify_one();
}

// Boards never trained on, always the same ones.
void loader_held(const Loader* l, size_t count, uint16_t* index, uint8_t* bucket, int16_t* score, uint8_t* result) {
  std::mt19937_64 random(7);
  size_t held = 0;
  for (const File& f : l->files) held += f.held;
  for (size_t i = 0; i < count; i++) {
    size_t at = random() % held;
    const File* f = l->files.data();
    while (at >= f->held) at -= f++->held;
    decode(f->boards[f->count + at], index + i * 2 * MEN, bucket[i], score[i], result[i]);
  }
}
}
