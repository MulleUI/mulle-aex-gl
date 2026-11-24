# AEX shader execution: the register file, register moves, and why they are expensive

Status: explanatory design note, with measurements from the current checkout.

This document describes how the AEX shader executor stores shader values, why
`sl_reg_move_crossframe()` is on the hot path, and what the profile says about
the cost. The short version:

> AEX is not moving values between CPU registers. It implements a software GPU
> register file in memory. A “register” is a column of up to 256 fragment or
> vertex lanes, and a “register move” is a loop that copies that column — or
> its active subset — into another column.

That model is flexible and preserves per-lane identity, but it makes shader
expression evaluation move a surprising amount of memory. For the nanovg
workload, register movement accounts for roughly 40% of frame time.

![AEX register file: a register is a column of 256 lanes](docs/aex-register-file.svg)

## 1. The model: columns of lanes

`src/shader/sl_execution.h:192` defines the float bank as:

```c
size_t num_float_regs_;
float **float_regs_;        /* each entry points to one column */
```

Each array entry is a column of rows, not a single scalar:

```text
row / lane:      0     1     2     3   ...  255
                 |     |     |     |         |
float reg 0:   [f0]  [f1]  [f2]  [f3] ... [f255]
float reg 1:   [f0]  [f1]  [f2]  [f3] ... [f255]
float reg 2:   [f0]  [f1]  [f2]  [f3] ... [f255]
...
float reg 251: [f0]  [f1]  [f2]  [f3] ... [f255]
```

A GLSL scalar uses one column. A `vec4` uses four columns. A `mat4` uses
sixteen columns:

```text
vec4 v:
  reg 40 -> [x0 x1 x2 ... x255]   x component
  reg 41 -> [y0 y1 y2 ... y255]   y component
  reg 42 -> [z0 z1 z2 ... z255]   z component
  reg 43 -> [w0 w1 w2 ... w255]   w component
```

The fragment shader for the nanovg program therefore has:

```text
252 float columns × 256 rows = 64,512 float slots
```

That is a virtual register file of about **258 KiB just for floats**.

## 2. Actual register counts and sizes

The counts below were measured under gdb by breaking on
`sl_exec_allocate_registers_by_slab()` while loading the nanovg demo. They are
specific to that shader program, not universal constants.

| stage | float cols | int64 cols | bool cols | sampler2D cols | rows |
|---|---:|---:|---:|---:|---:|
| vertex | 24 | 10 | 0 | 0 | 256 |
| fragment | 252 | 15 | 2 | 2 | 256 |

The element sizes in this engine are:

```text
float column   = 256 × 4 bytes  = 1,024 bytes = 1 KiB
int64 column   = 256 × 8 bytes  = 2,048 bytes = 2 KiB
bool column    = 256 × 1 byte   =   256 bytes
sampler column = 256 × 8 bytes  = 2,048 bytes = 2 KiB
```

So the fragment register bank is approximately:

```text
float:     252 × 1 KiB  = 252 KiB
int64:      15 × 2 KiB  =  30 KiB
bool:        2 × 256 B  = 512 B
sampler2D:   2 × 2 KiB  =   4 KiB
---------------------------------
total                  ≈ 286 KiB
```

The vertex bank is much smaller:

```text
float:      24 × 1 KiB  = 24 KiB
int64:      10 × 2 KiB  = 20 KiB
---------------------------------
total                  ≈ 44 KiB
```

For scale, a typical L1 cache is 32–48 KiB. A single `vec4` temporary is 4 KiB;
a `mat4` temporary is 16 KiB. The fragment bank does not fit in L1, so column
copies necessarily touch L2 or memory.

## 3. Active rows and the chain

Not all 256 rows are always active. Branch divergence, `discard`, stencil
rejection, depth rejection and other per-fragment masks produce sparse active
sets. AEX keeps a chain of active rows instead of compacting them:

```text
row:       0   1   2   3   4   5   6   7
active:    A   A   -   A   -   A   -   A
chain:     1   2   -   2   -   2   -   0
```

The chain value is the delta to the next active row:

```text
row 0 --(+1)--> row 1 --(+2)--> row 3 --(+2)--> row 5 --(+2)--> row 7 --(0)--> stop
```

Rows are kept in place because each one also carries fragment position,
varyings, derivatives and sample state. Compacting rows would reassign lane
identity and invalidate that state. The chain is one `uint8_t` per row, and the
batch is capped at 256 rows by `SL_EXEC_CHAIN_MAX_NUM_ROWS`.

![The AEX active-row chain](docs/aex-register-chain.svg)

The copy consequence is important:

- A dense chain (`chain[row] == 1` for a long run) can be copied with `memcpy`.
- A sparse chain must be walked one active row at a time, with a delta lookup
  and branch per row.

## 4. Where register moves come from

The executor is AST-based, not SSA. Expressions have an lvalue location and an
optional temporary “rvalue”. Before a binary operation, both operands must be
available in the form the operation expects.

For:

```glsl
c = a * b + d;
```

the interpreter effectively does:

```text
ensure_rvalue(a)     -> copy a into a temporary column
ensure_rvalue(b)     -> copy b into a temporary column
t = a.rvalue * b.rvalue
ensure_rvalue(d)     -> copy d into a temporary column
c = t + d.rvalue
```

`src/shader/sl_execution.c:4274` calls `sl_exec_need_rvalue()` for both multiply
operands. That helper calls `sl_reg_move_crossframe()`.

The same move primitive is used for:

- expression operands
- assignments
- swizzles
- function arguments
- return values
- arrays and structs
- conversions
- indirect and offset registers
- caller/callee register-allocation frames

“Crossframe” means moving between logical register-allocation frames, not CPU
stack frames. For a simple expression both frames may be the same. For a
function call, the move goes from the caller frame to the callee frame.

![Why one expression causes several register moves](docs/aex-register-move.svg)

## 5. Why the move path is expensive

### 5.1 Many moves

Every operand materialization can be a move. A `vec4` move is four column
copies, 4 KiB. A `mat4` move is sixteen column copies, 16 KiB. A shader
expression tree creates temporaries for intermediate values.

### 5.2 A large dispatch matrix

`sl_reg_move_crossframe()` handles arrays, structs, scalar/vector/matrix types,
float/int/bool conversions, direct and indirect registers, offset registers,
source/destination frames, and array quantities and strides.

A simplified view:

```c
switch (from_kind) {
  case float / vec2 / vec3 / vec4 / mat2 / mat3 / mat4:
  case int / ivec2 / ivec3 / ivec4:
  case bool / bvec2 / bvec3 / bvec4:
    ...
}

switch (to_kind) {
  ...
}

switch (from_kind) {
  ...
}

if (to_is_indirect) {
  if (from_is_indirect) {
    if (to_offset) {
      if (from_offset) {
        switch (conversion) {
          case 0x11: ...
          case 0x12: ...
          ...
          case 0x33: ...
        }
      }
    }
  }
}
```

The actual copy helper is small. The control path leading to it is not. That is
why the profile attributes so much time to the move functions themselves, not
just to the `memcpy`.

### 5.3 Per-row memory traffic

For a full `vec4` move with 256 active rows:

```text
4 columns × 256 rows × 4 bytes = 4 KiB read
4 columns × 256 rows × 4 bytes = 4 KiB written
```

That is 8 KiB of traffic for one temporary. If an expression creates ten such
temporaries, that is 80 KiB of traffic per 256-fragment block. A full-screen
pass is roughly:

```text
1000 × 600 / 256 = 2,344 row-blocks
```

Nanovg also has many small paths, anti-aliasing fringes, stencil passes and
overdraw, so the real workload is more fragmented than one clean full-screen
pass.

### 5.4 Cache pressure

The fragment float bank alone is 252 KiB. Moving between two `vec4` temporaries
touches eight 1 KiB column regions plus pointer arrays and chain data. The
working set can spill L1 and put pressure on L2.

### 5.5 Sparse chains defeat simple vectorization

A dense chain can be copied as contiguous runs. A sparse chain forces a scalar
loop with a branch and a delta lookup per active row. That is branchy,
memory-latency-bound work.

## 6. What the profile says

For the nanovg kitchensink workload on this checkout:

![Where the nanovg frame time goes](docs/aex-register-cost.svg)

| symbol | self time |
|---|---:|
| `sl_reg_move_crossframe` | 17.6% |
| `sl_reg_move_crossframe_c2c` | 15.4% |
| `sl_reg_move_f_reg_to_reg` | 6.5% |
| **register movement total** | **~39.5–40%** |
| `texture2D` | 10.1% |
| `rasterizer_triangle` | 7.6% |
| primitive assembly | 7.4% |
| `sl_exec_run` | 5.8% |
| other | 29.6% |

The important comparison is:

```text
register movement   ~40%
sl_exec_run          5.8%
```

The interpreter is not primarily slow because it dispatches AST nodes. It is
slow because it constantly moves columnar operands around the virtual register
file.

## 7. The mental model

Think of it as a software SIMD machine:

```text
CPU-style view:
  mov eax, ebx        one instruction, one lane

GPU-style view:
  MOV R0, R1          one instruction per thread, warp executes 32 lanes

This engine:
  for each active row:
      dst[row] = src[row]
  or:
      memcpy contiguous run
```

But the “register file” is a ~286 KiB slab in memory, not hardware registers.
Every shader expression is effectively issuing vector copies over that slab.

That is why a simple `a * b + c` can be surprisingly expensive: the arithmetic
is cheap, but making `a`, `b` and `c` available in the right temporary columns
can involve several 1–4 KiB copies, each with chain traversal and
type/offset/indirection dispatch.

## 8. What this implies for optimization

The measurements point away from “make the AST dispatch faster” as the first
lever. More promising directions are:

- eliminate moves rather than accelerate them
- fuse expression evaluation so intermediate columns are not materialized
- reduce temporary register count
- avoid copying components that are not consumed
- keep values in rvalues when the next operation can consume them directly
- improve dense-chain handling without hurting sparse chains
- reduce register-bank pressure so the working set fits L1
- consider a JIT or threaded-code representation that can keep values in
  worker-local storage

Three micro-optimizations were tried and reverted because they were within
run-to-run noise:

- same-type fast path in `sl_reg_move_crossframe()`
- fast path in `sl_reg_move_crossframe_c2c()`
- early `slrak_void` return in the crossframe functions

That is consistent with the profile: the bytes moved and the dispatch/bookkeeping
around them matter more than a single branch at the top of the function.

## 9. Source map

| location | meaning |
|---|---|
| `src/shader/sl_execution.h:25` | `SL_EXEC_CHAIN_MAX_NUM_ROWS` = 256 |
| `src/shader/sl_execution.h:188` | active-row chain |
| `src/shader/sl_execution.h:192` | float/int/bool register banks |
| `src/shader/sl_execution.c:3201` | register slab allocation |
| `src/shader/sl_execution.c:3211` | byte sizes for the banks |
| `src/shader/sl_execution.c:3584` | `sl_exec_need_rvalue_in_frame()` |
| `src/shader/sl_execution.c:3589` | `sl_exec_need_rvalue()` |
| `src/shader/sl_execution.c:4274` | multiply operands being materialized |
| `src/shader/sl_reg_move.c:46` | contiguous float register copy |
| `src/shader/sl_reg_move.c:4455` | `sl_reg_move_crossframe()` |
| `src/shader/sl_reg_move.c:7240` | `sl_reg_move_crossframe_c2c()` |

## 10. Measurement notes

- Release benchmark: `1000 × 600`, 60 frames, 5 warmup frames, median
  ~525.6 ms/frame, ~1.91 fps. Run-to-run variance is roughly 3–4%.
- Debug is about 3× slower (~1.58 s/frame).
- Register counts were obtained with gdb on the nanovg program’s
  `sl_exec_allocate_registers_by_slab()` call.
- Profile percentages are self time from `perf`, so they do not sum exactly to
  100% after rounding.
- The visualization uses the actual column counts, but draws only a few rows and
  columns; the real bank is 252 × 256 floats for the fragment stage.

## 11. Redesign note: register indirection, not row virtualization

Keep these two ideas separate:

- **Row virtualization / remapping**: mapping logical rows to arbitrary
  physical rows. This was rejected and removed; rows stay in place.
- **Register indirection**: choosing a register column per row from an index or
  offset register. This is required for GLSL arrays and dynamic components and
  is still present.

The hot `sl_reg_move_crossframe_c2c()` loops look like this:

```c
dst_reg_bank[ dst_indir[row] + fixed] + row
src_reg_bank[ src_indir[row] + fixed] + row
```

or the offset variant:

```c
reg_bank[ base + step * offset[row] + fixed] + row
```

The row index is dense, but the column being addressed is data-dependent. That
defeats contiguous loads/stores, `memcpy`, SSE, and AVX2. AVX2 gather can load
such lanes, but there is no AVX2 scatter, and the destination side is still
per-lane. This is why the AVX2 `f2i` kernel in `src/shader/sl_reg_move_simd.h` is
correct but performance-neutral on nanovg: `f2i` is cold, while the hot c2c
loop is an indirect/offset copy.

![Dense rows, data-dependent register columns](docs/aex-register-indirection.svg)

A useful fast path would be: if every index/offset in a dense chain run is
equal, hoist the bank lookup and copy/convert the contiguous column with
`memcpy`/SSE/AVX2. That needs a cheap uniformity test and a scalar fallback.

![Redesign options for dynamic register indexing](docs/aex-register-indirection-redesign.svg)

Ground-up redesign options, in rough order of practicality:

- Detect uniform indices/offsets and hoist them; keep the varying case scalar.
- Group rows by index for a run, process each group contiguously, then restore
  lane order. Only worthwhile when the active index set is small and stable.
- Keep constant array indices expressible as contiguous columns; dynamic
  indices still require gather/scatter.
- Treat gather/scatter as an explicit VM primitive with a measured budget.
- Use AVX-512 scatter only as an optional path, never as the baseline.
- If the VM is redesigned, decide whether arrays and dynamic components can be
  resolved earlier or kept out of the hottest copy path entirely.

### 11.1 Cache locality: the column stripe is workload-dependent

The column layout is not unconditionally good or bad.

- **Dense, full-width batches:** each float column is 1 KiB, so a column is
  streamed sequentially and 4–8 live columns fit comfortably in L1. On a
  32 KiB, 8-way L1, 32 live columns exactly fill the cache (16 lines per
  column, 8 lines per set). Beyond that, simultaneously live columns compete
  and conflict misses become more likely. A handful of columns is fine on
  cache-set grounds.
- **Sparse or narrow batches:** a columnar move touches one 64-byte line per
  column per active row. A vertex batch of 3 lanes, or a fragment run of 4
  active rows after divergence, uses only 4/64 bytes of each fetched line.
  This is where the column stripe is most likely to be detrimental; a
  row-major or blocked layout packs those lanes together.
- **Many live columns:** the fragment shader has 252 float columns (~252 KiB),
  so a large expression working set exceeds L1 regardless of layout. The
  question is whether the access pattern streams a few columns at a time or
  interleaves many columns and thrashes.

A redesign could use a blocked AoSoA layout (for example 16- or 32-row tiles
with components interleaved inside a tile), or keep two layouts: columnar for
dense full-batch arithmetic, packed/blocked for sparse or narrow copies. Any
such change still has to preserve the dense-chain fast path and treat dynamic
indexing as an explicit gather/scatter problem. This is a data-layout change,
not row virtualization; rows stay in place.

Measurement on 2026-11-15, after no-op elision, destination retargeting, and
dense-chain run batching: `sl_reg_move_crossframe_c2c` is still ~16% self time.
`f2i` does not show separately and `i2f` is ~0.5%; the hot c2c loop is the
per-row bank lookup plus chain test. SIMD only pays after the indirection is
hoisted or removed.
