/* g++ -std=c++17 -o st slim-try.cpp && ./st PAGE.html http://its.site /path > simple.html       a page as AWeb gets it */
#include <stdio.h>
#include "../pico/pico-modem/slim.h"
int main(int n, char **v) { FILE *f = fopen(v[1], "rb"); if (!f || n < 4) return 1; Slim s; s.simple = !getenv("WHOLE"); s.site = v[2]; s.address = s.site + v[3]; char b[1024]; size_t k; std::string o; while ((k = fread(b, 1, sizeof b, f)) > 0) { s.add(b, k, o); fwrite(o.data(), 1, o.size(), stdout); o.clear(); } s.end(o); fwrite(o.data(), 1, o.size(), stdout); return 0; }
