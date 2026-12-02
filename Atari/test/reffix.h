/* forced include for the reference Alan interpreters on the Mac */
#include <stdlib.h>
#include <time.h>
int ife_rand (void);
void ife_srand (unsigned seed);
long ref_time (void *p);
#undef rand
#undef srand
#undef time
#define rand() ife_rand ()
#define srand(s) ife_srand (s)
#define time(p) ref_time (p)
