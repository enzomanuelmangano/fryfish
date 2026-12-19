// Trains the network on selfplay's positions, on the CPU: the first layer only
// ever sees about thirty inputs at a time, so a GPU has little to add.
//   train out.net epochs superbatch(M) wdl threads data.bin...
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

#include "../cpp/network.h"
#include "sample.h"

using namespace fry;

namespace {

constexpr int INPUTS = 768;
constexpr int WIDTH = 2 * HIDDEN;
constexpr size_t BATCH = 16384;
constexpr float LIMIT = 1.98f;  // 127 / 64: what the output layer's 16 bits can carry

struct Weights {
  float features[INPUTS][HIDDEN];
  float bias[HIDDEN];
  float output[OUTPUT_BUCKETS][WIDTH];
  float outputBias[OUTPUT_BUCKETS];
};
constexpr size_t COUNT = sizeof(Weights) / sizeof(float);

float* flat(Weights& w) { return reinterpret_cast<float*>(&w); }

struct Features {
  int count = 0, bucket = 0;
  uint16_t index[2][32];  // side to move, other side
};

Features decode(const Sample& s) {
  Features f;
  uint8_t pieces[32], squares[32];
  Square kings[2] = {0, 0};
  for (Bitboard b = s.occupied; b; f.count++) {
    const Square q = popLsb(b);
    const uint8_t piece = s.pieces[f.count / 2] >> (f.count % 2 * 4) & 15;
    pieces[f.count] = piece, squares[f.count] = uint8_t(q);
    if (typeOf(piece) == KING) kings[colorOf(piece)] = q;
  }
  for (int v = 0; v < 2; v++) {
    const Color view = Color(s.side ^ v);
    const int flip = (view == BLACK ? 56 : 0) ^ (fileOf(kings[view]) >= 4 ? 7 : 0);
    for (int i = 0; i < f.count; i++)
      f.index[v][i] = uint16_t(((colorOf(pieces[i]) != view) * 6 + typeOf(pieces[i])) * 64 + (squares[i] ^ flip));
  }
  f.bucket = (f.count - 2) / 4;
  return f;
}

float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

// Forward and backward for one position; returns its loss.
float learn(const Weights& w, Weights& g, const Sample& s, float wdl) {
  const Features f = decode(s);
  alignas(64) float sums[2][HIDDEN];
  for (int v = 0; v < 2; v++) {
    float* __restrict a = sums[v];
    std::memcpy(a, w.bias, sizeof w.bias);
    for (int i = 0; i < f.count; i++) {
      const float* __restrict row = w.features[f.index[v][i]];
      for (int h = 0; h < HIDDEN; h++) a[h] += row[h];
    }
  }
  const float* out = w.output[f.bucket];
  float y = w.outputBias[f.bucket];
  for (int v = 0; v < 2; v++) {
    const float* __restrict a = sums[v];
    const float* __restrict o = out + v * HIDDEN;
    float part = 0;
#pragma clang loop vectorize(enable)
    for (int h = 0; h < HIDDEN; h++) {
      const float c = std::min(std::max(a[h], 0.0f), 1.0f);
      part += c * c * o[h];
    }
    y += part;
  }

  const float sign = s.side ? -1.0f : 1.0f;
  const float result = s.side ? 1.0f - s.result * 0.5f : s.result * 0.5f;
  const float target = (1 - wdl) * sigmoid(sign * s.score / float(Network::SCALE)) + wdl * result;
  const float p = sigmoid(y), error = p - target;
  const float dy = 2 * error * p * (1 - p);

  float* gout = g.output[f.bucket];
  g.outputBias[f.bucket] += dy;
  for (int v = 0; v < 2; v++) {
    const float* __restrict a = sums[v];
    const float* __restrict o = out + v * HIDDEN;
    float* __restrict go = gout + v * HIDDEN;
    alignas(64) float back[HIDDEN];
    for (int h = 0; h < HIDDEN; h++) {
      const float c = std::min(std::max(a[h], 0.0f), 1.0f);
      go[h] += dy * c * c;
      back[h] = (a[h] > 0 && a[h] < 1) ? dy * 2 * c * o[h] : 0;
    }
    for (int i = 0; i < f.count; i++) {
      float* __restrict row = g.features[f.index[v][i]];
      for (int h = 0; h < HIDDEN; h++) row[h] += back[h];
    }
    for (int h = 0; h < HIDDEN; h++) g.bias[h] += back[h];
  }
  return error * error;
}

void save(const Weights& w, const char* path) {
  static Network q;
  const auto fix = [](float v, float scale, int limit) { return int16_t(std::clamp(int(std::lround(v * scale)), -limit, limit)); };
  for (int i = 0; i < INPUTS; i++)
    for (int h = 0; h < HIDDEN; h++) q.features[i][h] = fix(w.features[i][h], Network::QA, 32767);
  for (int h = 0; h < HIDDEN; h++) q.bias[h] = fix(w.bias[h], Network::QA, 32767);
  for (int b = 0; b < OUTPUT_BUCKETS; b++) {
    for (int h = 0; h < WIDTH; h++) q.output[b][h] = fix(w.output[b][h], Network::QB, 127);
    q.outputBias[b] = fix(w.outputBias[b], Network::QA * Network::QB, 32767);
  }
  std::FILE* f = std::fopen(path, "wb");
  std::fwrite(&q, 1, sizeof q, f);
  std::fclose(f);
}

class Pool {
 public:
  explicit Pool(int n) {
    for (int i = 0; i < n; i++)
      threads_.emplace_back([this, i] {
        for (uint64_t round = 1;; round++) {
          std::unique_lock lock(m_);
          wake_.wait(lock, [&] { return round_ >= round; });
          lock.unlock();
          if (!job_) return;
          (*job_)(i);
          if (--left_ == 0) {
            std::lock_guard l(m_);
            done_.notify_one();
          }
        }
      });
  }
  ~Pool() {
    run(nullptr);
    for (std::thread& t : threads_) t.join();
  }
  void run(const std::function<void(int)>* job) {
    std::unique_lock lock(m_);
    job_ = job;
    left_ = int(threads_.size());
    round_++;
    wake_.notify_all();
    if (job) done_.wait(lock, [&] { return left_ == 0; });
  }

 private:
  std::vector<std::thread> threads_;
  std::mutex m_;
  std::condition_variable wake_, done_;
  const std::function<void(int)>* job_ = nullptr;
  std::atomic<int> left_{0};
  uint64_t round_ = 0;
};

}  // namespace

int main(int argc, char** argv) {
  if (argc < 7) return 1;
  const char* out = argv[1];
  const int epochs = std::atoi(argv[2]);
  const size_t perEpoch = size_t(std::atof(argv[3]) * 1e6);
  const float wdl = float(std::atof(argv[4]));
  const int threads = std::atoi(argv[5]);

  std::vector<std::pair<const Sample*, size_t>> files;
  size_t total = 0;
  for (int i = 6; i < argc; i++) {
    const int fd = open(argv[i], O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) return std::printf("cannot read %s\n", argv[i]), 1;
    const size_t n = size_t(st.st_size) / sizeof(Sample);
    files.push_back({static_cast<const Sample*>(mmap(nullptr, n * sizeof(Sample), PROT_READ, MAP_PRIVATE, fd, 0)), n});
    total += n;
  }
  // The last 1% of every file is never trained on. The files are in random order
  // (shuffle.cpp), so they are read straight through, each from its own place.
  size_t kept = 0;
  for (const auto& [data, n] : files) kept += n - n / 100;
  const auto trained = [&](size_t i) -> const Sample& {
    i %= kept;
    for (const auto& [data, n] : files) {
      if (i < n - n / 100) return data[i];
      i -= n - n / 100;
    }
    return files[0].first[0];
  };
  const auto heldOut = [&](std::mt19937_64& random) -> const Sample& {
    size_t at = random() % total;
    for (const auto& [data, n] : files) {
      if (at < n) return data[n - n / 100 + at % (n / 100)];
      at -= n;
    }
    return files[0].first[0];
  };
  std::printf("%.1fM positions\n", double(total) / 1e6);

  static Weights w, m, v;
  std::mt19937_64 seedling(1);
  std::uniform_real_distribution<float> small(-0.1f, 0.1f);
  for (size_t i = 0; i < COUNT; i++) flat(w)[i] = small(seedling);
  std::memset(w.outputBias, 0, sizeof w.outputBias);
  if (const char* path = std::getenv("FROM")) {  // go on from a network already trained
    static Network q;
    std::FILE* f = std::fopen(path, "rb");
    if (!f || std::fread(&q, 1, sizeof q, f) != sizeof q) return std::printf("cannot read %s\n", path), 1;
    std::fclose(f);
    for (int i = 0; i < INPUTS; i++)
      for (int h = 0; h < HIDDEN; h++) w.features[i][h] = float(q.features[i][h]) / Network::QA;
    for (int h = 0; h < HIDDEN; h++) w.bias[h] = float(q.bias[h]) / Network::QA;
    for (int b = 0; b < OUTPUT_BUCKETS; b++) {
      for (int h = 0; h < WIDTH; h++) w.output[b][h] = float(q.output[b][h]) / Network::QB;
      w.outputBias[b] = float(q.outputBias[b]) / (Network::QA * Network::QB);
    }
  }
  const float top = std::getenv("RATE") ? float(std::atof(std::getenv("RATE"))) : 1e-3f;

  std::vector<std::unique_ptr<Weights>> grads;
  for (int i = 0; i < threads; i++) grads.push_back(std::make_unique<Weights>());
  std::vector<double> losses(size_t(threads) * 16);

  Pool pool(threads);
  const size_t steps = perEpoch / BATCH, allSteps = steps * size_t(epochs);
  size_t step = 0;
  for (int e = 0; e < epochs; e++) {
    const auto started = std::chrono::steady_clock::now();
    double loss = 0;
    for (size_t s = 0; s < steps; s++) {
      step++;
      const float progress = float(step) / float(allSteps);
      const float rate = 5e-6f + (top - 5e-6f) * 0.5f * (1 + std::cos(progress * 3.14159265f));
      const float c1 = 1 - std::pow(0.9f, float(std::min<size_t>(step, 10000))), c2 = 1 - std::pow(0.999f, float(std::min<size_t>(step, 100000)));

      const std::function<void(int)> gradients = [&](int t) {
        Weights& g = *grads[size_t(t)];
        std::memset(&g, 0, sizeof g);
        double l = 0;
        const size_t mine = BATCH / size_t(threads), from = (step - 1) * BATCH + size_t(t) * mine;
        for (size_t i = 0; i < mine; i++) l += learn(w, g, trained(from + i), wdl);
        losses[size_t(t) * 16] = l;
      };
      pool.run(&gradients);
      const std::function<void(int)> adam = [&](int t) {
        const size_t from = COUNT * size_t(t) / size_t(threads), to = COUNT * size_t(t + 1) / size_t(threads);
        float* __restrict W = flat(w);
        float* __restrict M = flat(m);
        float* __restrict V = flat(v);
        float* __restrict G = flat(*grads[0]);
        for (int k = 1; k < threads; k++) {
          const float* __restrict o = flat(*grads[size_t(k)]);
          for (size_t i = from; i < to; i++) G[i] += o[i];
        }
        for (size_t i = from; i < to; i++) {
          const float grad = G[i] / float(BATCH);
          M[i] = 0.9f * M[i] + 0.1f * grad;
          V[i] = 0.999f * V[i] + 0.001f * grad * grad;
          const float next = W[i] * (1 - rate * 0.01f) - rate * (M[i] / c1) / (std::sqrt(V[i] / c2) + 1e-8f);
          W[i] = std::min(std::max(next, -LIMIT), LIMIT);
        }
      };
      pool.run(&adam);
      for (int t = 0; t < threads; t++) loss += losses[size_t(t) * 16];
    }
    std::mt19937_64 random(5);
    double held = 0;
    static Weights unused;
    for (int i = 0; i < 200000; i++) held += learn(w, unused, heldOut(random), wdl);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::printf("epoch %d  loss %.6f  held-out %.6f  %.2fM/s\n", e + 1, loss / double(steps * BATCH), held / 200000, double(steps * BATCH) / seconds / 1e6);
    std::fflush(stdout);
    save(w, out);
  }
}
