// calc.c - the calculator's arithmetic. SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "calc.h"

#define MAX_DIGITS 15
// (the SDK libm has no isfinite yet)
static int finite_(double v) { return v == v && v - v == 0; }

void calc_reset(struct calc *c) { memset(c, 0, sizeof *c); }

void calc_fmt(double v, char *out, int n)
{
    if (!finite_(v)) { snprintf(out, n, "Error"); return; }
    if (v == 0) { snprintf(out, n, "0"); return; }          // also -0
    double a = fabs(v);
    if (a >= 1e15 || a < 1e-9) {                            // d.dddddddddE+xx
        int e = (int)floor(log10(a));
        double m = v / pow(10, e);
        if (fabs(m) >= 9.9999999995) { m /= 10; e++; }
        char ms[32];
        snprintf(ms, sizeof ms, "%.9f", m);
        int l = (int)strlen(ms);
        while (l > 0 && ms[l - 1] == '0') ms[--l] = 0;
        if (l > 0 && ms[l - 1] == '.') ms[--l] = 0;
        snprintf(out, n, "%sE%c%d", ms, e < 0 ? '-' : '+', e < 0 ? -e : e);
        return;
    }
    int intd = a >= 1 ? (int)floor(log10(a)) + 1 : 1;
    int dec = 12 - intd;
    if (dec < 0) dec = 0;
    if (dec > 10) dec = 10;
    snprintf(out, n, "%.*f", dec, v);
    if (strchr(out, '.')) {
        int l = (int)strlen(out);
        while (l > 0 && out[l - 1] == '0') out[--l] = 0;
        if (l > 0 && out[l - 1] == '.') out[--l] = 0;
    }
    if (!strcmp(out, "-0")) snprintf(out, n, "0");
}

static double entry_val(const struct calc *c)
{
    double v = 0, frac = 0, scale = 1;
    int neg = 0, dot = 0;
    for (const char *p = c->entry; *p; p++) {
        if (*p == '-') neg = 1;
        else if (*p == '.') dot = 1;
        else if (!dot) v = v * 10 + (*p - '0');
        else { scale /= 10; frac += (*p - '0') * scale; }
    }
    v += frac;
    return neg ? -v : v;
}

static int digits(const char *s) { int n = 0; for (; *s; s++) n += *s >= '0' && *s <= '9'; return n; }

static double apply(char op, double a, double b)
{
    switch (op) {
    case '+': return a + b;
    case '-': return a - b;
    case '*': return a * b;
    case '/': return b == 0 ? NAN : a / b;
    default: return b;
    }
}

static const char *op_str(char op) { return op == '*' ? "x" : op == '/' ? "/" : op == '+' ? "+" : "-"; }

static void set_entry_from(struct calc *c, double v)
{
    calc_fmt(v, c->entry, sizeof c->entry);
    if (strchr(c->entry, 'E') || !strcmp(c->entry, "Error")) c->entry[0] = 0;   // can't keep typing into those
}

void calc_key(struct calc *c, int k)
{
    if (k == 'C') { calc_reset(c); return; }
    if (c->err) {
        if ((k >= '0' && k <= '9') || k == '.') calc_reset(c);
        else return;
    }
    char a[32], b[32];
    if ((k >= '0' && k <= '9') || k == '.') {
        if (!c->op && c->has_acc && !c->entry[0] && c->expr[0]) {   // after "=": a new calculation
            c->has_acc = 0;
            c->expr[0] = 0;
        }
        if (digits(c->entry) >= MAX_DIGITS) return;
        size_t l = strlen(c->entry);
        if (k == '.') {
            if (strchr(c->entry, '.')) return;
            if (!l || !strcmp(c->entry, "-")) { snprintf(c->entry + l, sizeof c->entry - l, "0."); return; }
        } else if (!strcmp(c->entry, "0")) l = 0;                   // no leading zeros
        else if (!strcmp(c->entry, "-0")) l = 1;
        if (l + 1 < sizeof c->entry) { c->entry[l] = (char)k; c->entry[l + 1] = 0; }
        return;
    }
    switch (k) {
    case 'B': {
        size_t l = strlen(c->entry);
        if (l) c->entry[--l] = 0;
        if (!strcmp(c->entry, "-")) c->entry[0] = 0;
        return;
    }
    case 'n':
        if (c->entry[0]) {
            if (c->entry[0] == '-') memmove(c->entry, c->entry + 1, strlen(c->entry));
            else if (strlen(c->entry) + 1 < sizeof c->entry) { memmove(c->entry + 1, c->entry, strlen(c->entry) + 1); c->entry[0] = '-'; }
        } else if (c->has_acc) {
            c->acc = -c->acc;
            if (!c->op) c->expr[0] = 0;
        }
        return;
    case '%':
        if (!c->entry[0]) return;
        {
            double v = entry_val(c) / 100.0;
            if (c->op == '+' || c->op == '-') v *= c->acc;            // 200 + 10 % = 220
            set_entry_from(c, v);
        }
        return;
    case '+': case '-': case '*': case '/':
        if (c->entry[0]) {
            double v = entry_val(c);
            c->acc = c->op && c->has_acc ? apply(c->op, c->acc, v) : v;
            c->has_acc = 1;
            c->entry[0] = 0;
            if (!finite_(c->acc)) { c->err = 1; c->expr[0] = 0; return; }
        } else if (!c->has_acc) {
            c->has_acc = 1;                                         // "+" first: 0 +
            c->acc = 0;
        }
        c->op = (char)k;
        calc_fmt(c->acc, a, sizeof a);
        snprintf(c->expr, sizeof c->expr, "%s %s", a, op_str(c->op));
        return;
    case '=': {
        double bv;
        char op;
        if (c->op) {
            op = c->op;
            bv = c->entry[0] ? entry_val(c) : c->acc;              // "5 + =" -> 10
        } else if (c->last_op) {
            op = c->last_op;                                        // repeat: "= =" adds again
            bv = c->last_b;
            if (c->entry[0]) { c->acc = entry_val(c); c->has_acc = 1; }
        } else {
            if (c->entry[0]) { c->acc = entry_val(c); c->has_acc = 1; c->entry[0] = 0; }
            return;
        }
        calc_fmt(c->acc, a, sizeof a);
        calc_fmt(bv, b, sizeof b);
        double r = apply(op, c->acc, bv);
        snprintf(c->expr, sizeof c->expr, "%s %s %s =", a, op_str(op), b);
        c->acc = r;
        c->has_acc = 1;
        c->last_op = op;
        c->last_b = bv;
        c->op = 0;
        c->entry[0] = 0;
        if (!finite_(r)) c->err = 1;
        return;
    }
    default:
        return;
    }
}

void calc_display(const struct calc *c, char *out, int n)
{
    char raw[32];
    if (c->err) { snprintf(out, n, "Error"); return; }
    if (c->entry[0]) snprintf(raw, sizeof raw, "%s", c->entry);
    else if (c->has_acc) calc_fmt(c->acc, raw, sizeof raw);
    else snprintf(raw, sizeof raw, "0");
    if (strchr(raw, 'E')) { snprintf(out, n, "%s", raw); return; }
    // group the integer part: 1234567.5 -> 1,234,567.5
    const char *p = raw;
    int o = 0;
    if (*p == '-') { if (o < n - 1) out[o++] = '-'; p++; }
    int intlen = 0;
    while (p[intlen] >= '0' && p[intlen] <= '9') intlen++;
    for (int i = 0; i < intlen && o < n - 1; i++) {
        out[o++] = p[i];
        int left = intlen - i - 1;
        if (left > 0 && left % 3 == 0 && o < n - 1) out[o++] = ',';
    }
    for (const char *q = p + intlen; *q && o < n - 1; q++) out[o++] = *q;
    out[o] = 0;
}
