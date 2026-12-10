#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>

typedef struct var Var;

/* constraint variable; if lo==hi, this is the variable's value */
typedef struct var {
  long id; /* variable id; id<0 if the variable is not part of the hexagon */
  long lo; /* lower bound */
  long hi; /* upper bound */
} Var;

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
   lowest  value = dr - (H-1)/2
   highest value = dr + (H-1)/2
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


int sethi(Var *v, long x) {
  assert(v->id >= 0);
  if (x < v->hi) {
    v->hi = x;
    if (v->lo <= v->hi)
      return 1;
    else
      return 0;
  }
  return 2;
}

int setlo(Var *v, long x) {
  assert(v->id >= 0);
  if (x > v->lo) {
    v->lo = x;
    if (v->lo <= v->hi)
      return 1;
    else
      return 0;
  }
  return 2;
}

/* returns 0 if there is no solution, 1 if one of the variables has changed */
int lessthan(Var *v1, Var *v2)
{
  assert(v1->id >= 0);
  assert(v2->id >= 0);
  int f = sethi(v1, v2->hi-1);
  if (f < 2)
    return f;
  return (setlo(v2, v1->lo+1));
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

int sum(Var vs[], const unsigned int *cells, unsigned int nv, long sum,
        unsigned long H)
{
  unsigned int i;
  long hi = sum;
  long lo = sum;
#if 0
  printf("sum(nv=%u, sum=%ld)   ", nv, sum); fflush(stdout);
  for (i=0; i<nv; i++) {
    unsigned int idx = cells[i];
    Var *vp;
    assert(idx < H);
    vp = &vs[idx];
    assert(vp->id >= 0);
    printf("v%ld ",vp->id);
  }
  printf("\n");
#endif
  for (i=0; i<nv; i++) {
    unsigned int idx = cells[i];
    Var *vp;
    assert(idx < H);
    vp = &vs[idx];
    assert(vp->id >= 0);
    hi -= vp->lo;
    lo -= vp->hi;
  }
  /* hi is the upper bound of sum-sum(vs), lo the lower bound */
  for (i=0; i<nv; i++) {
    unsigned int idx = cells[i];
    Var *vp;
    int f;
    assert(idx < H);
    vp = &vs[idx];
    assert(vp->id >= 0);
    f = sethi(vp,hi+vp->lo); /* readd vp->lo to get an upper bound of vp */
    if (f < 2)
      return f;
    f = setlo(vp,lo+vp->hi); /* likewise, readd vp->hi */
    if (f < 2)
      return f;
  }
  return 2;
}
    
/* reduce the ranges of the variables as much as possible (with the
   constraints we use);  returns 1 if all variables still have a
   non-empty range left, 0 if one has an empty range */
int solve(unsigned long n, long d, Var vs[])
{
  unsigned long r = 2*n-1;
  unsigned long H = 3*n*n-3*n+1;
  long M = d*H;
  long o = d*r - (H-1)/2; /* offset in occupation array */
  unsigned long occupation[H]; /* if vs[i] has value x, occupation[x-o]==i, 
                                  if no vs[*] has value x, occupation[x-o]==H*/
  unsigned long i;
  //printf("(re)start\n");
  /* deal with the alldifferent constraint */
  for (i=0; i<H; i++)
    occupation[i] = H;
 restart:
  for (i=0; i<H; i++) {
    Var *v = &vs[i];
    if (v->lo == v->hi && occupation[v->lo-o] != i) {
      if (occupation[v->lo-o] < H)
        return 0; /* another variable has the same value */
      occupation[v->lo-o] = i; /* occupy v->lo */
      goto restart;
    }
  }
  /* now propagate the alldifferent results to the bounds */
  for (i=0; i<H; i++) {
    Var *v = &vs[i];
    if (v->lo < v->hi) {
      if (occupation[v->lo-o] < H) {
        v->lo++;
        goto restart;
      }
      if (occupation[v->hi-o] < H) {
        v->hi--;
        goto restart;
      }
    }
  }
  /* the < constraints; all other corners are smaller than the first
     one (eliminate rotational symmetry) */
  for (i=1; i<sizeof(corners)/sizeof(corners[0]); i++) {
    int f = lessthan(&vs[corners[0]],&vs[corners[i]]);
    if (f==0) return 0;
    if (f==1) goto restart;
  }
  /* eliminate the mirror symmetry between the corners to the right
     and left of the first corner */
  {
    int f = lessthan(&vs[corners[2]],&vs[corners[1]]); 
    if (f==0) return 0;
    if (f==1) goto restart;
  }
  /* sum constraints: each line and diagonal sums up to M */
  for (i=0; i<nlines; i++) {
    Line *l = &lines[i];
    int f = sum(vs, l->cells, l->len, M, H);
    if (f==0) return 0;
    if (f==1) goto restart;
  }
  return 1;
}

void printhexagon(unsigned long n, Var vs[])
{
  unsigned long i,j;
  unsigned long idx=0;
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
      Var *v=&vs[idx++];
      assert(v->lo <= v->hi);
#if 0
      printf("%6ld  ",v->id);
#else
      if (v->lo < v->hi)
        printf("%4ld-%-3ld",v->lo,v->hi);
      else
        printf("%6ld  ",v->lo);
#endif
    }
    printf("\n");
  }
}

/* assign values to vs[index] and all later variables in vs such that
   the constraints hold */
void labeling(unsigned long n, long d, Var vs[], unsigned long index)
{
  long i;
  unsigned long H = 3*n*n-3*n+1;
  Var *vp = vs+index;
  if (index >= H) {
    printhexagon(n,vs);
    solutions++;
    leafs++;
    printf("leafs visited: %lu\n\n",leafs);
    return;
  }
  for (i = vp->lo; i <= vp->hi; i++) {
    Var newvs[H];
    Var* newvp=newvs+index;
    memmove(newvs,vs,H*sizeof(Var));
    newvp->lo = i;
    newvp->hi = i;
#if 0
    for (Var *v = newvs; v<=newvp; v++) {
      assert(v->lo == v->hi);
      printf(" %ld",v->lo); fflush(stdout);
    }
    printf("\n");
#endif
    if (solve(n,d,newvs))
      labeling(n,d,newvs,index+1);
    else
      leafs++;
  }
}

Var *makehexagon(unsigned long n, long d)
{
  unsigned long i;
  unsigned long r = 2*n-1;
  unsigned long H = 3*n*n-3*n+1;
  long lo = d*r - (H-1)/2;
  long hi = d*r + (H-1)/2;
  Var *vs = malloc(H*sizeof(Var));
  assert(vs != NULL);
  for (i=0; i<H; i++) {
    Var *v = &vs[i];
    v->id = i;
    v->lo = lo;
    v->hi = hi;
  }
  return vs;
}

int main(int argc, char *argv[])
{
  unsigned long i;
  unsigned long n;
  long d;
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
  Var *vs = makehexagon(n,d);
  initlines(n);
  for (i=3; i<(unsigned long)argc; i++) {
    vs[i-3].lo = vs[i-3].hi = strtol(argv[i],NULL,10);
  }
  labeling(n,d,vs,0);
  printf("%lu solution(s), %lu leafs visited\n",solutions, leafs);
  //(void)solve(n, d, vs);
  //printhexagon(n, vs);
  return 0;
}
