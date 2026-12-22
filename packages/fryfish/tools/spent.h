// What a process has spent so far. Energy only on a Mac, where the system counts
// it for each process; elsewhere all zeros.
#pragma once
#include <sys/types.h>

#include <cstdint>

#if defined(__APPLE__)
#include <libproc.h>
#include <mach/mach_time.h>
#include <sys/resource.h>
#endif

struct Spent {
  double nanojoules = 0, instructions = 0, cycles = 0, seconds = 0;
  // The part of it on the fast cores.
  double fastNanojoules = 0, fastInstructions = 0, fastCycles = 0;

  Spent& operator+=(const Spent& o) {
    nanojoules += o.nanojoules, instructions += o.instructions, cycles += o.cycles, seconds += o.seconds;
    fastNanojoules += o.fastNanojoules, fastInstructions += o.fastInstructions, fastCycles += o.fastCycles;
    return *this;
  }
  Spent operator-(const Spent& o) const {
    return {nanojoules - o.nanojoules, instructions - o.instructions, cycles - o.cycles, seconds - o.seconds, fastNanojoules - o.fastNanojoules, fastInstructions - o.fastInstructions, fastCycles - o.fastCycles};
  }
  // The same instructions, had all of them run on the fast cores: which core a
  // process lands on is luck, and this takes the luck out.
  double nanojoulesOnFast() const { return fastInstructions ? fastNanojoules / fastInstructions * instructions : 0; }
  double cyclesOnFast() const { return fastInstructions ? fastCycles / fastInstructions * instructions : 0; }
  double slowShare() const { return instructions ? 1 - fastInstructions / instructions : 0; }
};

inline Spent spentBy(pid_t pid) {
  Spent s;
#if defined(__APPLE__)
  rusage_info_v6 info;
  if (proc_pid_rusage(pid, RUSAGE_INFO_V6, reinterpret_cast<rusage_info_t*>(&info))) return s;
  mach_timebase_info_data_t base;
  mach_timebase_info(&base);
  s.nanojoules = double(info.ri_energy_nj);
  s.instructions = double(info.ri_instructions);
  s.cycles = double(info.ri_cycles);
  s.seconds = double(info.ri_user_time + info.ri_system_time) * base.numer / base.denom / 1e9;
  s.fastNanojoules = double(info.ri_penergy_nj);
  s.fastInstructions = double(info.ri_pinstructions);
  s.fastCycles = double(info.ri_pcycles);
#else
  (void)pid;
#endif
  return s;
}
