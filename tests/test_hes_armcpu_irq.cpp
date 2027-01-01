// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ArmCpuIrq.h"
#include <assert.h>
#include <atomic>
#include <stdio.h>
#include <string.h>
#include <thread>
#include <vector>

static void hit (void *p) { ++*static_cast<unsigned *> (p); }

static void classification ()
{
  for (uint32_t id = 0; id <= ARMCPU_INTID_MAX; ++id) {
    armcpu_irq_kind expected = ArmcpuIrqInvalid;
    if (id <= 31) { expected = ArmcpuIrqPrivate; }
    else if (id <= 1019) { expected = ArmcpuIrqSpi; }
    else if (id <= 1023) { expected = ArmcpuIrqSpecial; }
    else if ((id >= 1056 && id <= 1119) || (id >= 4096 && id <= 5119)) { expected = ArmcpuIrqExtended; }
    else if (id >= 8192) { expected = ArmcpuIrqLpi; }
    assert (armcpu_irq_classify (id) == expected);
    assert (armcpu_irq_needs_eoi (id) == (expected != ArmcpuIrqInvalid && expected != ArmcpuIrqSpecial));
  }
  for (uint32_t id : {0x1000000U, 0x80000000U, UINT32_MAX}) {
    assert (armcpu_irq_classify (id) == ArmcpuIrqInvalid && !armcpu_irq_needs_eoi (id));
  }
}

static void limits ()
{
  armcpu_lpi_table table = {}; unsigned calls[ARMCPU_LPI_ROUTES] = {};
  assert (!armcpu_lpi_route_used (nullptr));
  assert (!armcpu_lpi_route_dispatch (nullptr, 8192));
  assert (!armcpu_lpi_route_count (nullptr, 8192));
  assert (armcpu_lpi_route_add (nullptr, 8192, hit, calls) == ArmcpuLpiBadArgument);
  assert (!armcpu_lpi_route_dispatch (&table, 8192));
  const uint32_t bad[] = {0, 31, 32, 1019, 1020, 1023, 1056, 4096, 8191, 0x1000000, UINT32_MAX};
  const auto before = table;
  for (auto id : bad) {
    assert (armcpu_lpi_route_add (&table, id, hit, calls) == ArmcpuLpiBadArgument);
    assert (!armcpu_lpi_route_dispatch (&table, id));
    assert (!memcmp (&before, &table, sizeof table));
  }
  assert (armcpu_lpi_route_add (&table, 8192, nullptr, calls) == ArmcpuLpiBadArgument);
  for (unsigned i = 0; i < ARMCPU_LPI_ROUTES; ++i) {
    const uint32_t id = ARMCPU_INTID_MAX - i * 257U;
    assert (armcpu_lpi_route_add (&table, id, hit, calls + i) == ArmcpuLpiOk);
    assert (armcpu_lpi_route_used (&table) == i + 1);
  }
  const auto full = table;
  assert (armcpu_lpi_route_add (&table, 8192, hit, nullptr) == ArmcpuLpiFull);
  assert (armcpu_lpi_route_add (&table, ARMCPU_INTID_MAX, hit, nullptr) == ArmcpuLpiDuplicate);
  assert (!memcmp (&full, &table, sizeof table));
  for (unsigned i = 0; i < ARMCPU_LPI_ROUTES; ++i) {
    const uint32_t id = ARMCPU_INTID_MAX - i * 257U;
    for (unsigned j = 0; j <= i; ++j) { assert (armcpu_lpi_route_dispatch (&table, id)); }
    assert (calls[i] == i + 1 && armcpu_lpi_route_count (&table, id) == calls[i]);
    assert (!armcpu_lpi_route_dispatch (&table, id - 1));
    assert (!armcpu_lpi_route_count (&table, id - 1));
  }
}

struct Context { uint32_t cookie; std::atomic<uint64_t> hits{0}; };
static void concurrentHit (void *p)
{
  auto *ctx = static_cast<Context *> (p);
  assert (ctx && ctx->cookie >= 8192U && ctx->cookie < 8192U + ARMCPU_LPI_ROUTES);
  ++ctx->hits;
}
static void publication ()
{
  armcpu_lpi_table table = {}; Context contexts[ARMCPU_LPI_ROUTES];
  std::atomic<bool> start{false};
  std::vector<std::thread> readers;
  for (unsigned r = 0; r < 4; ++r) {
    readers.emplace_back ([&] {
      while (!start.load ()) { std::this_thread::yield (); }
      for (unsigned i = 0; i < ARMCPU_LPI_ROUTES; ++i) {
        while (armcpu_lpi_route_used (&table) <= i) { std::this_thread::yield (); }
        for (unsigned k = 0; k < 64; ++k) {
          assert (armcpu_lpi_route_dispatch (&table, 8192U + i));
          (void)armcpu_lpi_route_count (&table, 8192U + i);
          (void)armcpu_lpi_route_dispatch (&table, 8192U + (i + k) % ARMCPU_LPI_ROUTES);
        }
      }
    });
  }
  start = true;
  for (unsigned i = 0; i < ARMCPU_LPI_ROUTES; ++i) {
    contexts[i].cookie = 8192U + i;
    assert (armcpu_lpi_route_add (&table, 8192U + i, concurrentHit, &contexts[i]) == ArmcpuLpiOk);
    std::this_thread::yield ();
  }
  for (auto &reader : readers) { reader.join (); }
  for (unsigned i = 0; i < ARMCPU_LPI_ROUTES; ++i) {
    assert (armcpu_lpi_route_dispatch (&table, 8192U + i));
    assert (contexts[i].hits >= 257 && contexts[i].hits == armcpu_lpi_route_count (&table, 8192U + i));
  }
}
int main ()
{
  classification (); limits (); publication ();
  puts ("ArmCpu IRQ: all 24-bit IDs, route limits and four concurrent readers passed");
}
