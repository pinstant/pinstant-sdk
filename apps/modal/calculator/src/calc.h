// calc.h - the calculator's arithmetic (no UI, no kernel): a classic
// four-function calculator with chained operations, percent and sign.
// SPDX-License-Identifier: MIT
#ifndef CALC_H
#define CALC_H

struct calc {
    double acc;              // left operand / last result
    double last_b;           // repeat "=" uses the last operand again
    char   entry[24];        // what is being typed ("" = nothing yet)
    char   op, last_op;      // + - * / or 0
    int    has_acc;
    int    err;              // "Error" until AC or a digit
    char   expr[64];         // the small line above: "12 + 7 ="
};
void calc_reset(struct calc *c);
// '0'..'9' '.' '+' '-' '*' '/' '=' '%' 'n' (negate) 'C' (all clear) 'B' (backspace)
void calc_key(struct calc *c, int k);
// The big number (thousands grouped), e.g. "1,234.5", "0", "Error".
void calc_display(const struct calc *c, char *out, int n);
// v as the display shows it, without grouping ("Error" if not finite).
void calc_fmt(double v, char *out, int n);
#endif
