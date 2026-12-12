#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>

/* constraint variable; if lo==hi, this is the variable's value;
   if lo>hi, the slot is not part of the hexagon (padding).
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

/* representation of a hexagon of order n: (2n-1)^2 square array
   for a hexagon of order 2:
     A B
    C D E
     F G
   the representation is:
    A B .
    C D E
    . F G
   The . slots have lo>hi.

   The variable array is organized as a single-dimension array with accesses
   vs[y*r+x]
   This allows to access the diagonal with stride 2*order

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


/* unless otherwise noted, the following functions return

   0 if there is no solution (i.e., the action eliminates all values
   from a variable),

   1 if there was a change 

   2 if there was no change 
*/

/* =========================================================================
   Fast path for H <= 127 (orders n <= 7): Var8 (sizeof == 2 B)
   ========================================================================= */

static int sethi8(Var8 *v, int x)
{
  assert(v->lo <= v->hi);
  if (x < v->hi) {
    if (x < v->lo)
      return 0;
    v->hi = (signed char)x;
    return 1;
  }
  return 2;
}

static int setlo8(Var8 *v, int x)
{
  assert(v->lo <= v->hi);
  if (x > v->lo) {
    if (x > v->hi)
      return 0;
    v->lo = (signed char)x;
    return 1;
  }
  return 2;
}

/* returns 0 if there is no solution, 1 if one of the variables has changed */
static int lessthan8(Var8 *v1, Var8 *v2)
{
  int f;
  assert(v1->lo <= v1->hi);
  assert(v2->lo <= v2->hi);
  f = sethi8(v1, (int)v2->hi - 1);
  if (f < 2)
    return f;
  return setlo8(v2, (int)v1->lo + 1);
}

static int sum8(Var8 vs[], unsigned long nv, unsigned long stride, int target,
                Var8 *vsstart, Var8 *vsend)
{
  unsigned long i;
  int hi = target;
  int lo = target;
  Var8 *vp;
  for (i=0, vp=vs; i<nv; i++, vp+=stride) {
    assert(vp>=vsstart);
    assert(vp<vsend);
    assert(vp->lo <= vp->hi);
    hi -= vp->lo;
    lo -= vp->hi;
  }
  /* hi is the upper bound of target-sum(vs), lo the lower bound */
  for (i=0, vp=vs; i<nv; i++, vp+=stride) {
    int f;
    assert(vp>=vsstart);
    assert(vp<vsend);
    assert(vp->lo <= vp->hi);
    f = sethi8(vp, hi + vp->lo); /* readd vp->lo to get an upper bound of vp */
    if (f < 2)
      return f;
    f = setlo8(vp, lo + vp->hi); /* likewise, readd vp->hi */
    if (f < 2)
      return f;
  }
  return 2;
}

/* reduce the ranges of the variables as much as possible (with the
   constraints we use);  returns 1 if all variables still have a
   non-empty range left, 0 if one has an empty range */
int solve8(unsigned long n, long d, Var8 vs[])
{
  unsigned long r = 2*n-1;
  unsigned long H = 3*n*n-3*n+1;
  long M = d*H;
  long o = d*r - (H-1)/2;
  unsigned long occupation[H]; /* if vs[i] has value x, occupation[x]==i,
                                    if no vs[*] has value x, occupation[x]==r*r */
  unsigned long corners[6];
  unsigned long rr = r*r;
  unsigned long i;

  corners[0] = 0;
  corners[1] = n-1;
  corners[2] = (n-1)*r+0;
  corners[3] = (n-1)*r+r-1;
  corners[4] = (r-1)*r+n-1;
  corners[5] = (r-1)*r+r-1;

  /* deal with the alldifferent constraint */
  for (i=0; i<H; i++)
    occupation[i] = rr;
 restart:
  for (i=0; i<rr; i++) {
    Var8 *v = &vs[i];
    if (v->lo == v->hi && occupation[v->lo] != i) {
      if (occupation[v->lo] < rr)
        return 0; /* another variable has the same value */
      occupation[v->lo] = i; /* occupy v->lo */
      goto restart;
    }
  }
  /* now propagate the alldifferent results to the bounds */
  for (i=0; i<rr; i++) {
    Var8 *v = &vs[i];
    if (v->lo < v->hi) {
      if (occupation[v->lo] < rr) {
        v->lo++;
        goto restart;
      }
      if (occupation[v->hi] < rr) {
        v->hi--;
        goto restart;
      }
    }
  }
  /* the < constraints; all other corners are smaller than the first
     one (eliminate rotational symmetry) */
  for (i=1; i<6; i++) {
    int f = lessthan8(&vs[corners[0]], &vs[corners[i]]);
    if (f==0) return 0;
    if (f==1) goto restart;
  }
  /* eliminate the mirror symmetry between the corners to the right
     and left of the first corner */
  {
    int f = lessthan8(&vs[corners[2]], &vs[corners[1]]);
    if (f==0) return 0;
    if (f==1) goto restart;
  }
  /* sum constraints: each line and diagonal sums up to M - len*o */
  for (i=0; i<r; i++) {
    unsigned long len = (unsigned long)min(i+n, r+n-i-1);
    int target = (int)(M - (long)len * o);
    int f;
    /* line */
    f = sum8(vs+r*i+max(0,i+1-n), len, 1, target, vs, vs+rr);
    if (f==0) return 0;
    if (f==1) goto restart;
    /* column (diagonal down-left in the hexagon) */
    f = sum8(vs+i+max(0,i+1-n)*r, len, r, target, vs, vs+rr);
    if (f==0) return 0;
    if (f==1) goto restart;
    /* diagonal (down-right) */
    f = sum8(vs-n+1+i+max(0,n-i-1)*(r+1), len, r+1, target, vs, vs+rr);
    if (f==0) return 0;
    if (f==1) goto restart;
  }
  return 1;
}

void printhexagon8(unsigned long n, long o, Var8 vs[])
{
  unsigned long i,j;
  unsigned r=2*n-1;
  for (i=0; i<r; i++) {
    unsigned long l=0;
    unsigned long h=r;
    if (i+1>n)
      l = i+1-n;
    if (i+1<n)
      h = n+i;
    for (j=h-l; j<r; j++)
      printf("    ");
    for (j=l; j<h; j++) {
      Var8 *v;
      assert(i<r);
      assert(j<r);
      v = &vs[i*r+j];
      assert(v->lo <= v->hi);
      if (v->lo < v->hi)
        printf("%4ld-%-3ld", (long)v->lo + o, (long)v->hi + o);
      else
        printf("%6ld  ", (long)v->lo + o);
    }
    printf("\n");
  }
}

/* Specialized labeling8 with compile-time constant state size so memcpy
   inlines into fixed SIMD moves with zero libc call overhead. */
#define DEFINE_LABELING8_FIXED(NAME, NSLOTS)                              \
static void NAME(unsigned long n, long d, long o, Var8 vs[],              \
                 unsigned long index)                                     \
{                                                                         \
  int i;                                                                  \
  unsigned long r = 2*n-1;                                                \
  Var8 *vp = vs+index;                                                    \
  if (index >= r*r) {                                                     \
    printhexagon8(n, o, vs);                                              \
    solutions++;                                                          \
    leafs++;                                                              \
    printf("leafs visited: %lu\n\n", leafs);                              \
    return;                                                               \
  }                                                                       \
  if (vp->lo > vp->hi)                                                    \
    return NAME(n, d, o, vs, index+1);                                    \
  for (i = vp->lo; i <= vp->hi; i++) {                                    \
    Var8 newvs[NSLOTS];                                                   \
    Var8 *newvp = newvs+index;                                            \
    memcpy(newvs, vs, (NSLOTS)*sizeof(Var8));                             \
    newvp->lo = (signed char)i;                                           \
    newvp->hi = (signed char)i;                                           \
    if (solve8(n, d, newvs))                                              \
      NAME(n, d, o, newvs, index+1);                                      \
    else                                                                  \
      leafs++;                                                            \
  }                                                                       \
}

/* 32 slots = 64 B (orders n <= 3, r*r <= 25);
   64 slots = 128 B (order n == 4, r*r == 49). */
DEFINE_LABELING8_FIXED(labeling8_64, 32)
DEFINE_LABELING8_FIXED(labeling8_128, 64)

static void labeling8_var(unsigned long n, long d, long o, Var8 vs[],
                          unsigned long index)
{
  int i;
  unsigned long r = 2*n-1;
  Var8 *vp = vs+index;
  if (index >= r*r) {
    printhexagon8(n, o, vs);
    solutions++;
    leafs++;
    printf("leafs visited: %lu\n\n", leafs);
    return;
  }
  if (vp->lo > vp->hi)
    return labeling8_var(n, d, o, vs, index+1);
  for (i = vp->lo; i <= vp->hi; i++) {
    Var8 newvs[r*r];
    Var8 *newvp = newvs+index;
    memcpy(newvs, vs, r*r*sizeof(Var8));
    newvp->lo = (signed char)i;
    newvp->hi = (signed char)i;
    if (solve8(n, d, newvs))
      labeling8_var(n, d, o, newvs, index+1);
    else
      leafs++;
  }
}

static Var8 *makehexagon8(unsigned long n, unsigned long alloc_slots)
{
  unsigned long i,j;
  unsigned long r = 2*n-1;
  unsigned long H = 3*n*n-3*n+1;
  Var8 *vs = calloc(alloc_slots, sizeof(Var8));
  assert(vs != NULL);
  for (i=0; i<alloc_slots; i++) {
    Var8 *v = &vs[i];
    v->lo = 1;
    v->hi = 0;
  }
  for (i=0; i<r; i++) {
    unsigned long l=0;
    unsigned long h=r;
    if (i+1>n)
      l = i+1-n;
    if (i+1<n)
      h = n+i;
    for (j=l; j<h; j++) {
      Var8 *v;
      assert(i<r);
      assert(j<r);
      v = &vs[i*r+j];
      assert(v->lo>v->hi);
      v->lo = 0;
      v->hi = (signed char)(H - 1);
    }
  }
  return vs;
}

/* =========================================================================
   General path for H > 127 (orders n >= 8): Var32 (sizeof == 8 B)
   ========================================================================= */

static int sethi32(Var32 *v, long x)
{
  assert(v->lo <= v->hi);
  if (x < v->hi) {
    if (x < v->lo)
      return 0;
    v->hi = (int)x;
    return 1;
  }
  return 2;
}

static int setlo32(Var32 *v, long x)
{
  assert(v->lo <= v->hi);
  if (x > v->lo) {
    if (x > v->hi)
      return 0;
    v->lo = (int)x;
    return 1;
  }
  return 2;
}

static int lessthan32(Var32 *v1, Var32 *v2)
{
  int f;
  assert(v1->lo <= v1->hi);
  assert(v2->lo <= v2->hi);
  f = sethi32(v1, (long)v2->hi - 1);
  if (f < 2)
    return f;
  return setlo32(v2, (long)v1->lo + 1);
}

static int sum32(Var32 vs[], unsigned long nv, unsigned long stride, long target,
                 Var32 *vsstart, Var32 *vsend)
{
  unsigned long i;
  long hi = target;
  long lo = target;
  Var32 *vp;
  for (i=0, vp=vs; i<nv; i++, vp+=stride) {
    assert(vp>=vsstart);
    assert(vp<vsend);
    assert(vp->lo <= vp->hi);
    hi -= vp->lo;
    lo -= vp->hi;
  }
  /* hi is the upper bound of target-sum(vs), lo the lower bound */
  for (i=0, vp=vs; i<nv; i++, vp+=stride) {
    int f;
    assert(vp>=vsstart);
    assert(vp<vsend);
    assert(vp->lo <= vp->hi);
    f = sethi32(vp, hi + vp->lo); /* readd vp->lo to get an upper bound of vp */
    if (f < 2)
      return f;
    f = setlo32(vp, lo + vp->hi); /* likewise, readd vp->hi */
    if (f < 2)
      return f;
  }
  return 2;
}

int solve32(unsigned long n, long d, Var32 vs[])
{
  unsigned long r = 2*n-1;
  unsigned long H = 3*n*n-3*n+1;
  long M = d*H;
  long o = d*r - (H-1)/2;
  unsigned long occupation[H]; /* if vs[i] has value x, occupation[x]==i,
                                  if no vs[*] has value x, occupation[x]==r*r */
  unsigned long corners[6];
  unsigned long rr = r*r;
  unsigned long i;

  corners[0] = 0;
  corners[1] = n-1;
  corners[2] = (n-1)*r+0;
  corners[3] = (n-1)*r+r-1;
  corners[4] = (r-1)*r+n-1;
  corners[5] = (r-1)*r+r-1;

  /* deal with the alldifferent constraint */
  for (i=0; i<H; i++)
    occupation[i] = rr;
 restart:
  for (i=0; i<rr; i++) {
    Var32 *v = &vs[i];
    if (v->lo == v->hi && occupation[v->lo] != i) {
      if (occupation[v->lo] < rr)
        return 0; /* another variable has the same value */
      occupation[v->lo] = i; /* occupy v->lo */
      goto restart;
    }
  }
  /* now propagate the alldifferent results to the bounds */
  for (i=0; i<rr; i++) {
    Var32 *v = &vs[i];
    if (v->lo < v->hi) {
      if (occupation[v->lo] < rr) {
        v->lo++;
        goto restart;
      }
      if (occupation[v->hi] < rr) {
        v->hi--;
        goto restart;
      }
    }
  }
  /* the < constraints; all other corners are smaller than the first
     one (eliminate rotational symmetry) */
  for (i=1; i<6; i++) {
    int f = lessthan32(&vs[corners[0]], &vs[corners[i]]);
    if (f==0) return 0;
    if (f==1) goto restart;
  }
  /* eliminate the mirror symmetry between the corners to the right
     and left of the first corner */
  {
    int f = lessthan32(&vs[corners[2]], &vs[corners[1]]);
    if (f==0) return 0;
    if (f==1) goto restart;
  }
  /* sum constraints: each line and diagonal sums up to M - len*o */
  for (i=0; i<r; i++) {
    unsigned long len = (unsigned long)min(i+n, r+n-i-1);
    long target = M - (long)len * o;
    int f;
    /* line */
    f = sum32(vs+r*i+max(0,i+1-n), len, 1, target, vs, vs+rr);
    if (f==0) return 0;
    if (f==1) goto restart;
    /* column (diagonal down-left in the hexagon) */
    f = sum32(vs+i+max(0,i+1-n)*r, len, r, target, vs, vs+rr);
    if (f==0) return 0;
    if (f==1) goto restart;
    /* diagonal (down-right) */
    f = sum32(vs-n+1+i+max(0,n-i-1)*(r+1), len, r+1, target, vs, vs+rr);
    if (f==0) return 0;
    if (f==1) goto restart;
  }
  return 1;
}

void printhexagon32(unsigned long n, long o, Var32 vs[])
{
  unsigned long i,j;
  unsigned r=2*n-1;
  for (i=0; i<r; i++) {
    unsigned long l=0;
    unsigned long h=r;
    if (i+1>n)
      l = i+1-n;
    if (i+1<n)
      h = n+i;
    for (j=h-l; j<r; j++)
      printf("    ");
    for (j=l; j<h; j++) {
      Var32 *v;
      assert(i<r);
      assert(j<r);
      v = &vs[i*r+j];
      assert(v->lo <= v->hi);
      if (v->lo < v->hi)
        printf("%4ld-%-3ld", (long)v->lo + o, (long)v->hi + o);
      else
        printf("%6ld  ", (long)v->lo + o);
    }
    printf("\n");
  }
}

static void labeling32(unsigned long n, long d, long o, Var32 vs[],
                       unsigned long index)
{
  int i;
  unsigned long r = 2*n-1;
  Var32 *vp = vs+index;
  if (index >= r*r) {
    printhexagon32(n, o, vs);
    solutions++;
    leafs++;
    printf("leafs visited: %lu\n\n", leafs);
    return;
  }
  if (vp->lo > vp->hi)
    return labeling32(n, d, o, vs, index+1);
  for (i = vp->lo; i <= vp->hi; i++) {
    Var32 newvs[r*r];
    Var32 *newvp = newvs+index;
    memcpy(newvs, vs, r*r*sizeof(Var32));
    newvp->lo = i;
    newvp->hi = i;
    if (solve32(n, d, newvs))
      labeling32(n, d, o, newvs, index+1);
    else
      leafs++;
  }
}

static Var32 *makehexagon32(unsigned long n)
{
  unsigned long i,j;
  unsigned long r = 2*n-1;
  unsigned long H = 3*n*n-3*n+1;
  Var32 *vs = calloc(r*r, sizeof(Var32));
  assert(vs != NULL);
  for (i=0; i<r*r; i++) {
    Var32 *v = &vs[i];
    v->lo = 1;
    v->hi = 0;
  }
  for (i=0; i<r; i++) {
    unsigned long l=0;
    unsigned long h=r;
    if (i+1>n)
      l = i+1-n;
    if (i+1<n)
      h = n+i;
    for (j=l; j<h; j++) {
      Var32 *v;
      assert(i<r);
      assert(j<r);
      v = &vs[i*r+j];
      assert(v->lo>v->hi);
      v->lo = 0;
      v->hi = (int)(H - 1);
    }
  }
  return vs;
}

int main(int argc, char *argv[])
{
  unsigned long i;
  unsigned long j=0;
  unsigned long n;
  unsigned long r;
  unsigned long H;
  long d;
  long o;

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
  r = 2*n-1;
  H = 3*n*n-3*n+1;
  o = d*r - (long)((H-1)/2);

  if (H <= 127) {
    unsigned long rr = r*r;
    unsigned long alloc_slots = (rr <= 32) ? 32 : ((rr <= 64) ? 64 : rr);
    Var8 *vs = makehexagon8(n, alloc_slots);
    for (i=3; i<(unsigned long)argc; i++) {
      long val = strtol(argv[i], NULL, 10) - o;
      if (val < 0 || val >= (long)H) {
        printf("0 solution(s), 1 leafs visited\n");
        return 0;
      }
      while (vs[j].lo > vs[j].hi)
        j++;
      vs[j].lo = vs[j].hi = (signed char)val;
      j++;
    }
    if (rr <= 32)
      labeling8_64(n, d, o, vs, 0);
    else if (rr <= 64)
      labeling8_128(n, d, o, vs, 0);
    else
      labeling8_var(n, d, o, vs, 0);
  } else {
    Var32 *vs = makehexagon32(n);
    for (i=3; i<(unsigned long)argc; i++) {
      long val = strtol(argv[i], NULL, 10) - o;
      if (val < 0 || val >= (long)H) {
        printf("0 solution(s), 1 leafs visited\n");
        return 0;
      }
      while (vs[j].lo > vs[j].hi)
        j++;
      vs[j].lo = vs[j].hi = (int)val;
      j++;
    }
    labeling32(n, d, o, vs, 0);
  }
  printf("%lu solution(s), %lu leafs visited\n",solutions, leafs);
  return 0;
}
