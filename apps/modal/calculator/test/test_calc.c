// test_calc.c - host test of calc.c:  clang -I../src ../src/calc.c test_calc.c && ./a.out
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>
#include "calc.h"

static int fails;
static void run(const char *keys, const char *want_disp, const char *want_expr)
{
    struct calc c;
    char d[48];
    calc_reset(&c);
    for (const char *k = keys; *k; k++) calc_key(&c, *k);
    calc_display(&c, d, sizeof d);
    if (strcmp(d, want_disp) || (want_expr && strcmp(c.expr, want_expr))) {
        printf("FAIL %-22s -> \"%s\" / \"%s\"  (want \"%s\" / \"%s\")\n", keys, d, c.expr, want_disp, want_expr ? want_expr : "*");
        fails++;
    }
}

int main(void)
{
    run("", "0", "");
    run("12+7=", "19", "12 + 7 =");
    run("12+7", "7", "12 +");
    run("2+3*4=", "20", "5 x 4 =");             // chained, left to right like a pocket calculator
    run("10/4=", "2.5", 0);
    run("1/0=", "Error", 0);
    run("1/0=5", "5", 0);                       // a digit clears the error
    run(".1+.2=", "0.3", 0);
    run("0.1*3=", "0.3", 0);
    run("1234567*1000=", "1,234,567,000", 0);
    run("99999999*99999999=", "9.9999998E+15", 0);
    run("5+=", "10", "5 + 5 =");
    run("2+3==", "8", "5 + 3 =");               // repeat the last operation
    run("200+10%=", "220", 0);
    run("50%", "0.5", 0);
    run("7n", "-7", 0);
    run("7nn", "7", 0);
    run("3-5=", "-2", 0);
    run("12B", "1", 0);
    run("12BB", "0", 0);
    run("000", "0", 0);
    run("1..5", "1.5", 0);
    run("12+7=C", "0", "");
    run("12+7=3", "3", "");                     // a new number after "=" starts over
    run("12+7=+1=", "20", "19 + 1 =");          // ...an operator continues from the result
    run("2*-", "2", "2 -");                     // the last operator wins
    run("1234567890123456", "123,456,789,012,345", 0);   // 15 digits max
    run("1/3=", "0.3333333333", 0);
    run("2/3=", "0.6666666667", 0);
    run("0.000000001/10=", "1E-10", 0);
    printf(fails ? "calc: %d FAILED\n" : "calc: all passed\n", fails);
    return fails != 0;
}
