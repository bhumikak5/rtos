# Custom Memory Allocator & Lightweight RTOS in C

Two small systems components written from scratch in pure C (no libc `malloc` in the kernel path):

1. **Heap allocator** (`src/allocator.c`) - `malloc/free/calloc/realloc` over a fixed arena.
2. **Deterministic RTOS** (`src/rtos.c`) - priority scheduler, context switching, semaphores,
   mutexes with priority inheritance. Task control blocks and stacks are allocated from (1).

## Allocator design
- Implicit free list with **boundary tags**: each block header stores its size (bit 0 = free flag) and the size of the physically previous block.
- **Splitting** when the leftover is >= 32 bytes; **O(1) coalescing** with both neighbours on `free` using `prev_size`, so two free blocks are never adjacent.
- 16-byte alignment, end sentinel block, double-free / foreign-pointer detection, overflow-safe `calloc`.
- Selectable **first-fit** or **best-fit**; `heap_stats()` reports external fragmentation; `heap_check()` verifies every invariant.

## RTOS design
- Context switches via `ucontext` (`swapcontext`) on per-task stacks carved from the allocator.
- **Deterministic**: time is a virtual tick counter that advances only on `rtos_burn()` (CPU work) or when idle. Preemption is evaluated at tick boundaries, so every run yields the identical schedule.
- Fixed-priority preemptive (higher number = higher priority), round-robin within a level.
- Counting **semaphores** and **mutexes with priority inheritance** (demo shows the priority-inversion fix: HIGH waits until t=16 without PI, t=6 with PI).

## Build & run (Linux / macOS-with-ucontext / WSL)
```
make          # builds build/demo and build/test_allocator
make test     # unit + 50k-op stress tests (pattern-checked, heap_check every 500 ops)
make run      # allocator + scheduler demos
```
In VS Code: `Ctrl+Shift+B` builds, **Run > Start Debugging** launches gdb.

## Known limitations / future work
- Linear-time `find_fit` (segregated free lists would give O(1)-ish).
- Single-level priority inheritance (no transitive chains); single core.
- `ucontext` is a user-space stand-in for the assembly context switch used on bare metal (ARM Cortex-M PendSV).
