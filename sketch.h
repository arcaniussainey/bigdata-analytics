#ifndef SKETCH_H
#define SKETCH_H
#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint32_t* table;
    size_t width;
    size_t depth;
    uint64_t total;
} CountMin;

typedef struct {
    uint8_t* regs;
    int p;
    size_t m;
} HLL;

CountMin* cm_new(size_t width,size_t depth);
CountMin* cm_new_from_error(double eps,double delta);
void cm_free(CountMin* cm);
void cm_add(CountMin* cm,uint64_t key,uint32_t amnt);
uint32_t cm_estimate(CountMin* cm,uint64_t key);
int cm_merge(CountMin* cm,CountMin* o);
HLL* hll_new(int p);
void hll_free(HLL* h);
void hll_add(HLL* h,uint64_t key);
double hll_estimate(HLL* h);
int hll_merge(HLL* h,HLL* o);
uint64_t mix64(uint64_t x);
uint64_t string_key(const char* str);
#endif
