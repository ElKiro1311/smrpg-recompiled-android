// Test of flow_text (runtime/nvn/maxwell/translate.c): random flow graphs as if / else and loops. Writes a C program
// with every graph twice, the generated code and a plain walk of the graph; it runs both with the same random
// conditions and compares the blocks they go through. tools/test_flow.sh [graphs] [seed]
#include "../runtime/nvn/maxwell/translate.c"
static uint32_t rs = 1;
static uint32_t rnd(uint32_t n) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs % n; }
int main(int argc, char **argv) {
    int count = argc > 1 ? atoi(argv[1]) : 2000, done = 0, irreducible = 0, with_br = 0;
    rs = argc > 2 ? (uint32_t)atoi(argv[2]) * 2654435761u + 1 : 1;
    printf("#include <stdio.h>\n#include <stdbool.h>\ntypedef unsigned uint;\nstatic uint h, steps, seed; static bool over;\n"
           "static void T(uint b) { if (steps < 400) h = (h ^ b) * 16777619u; steps++; }\n"
           "static bool C(void) { uint x = (seed + steps) * 2654435761u; x ^= x >> 15; x *= 2246822519u; return (x >> 13) & 1; }\n");
    for (int g = 0; g < count; g++) {
        int n = 2 + (int)rnd(g % 4 ? 9 : 24), back = (int)rnd(3);
        FlowBlk b[32] = {0};
        char text[32][24];
        for (int i = 0; i < n; i++) {
            sprintf(text[i], "    T(%du);\n", i + 1);
            b[i].text = text[i];
            b[i].len = strlen(text[i]);
            if (rnd(3)) strcpy(b[i].cond, "C()");
            b[i].f = i + 1;
            int t = rnd(10) == 0 ? n : i + 1 + (int)rnd((uint32_t)(n - i < 5 ? n - i : 5));
            if (back && rnd(5) < (uint32_t)back) t = (int)rnd((uint32_t)i + 1);
            b[i].t = t;
        }
        Str s = {0};
        if (!flow_text(b, n, &s)) { irreducible++; free(s.buf); continue; }
        if (strstr(s.buf, "uint br")) with_br++;
        printf("static void a%d(void) {\n%s}\nstatic void b%d(void) {\n  static const int t[] = {", done, s.buf, done);
        for (int i = 0; i < n; i++) printf("%d,", b[i].t);
        printf("}, f[] = {");
        for (int i = 0; i < n; i++) printf("%d,", b[i].cond[0] ? b[i].f : -1);
        printf("};\n  for (int x = 0, k = 0; x != %d && k < 100000; k++) { T(x + 1); x = f[x] < 0 || C() ? t[x] : f[x]; }\n}\n", n);
        free(s.buf);
        done++;
    }
    printf("static void (*const A[])(void) = {");
    for (int i = 0; i < done; i++) printf("a%d,", i);
    printf("}, (*const B[])(void) = {");
    for (int i = 0; i < done; i++) printf("b%d,", i);
    printf("};\nint main(void) {\n  int bad = 0, runs = 0;\n  for (int i = 0; i < %d; i++)\n    for (uint s = 0; s < 64; s++) {\n"
           "      seed = s * 7919u + (uint)i; h = 1; steps = 0; A[i](); uint h1 = h, s1 = steps;\n"
           "      h = 1; steps = 0; B[i](); runs++;\n"
           "      if (h != h1 || (steps != s1 && steps < 400)) { if (bad++ < 5) printf(\"graph %%d seed %%u: %%u and %%u steps\\n\", i, s, s1, steps); }\n    }\n"
           "  printf(\"%d graphs (%d with jumps across constructs; %d more irreducible), %%d runs, %%d DIFFERENCES\\n\", runs, bad);\n  return bad != 0;\n}\n",
           done, done, with_br, irreducible);
    return 0;
}
