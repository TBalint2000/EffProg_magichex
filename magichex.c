#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <stdint.h>

/* constraint variable; if lo==hi, this is the variable's value.
   Values are normalized by subtracting o = d*r - (H-1)/2 so valid domains
   are always 0 .. H-1. */
typedef struct var8 {
  signed char lo; /* normalized lower bound (0 .. H-1) */
  signed char hi; /* normalized upper bound (0 .. H-1) */
} Var8;

typedef struct var32 {
  int lo; /* normalized lower bound (0 .. H-1) */
  int hi; /* normalized upper bound (0 .. H-1) */
} Var32;

/* representation of a hexagon of order n: compact array of H = 3n^2-3n+1 cells
   in row-major order (no padding slots).
   for a hexagon of order 2:
     A B
    C D E
     F G
   the compact representation is:
    vs[0..6] = {A, B, C, D, E, F, G}
   Lines (rows, columns/down-left diagonals, down-right diagonals) and the 6
   corner indices are precomputed once in initlines().

   Variable names n, r, H, S according to German Wikipedia Article
   Instead of "i", the deviation variable is called "d" (d=0 means
   that the sum=0; to have the lowest value 1, d=2)
   
   n is the order (number of elements of a side of the hexagon).
   r = 2n-1 (length of the middle row/diagonals)
   H = 3n^2-3n+1 (number of variables)
   M = dH (sum of each row/diagonal)
   o = dr - (H-1)/2 (lowest value; subtracted from all values during search)
   normalized range = 0 .. H-1
   normalized line sum for length len = M - len*o
*/

unsigned long solutions = 0; /* counter of solutions */
unsigned long leafs = 0; /* counter of leaf nodes visited in the search tree */

long min(long a, long b)
{
  return (a<b)?a:b;
}

long max(long a, long b)
{
  return (a>b)?a:b;
}

typedef struct line {
  unsigned int *cells; /* pointer into line_cells[] */
  unsigned int len;    /* number of cells in this line */
} Line;

Line *lines;
unsigned int *line_cells;
unsigned long nlines;
unsigned int corners[6];

void initlines(unsigned long n)
{
  unsigned long r = 2*n-1;
  unsigned long H = 3*n*n-3*n+1;
  unsigned int row_start[r];
  unsigned int row_l[r];
  unsigned long i, k;
  unsigned int idx = 0;
  unsigned int *p;

  for (i=0; i<r; i++) {
    unsigned long l = (i+1 > n) ? (i+1-n) : 0;
    unsigned long h = (i+1 < n) ? (n+i) : r;
    row_start[i] = idx;
    row_l[i] = (unsigned int)l;
    idx += (unsigned int)(h - l);
  }
  assert(idx == H);

  corners[0] = row_start[0];
  corners[1] = row_start[0] + (unsigned int)(n - 1);
  corners[2] = row_start[n - 1];
  corners[3] = row_start[n - 1] + (unsigned int)(r - 1);
  corners[4] = row_start[r - 1];
  corners[5] = row_start[r - 1] + (unsigned int)(n - 1);

  lines = malloc(3*r*sizeof(Line));
  line_cells = malloc(3*H*sizeof(unsigned int));
  assert(lines != NULL && line_cells != NULL);
  nlines = 0;
  p = line_cells;

  for (i=0; i<r; i++) {
    unsigned int len = (unsigned int)min(i+n, r+n-i-1);
    unsigned long y0, x0;

    /* line (horizontal row) */
    lines[nlines].cells = p;
    lines[nlines].len = len;
    nlines++;
    for (k=0; k<len; k++)
      *p++ = row_start[i] + (unsigned int)k;

    /* column (diagonal down-left in the hexagon) */
    lines[nlines].cells = p;
    lines[nlines].len = len;
    nlines++;
    y0 = (unsigned long)max(0, (long)i+1-(long)n);
    for (k=0; k<len; k++)
      *p++ = row_start[y0+k] + (unsigned int)(i - row_l[y0+k]);

    /* diagonal (down-right) */
    lines[nlines].cells = p;
    lines[nlines].len = len;
    nlines++;
    y0 = (unsigned long)max(0, (long)n-(long)i-1);
    x0 = y0 + i + 1 - n;
    for (k=0; k<len; k++)
      *p++ = row_start[y0+k] + (unsigned int)(x0 + k - row_l[y0+k]);
  }
  assert((unsigned long)(p - line_cells) == 3*H);
}

/* read-only hexagon constants precomputed once in main() */
typedef struct hexctx {
  unsigned long n;
  unsigned long r;
  unsigned long H;
  unsigned long max_depth;
  long M;
  long o;
  void *state_stack;
} HexCtx;

void initctx(HexCtx *ctx, unsigned long n, long d)
{
  unsigned long r = 2*n-1;
  unsigned long H = 3*n*n-3*n+1;
  unsigned long max_depth = 1;
  unsigned long tmp = H;
  while (tmp) {
    max_depth += H;
    tmp >>= 1;
  }
  ctx->n = n;
  ctx->r = r;
  ctx->H = H;
  ctx->max_depth = max_depth;
  ctx->M = d*(long)H;
  ctx->o = d*(long)r - (long)((H-1)/2);
  ctx->state_stack = NULL;
}

/* Track B, step 1: exploration order (corners first, then spiral).
   order[k] = index into vs[] of the k-th variable that labeling() fixes.
   - The six corners first: solve() has < constraints between the corners
     (symmetry breaking), so bad corner values are cut at the top of the tree.
   - Then the remaining cells ring by ring, outside in, walking down the left
     edge first.  Consecutive cells on the outer ring complete an edge line
     early, so the sum constraint fixes the line's last cell without
     branching.  (Walking along the top edge first is worse: the top row is
     already given on the command line, so it completes no new line.) */
unsigned long *order;  /* cell indices in labeling order */
unsigned long norder;  /* number of entries = H */

void makeorder(unsigned long n)
{
  unsigned long r = 2*n-1, H = 3*n*n-3*n+1, k = 0, i, idx;
  long c = (long)n-1, D, x, y, step;
  int side;
  /* the 6 directions around a ring, as (dx, dy) in the (x, y) grid:
     down the left edge, bottom-left edge, bottom edge, right edge, ... */
  static const long dir[6][2] = {{0,1},{1,1},{1,0},{0,-1},{-1,-1},{-1,0}};
  unsigned int row_start[r], row_l[r];
  unsigned int cell_idx = 0;
  char *used = calloc(H, 1);
  for (i = 0; i < r; i++) {
    unsigned long l = (i+1 > n) ? (i+1-n) : 0;
    unsigned long h = (i+1 < n) ? (n+i) : r;
    row_start[i] = cell_idx;
    row_l[i] = (unsigned int)l;
    cell_idx += (unsigned int)(h - l);
  }
  order = malloc(H*sizeof(unsigned long));
  for (i = 0; i < 6; i++) {                  /* corners */
    if (!used[corners[i]]) {
      order[k++] = corners[i];
      used[corners[i]] = 1;
    }
  }
  for (D = c; D >= 0; D--) {                 /* rings, outside in */
    x = c-D; y = c-D;                        /* top-left cell of this ring */
    for (side = 0; side < 6; side++) {
      for (step = 0; step < (D ? D : 1); step++) {
        idx = row_start[y] + (unsigned long)(x - (long)row_l[y]);
        if (!used[idx]) {
          order[k++] = idx;
          used[idx] = 1;
        }
        if (D == 0)
          break;
        x += dir[side][0];
        y += dir[side][1];
      }
    }
  }
  free(used);
  norder = k;
  assert(norder == H);
}

/* Track B, step 2: bisection of value ranges.
   A cell with more than CUTOFF possible values is not tried value by
   value: its range [lo,hi] is split into [lo,mid] and [mid+1,hi],
   solve() checks each half, and labeling() continues until the cell is
   fixed.  A half that cannot work is thrown away with one solve() call
   instead of one call per value. */
#ifndef CUTOFF
#define CUTOFF 2
#endif

/* unless otherwise noted, the following functions return

   0 if there is no solution (i.e., the action eliminates all values
   from a variable),

   1 if there was a change 

   2 if there was no change 
*/

#if defined(__GNUC__) && __GNUC__ < 4
/* Fallback for older compilers (e.g. egcs) without 64-bit bit-scan builtins. */
static unsigned long mask_ctz64(uint64_t available, unsigned long low)
{
  while ((available & (UINT64_C(1) << low)) == 0)
    ++low;
  return low;
}

static unsigned long mask_clz64_high(uint64_t available, unsigned long high)
{
  while ((available & (UINT64_C(1) << high)) == 0)
    --high;
  return high;
}
#else
static inline unsigned long mask_ctz64(uint64_t available, unsigned long low)
{
  (void)low;
  return (unsigned long)__builtin_ctzll(available);
}

static inline unsigned long mask_clz64_high(uint64_t available, unsigned long high)
{
  (void)high;
  return 63UL - (unsigned long)__builtin_clzll(available);
}
#endif

#define DEFINE_HEX_SOLVER(SUFFIX, VARTYPE, BOUNDS_TYPE, SUM_TYPE)         \
static int sethi##SUFFIX(VARTYPE *v, SUM_TYPE x)                          \
{                                                                         \
  assert(v->lo <= v->hi);                                                 \
  if (x < v->hi) {                                                        \
    if (x < v->lo)                                                        \
      return 0;                                                           \
    v->hi = (BOUNDS_TYPE)x;                                               \
    return 1;                                                             \
  }                                                                       \
  return 2;                                                               \
}                                                                         \
                                                                          \
static int setlo##SUFFIX(VARTYPE *v, SUM_TYPE x)                          \
{                                                                         \
  assert(v->lo <= v->hi);                                                 \
  if (x > v->lo) {                                                        \
    if (x > v->hi)                                                        \
      return 0;                                                           \
    v->lo = (BOUNDS_TYPE)x;                                               \
    return 1;                                                             \
  }                                                                       \
  return 2;                                                               \
}                                                                         \
                                                                          \
/* returns 0 if there is no solution, 1 if one of the variables has changed */ \
static int lessthan##SUFFIX(VARTYPE *v1, VARTYPE *v2)                     \
{                                                                         \
  int f;                                                                  \
  assert(v1->lo <= v1->hi);                                               \
  assert(v2->lo <= v2->hi);                                               \
  f = sethi##SUFFIX(v1, (SUM_TYPE)v2->hi - 1);                            \
  if (f < 2)                                                              \
    return f;                                                             \
  return setlo##SUFFIX(v2, (SUM_TYPE)v1->lo + 1);                         \
}                                                                         \
                                                                          \
static int sum##SUFFIX(VARTYPE vs[], const unsigned int *cells,           \
                       unsigned int nv, SUM_TYPE target, unsigned long H) \
{                                                                         \
  unsigned int i;                                                         \
  SUM_TYPE hi = target;                                                   \
  SUM_TYPE lo = target;                                                   \
  for (i=0; i<nv; i++) {                                                  \
    unsigned int idx = cells[i];                                          \
    VARTYPE *vp;                                                          \
    assert(idx < H);                                                      \
    vp = &vs[idx];                                                        \
    assert(vp->lo <= vp->hi);                                             \
    hi -= vp->lo;                                                         \
    lo -= vp->hi;                                                         \
  }                                                                       \
  /* hi is the upper bound of target-sum(vs), lo the lower bound */       \
  /* C2: apply all narrowings in this line before returning, instead of   \
     returning (and causing a restart of solve()) after the first one.    \
     hi and lo were computed from the old ranges; they stay valid         \
     bounds after other variables of the line are narrowed. */            \
  int changed = 0;                                                        \
  for (i=0; i<nv; i++) {                                                  \
    unsigned int idx = cells[i];                                          \
    VARTYPE *vp;                                                          \
    SUM_TYPE oldlo, oldhi;                                                \
    int f;                                                                \
    assert(idx < H);                                                      \
    vp = &vs[idx];                                                        \
    assert(vp->lo <= vp->hi);                                             \
    oldlo = vp->lo;                                                       \
    oldhi = vp->hi;                                                       \
    f = sethi##SUFFIX(vp, hi + oldlo); /* readd vp->lo */                 \
    if (f == 0)                                                           \
      return 0;                                                           \
    changed |= (f == 1);                                                  \
    f = setlo##SUFFIX(vp, lo + oldhi); /* readd vp->hi */                 \
    if (f == 0)                                                           \
      return 0;                                                           \
    changed |= (f == 1);                                                  \
  }                                                                       \
  return changed ? 1 : 2;                                                 \
}                                                                         \
                                                                          \
/* Track D step 1 & 2: store taken values as 1 bit per value in uint64_t    \
   instead of occupation[H] when H <= 64, and skip consecutive occupied    \
   endpoints with bit scans.                                              \
   Returns 0 if no solution, 1 if changed, 2 if no change. */             \
static int alldifferent_mask##SUFFIX(VARTYPE vs[], unsigned long H)       \
{                                                                         \
  uint64_t used = 0;                                                      \
  unsigned long i;                                                        \
  for (i = 0; i < H; ++i) {                                               \
    if (vs[i].lo == vs[i].hi) {                                           \
      unsigned long index = (unsigned long)vs[i].lo;                      \
      if (index >= H)                                                     \
        return 0;                                                         \
      uint64_t bit = UINT64_C(1) << index;                                \
      if (used & bit)                                                     \
        return 0;                                                         \
      used |= bit;                                                        \
    }                                                                     \
  }                                                                       \
  for (i = 0; i < H; ++i) {                                               \
    VARTYPE *v = &vs[i];                                                  \
    if (v->lo >= v->hi)                                                   \
      continue;                                                           \
    unsigned long low = (unsigned long)v->lo;                             \
    unsigned long high = (unsigned long)v->hi;                            \
                                                                          \
    /* Combine both endpoint checks into one branch and lazily skip. */   \
    uint64_t endpoints = (UINT64_C(1) << low) | (UINT64_C(1) << high);    \
    if ((used & endpoints) == 0)                                          \
      continue;                                                           \
                                                                          \
    /* Build [low, high] mask without shifting by 64 and test in parallel. */ \
    uint64_t interval = (UINT64_MAX << low) & (UINT64_MAX >> (63 - high)); \
    uint64_t available = interval & ~used;                                \
    if (available == 0)                                                   \
      return 0;                                                           \
    v->lo = (BOUNDS_TYPE)mask_ctz64(available, low);                      \
    v->hi = (BOUNDS_TYPE)mask_clz64_high(available, high);                \
    return 1;                                                             \
  }                                                                       \
  return 2;                                                               \
}                                                                         \
                                                                          \
/* reduce the ranges of the variables as much as possible (with the        \
   constraints we use);  returns 1 if all variables still have a          \
   non-empty range left, 0 if one has an empty range */                   \
static int solve##SUFFIX(const HexCtx *ctx, VARTYPE vs[])                 \
{                                                                         \
  unsigned long H = ctx->H;                                               \
  long M = ctx->M;                                                        \
  long o = ctx->o;                                                        \
  unsigned long occupation[H > 64 ? H : 1]; /* if vs[i] has value x, occupation[x]==i, \
                                  if no vs[*] has value x, occupation[x]==H */ \
  unsigned long i;                                                        \
                                                                          \
  /* deal with the alldifferent constraint */                             \
  if (H > 64)                                                             \
    for (i=0; i<H; i++)                                                   \
      occupation[i] = H;                                                  \
 restart:                                                                 \
  if (H <= 64) {                                                          \
    int result = alldifferent_mask##SUFFIX(vs, H);                        \
    if (result == 0) return 0;                                            \
    if (result == 1) goto restart;                                        \
  } else {                                                                \
    for (i=0; i<H; i++) {                                                 \
      VARTYPE *v = &vs[i];                                                \
      if (v->lo == v->hi && occupation[v->lo] != i) {                     \
        if (occupation[v->lo] < H)                                        \
          return 0; /* another variable has the same value */             \
        occupation[v->lo] = i; /* occupy v->lo */                         \
        goto restart;                                                     \
      }                                                                   \
    }                                                                     \
    /* now propagate the alldifferent results to the bounds */            \
    for (i=0; i<H; i++) {                                                 \
      VARTYPE *v = &vs[i];                                                \
      if (v->lo < v->hi) {                                                \
        if (occupation[v->lo] < H) {                                      \
          v->lo++;                                                        \
          goto restart;                                                   \
        }                                                                 \
        if (occupation[v->hi] < H) {                                      \
          v->hi--;                                                        \
          goto restart;                                                   \
        }                                                                 \
      }                                                                   \
    }                                                                     \
  }                                                                       \
  /* the < constraints; all other corners are smaller than the first      \
     one (eliminate rotational symmetry) */                               \
  for (i=1; i<6; i++) {                                                   \
    int f = lessthan##SUFFIX(&vs[corners[0]], &vs[corners[i]]);           \
    if (f==0) return 0;                                                   \
    if (f==1) goto restart;                                               \
  }                                                                       \
  /* eliminate the mirror symmetry between the corners to the right       \
     and left of the first corner */                                      \
  {                                                                       \
    int f = lessthan##SUFFIX(&vs[corners[2]], &vs[corners[1]]);           \
    if (f==0) return 0;                                                   \
    if (f==1) goto restart;                                               \
  }                                                                       \
  /* sum constraints: each line and diagonal sums up to M - len*o */      \
  /* C3: check all lines first and restart only once at the end if any    \
     line changed something, instead of restarting after the first        \
     changing line */                                                     \
  {                                                                       \
    int changed = 0;                                                      \
    for (i=0; i<nlines; i++) {                                            \
      Line *l = &lines[i];                                                \
      SUM_TYPE target = (SUM_TYPE)(M - (long)l->len * o);                 \
      int f = sum##SUFFIX(vs, l->cells, l->len, target, H);               \
      if (f==0) return 0;                                                 \
      if (f==1) changed = 1;                                              \
    }                                                                     \
    if (changed)                                                          \
      goto restart;                                                       \
  }                                                                       \
  return 1;                                                               \
}                                                                         \
                                                                          \
static void printhexagon##SUFFIX(unsigned long n, long o, VARTYPE vs[])   \
{                                                                         \
  unsigned long i, j;                                                     \
  unsigned long idx = 0;                                                  \
  unsigned long r = 2*n-1;                                                \
  for (i=0; i<r; i++) {                                                   \
    unsigned long l=0;                                                    \
    unsigned long h=r;                                                    \
    if (i+1>n)                                                            \
      l = i+1-n;                                                          \
    if (i+1<n)                                                            \
      h = n+i;                                                            \
    for (j=h-l; j<r; j++)                                                 \
      printf("    ");                                                     \
    for (j=l; j<h; j++) {                                                 \
      VARTYPE *v = &vs[idx++];                                            \
      assert(v->lo <= v->hi);                                             \
      if (v->lo < v->hi)                                                  \
        printf("%4ld-%-3ld", (long)v->lo + o, (long)v->hi + o);           \
      else                                                                \
        printf("%6ld  ", (long)v->lo + o);                                \
    }                                                                     \
    printf("\n");                                                         \
  }                                                                       \
}                                                                         \
                                                                          \
/* Track B, step 3: dynamic variable choice (highest lower bound first).  \
   Instead of walking the fixed order[], each node picks the open cell    \
   whose lower bound is highest; ties go to the cell that comes first in  \
   order[] (corners, then spiral). */                                     \
static long pickcell##SUFFIX(VARTYPE vs[])                                \
{                                                                         \
  unsigned long k;                                                        \
  long best = -1;                                                         \
  VARTYPE *v;                                                             \
  for (k = 0; k < norder; k++) {                                          \
    v = vs+order[k];                                                      \
    if (v->lo == v->hi)                                                   \
      continue;                              /* already fixed */          \
    if (best < 0 || v->lo > vs[best].lo)                                  \
      best = (long)order[k];                                              \
  }                                                                       \
  return best;                               /* -1: every cell is fixed */\
}                                                                         \
                                                                          \
static void labeling##SUFFIX(const HexCtx *ctx, VARTYPE vs[],             \
                             unsigned long depth)                         \
{                                                                         \
  unsigned long H = ctx->H;                                               \
  SUM_TYPE i, mid;                                                        \
  long cell;                                                              \
  VARTYPE *vp, *newvs, *newvp;                                            \
  cell = pickcell##SUFFIX(vs);                                            \
  if (cell < 0) {                            /* all cells fixed: solution */ \
    printhexagon##SUFFIX(ctx->n, ctx->o, vs);                             \
    solutions++;                                                          \
    leafs++;                                                              \
    printf("leafs visited: %lu\n\n", leafs);                              \
    return;                                                               \
  }                                                                       \
  vp = vs + cell;                                                         \
  assert(depth < ctx->max_depth);                                         \
  newvs = (VARTYPE *)ctx->state_stack + depth * H;                        \
  newvp = newvs + cell;                                                   \
  if ((SUM_TYPE)vp->hi - (SUM_TYPE)vp->lo + 1 <= CUTOFF) {                \
    SUM_TYPE lo = vp->lo;                                                 \
    SUM_TYPE hi = vp->hi;                                                 \
    for (i = lo; i < hi; i++) {                                           \
      memcpy(newvs, vs, H * sizeof(VARTYPE));                             \
      newvp->lo = (BOUNDS_TYPE)i;                                         \
      newvp->hi = (BOUNDS_TYPE)i;                                         \
      if (solve##SUFFIX(ctx, newvs))                                      \
        labeling##SUFFIX(ctx, newvs, depth + 1);                          \
      else                                                                \
        leafs++;                                                          \
    }                                                                     \
    /* last candidate (i == hi): mutate vs in place instead of copying */ \
    vp->lo = (BOUNDS_TYPE)hi;                                             \
    vp->hi = (BOUNDS_TYPE)hi;                                             \
    if (solve##SUFFIX(ctx, vs))                                           \
      labeling##SUFFIX(ctx, vs, depth);                                   \
    else                                                                  \
      leafs++;                                                            \
    return;                                                               \
  }                                                                       \
  mid = (SUM_TYPE)vp->lo + ((SUM_TYPE)vp->hi - (SUM_TYPE)vp->lo) / 2;     \
  memcpy(newvs, vs, H * sizeof(VARTYPE));    /* lower half [lo, mid] */   \
  newvp->hi = (BOUNDS_TYPE)mid;                                           \
  if (solve##SUFFIX(ctx, newvs))                                          \
    labeling##SUFFIX(ctx, newvs, depth + 1);                              \
  else                                                                    \
    leafs++;                                                              \
  vp->lo = (BOUNDS_TYPE)(mid + 1);           /* upper half [mid+1, hi] in place */ \
  if (solve##SUFFIX(ctx, vs))                                             \
    labeling##SUFFIX(ctx, vs, depth);                                     \
  else                                                                    \
    leafs++;                                                              \
}                                                                         \
                                                                          \
static VARTYPE *makehexagon##SUFFIX(unsigned long H)                      \
{                                                                         \
  unsigned long i;                                                        \
  VARTYPE *vs = malloc(H * sizeof(VARTYPE));                              \
  assert(vs != NULL);                                                     \
  for (i=0; i<H; i++) {                                                   \
    VARTYPE *v = &vs[i];                                                  \
    v->lo = 0;                                                            \
    v->hi = (BOUNDS_TYPE)(H - 1);                                         \
  }                                                                       \
  return vs;                                                              \
}

/* Fast path for H <= 127 (orders n <= 7): Var8 (sizeof == 2 B) */
DEFINE_HEX_SOLVER(8, Var8, signed char, int)

/* General path for H > 127 (orders n >= 8): Var32 (sizeof == 8 B) */
DEFINE_HEX_SOLVER(32, Var32, int, long)

int main(int argc, char *argv[])
{
  unsigned long i;
  unsigned long n;
  long d;
  HexCtx ctx;

  if (argc < 3) {
    fprintf(stderr, "Usage: %s <order> <deviation> <value> ... <value>\n", argv[0]);
    exit(1);
  }
  n = strtoul(argv[1],NULL,10);
  if (n<1) {
    fprintf(stderr, "order must be >=1\n");
    exit(1);
  }
  d = strtol(argv[2],NULL,10);
  initctx(&ctx, n, d);
  initlines(n);
  makeorder(n);

  if (ctx.H <= 127) {
    Var8 *vs = makehexagon8(ctx.H);
    for (i=3; i<(unsigned long)argc; i++) {
      long val = strtol(argv[i], NULL, 10) - ctx.o;
      if (val < 0 || val >= (long)ctx.H) {
        free(vs);
        printf("0 solution(s), 1 leafs visited\n");
        return 0;
      }
      vs[i-3].lo = vs[i-3].hi = (signed char)val;
    }
    if (solve8(&ctx, vs)) {
      ctx.state_stack = malloc(ctx.max_depth * ctx.H * sizeof(Var8));
      assert(ctx.state_stack != NULL);
      labeling8(&ctx, vs, 0);
      free(ctx.state_stack);
    } else {
      leafs++;
    }
    free(vs);
  } else {
    Var32 *vs = makehexagon32(ctx.H);
    for (i=3; i<(unsigned long)argc; i++) {
      long val = strtol(argv[i], NULL, 10) - ctx.o;
      if (val < 0 || val >= (long)ctx.H) {
        free(vs);
        printf("0 solution(s), 1 leafs visited\n");
        return 0;
      }
      vs[i-3].lo = vs[i-3].hi = (int)val;
    }
    if (solve32(&ctx, vs)) {
      ctx.state_stack = malloc(ctx.max_depth * ctx.H * sizeof(Var32));
      assert(ctx.state_stack != NULL);
      labeling32(&ctx, vs, 0);
      free(ctx.state_stack);
    } else {
      leafs++;
    }
    free(vs);
  }

  printf("%lu solution(s), %lu leafs visited\n",solutions, leafs);
  return 0;
}