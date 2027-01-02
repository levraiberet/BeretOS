// Programme d'essai : une fonction au nom connu occupe un coeur. gcc -O1 -static -fno-omit-frame-pointer
#include <time.h>
__attribute__((noinline)) unsigned boucle_connue(unsigned x) { for (int i = 0; i < 100000; i++) x = x * 33 + i; return x; }
int main(void) { volatile unsigned x = 0; time_t fin = time(0) + 6; while (time(0) < fin) x = boucle_connue(x); return x == 1; }
