#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "sketch.h"

static uint64_t rng_state = 12345;

double next_uniform(){
    rng_state += 0x9E3779B97F4A7C15ULL;
    return (mix64(rng_state) >> 11) * (1.0 / 9007199254740992.0);
}

/*
    We can check whether merging actually gives us the same sketch as
    feeding everything into one sketch, since we know which stream each
    key came from. Comparing estimates alone doesn't tell us this.
*/
void compare_streams(int runs){
    double err = 0;
    for (int r=0; r<runs; r++){
        CountMin* a = cm_new(128,4);
        CountMin* b = cm_new(128,4);
        CountMin* all = cm_new(128,4);
        HLL* h1 = hll_new(10);
        HLL* h2 = hll_new(10);
        HLL* h_all = hll_new(10);
        if (!a || !b || !all || !h1 || !h2 || !h_all){exit(1);}
        int n = 1000 + r*250;
        for (int i=0; i<n; i++){
            uint64_t key = (uint64_t)i + (uint64_t)r*50000;
            cm_add(i%2 ? a : b,key,1);
            cm_add(all,key,1);
            hll_add(i%2 ? h1 : h2,key);
            hll_add(h_all,key);
        }
        cm_merge(a,b); hll_merge(h1,h2);
        int same = a->total == all->total;
        for (size_t i=0; i<a->width*a->depth; i++){
            if (a->table[i] != all->table[i]){same = 0;}
        }
        for (size_t i=0; i<h1->m; i++){
            if (h1->regs[i] != h_all->regs[i]){same = 0;}
        }
        double e = fabs(hll_estimate(h1)-n)/n;
        err += e;
        printf("%d: merged %s, distinct error %.2f%%\n",n,same?"same":"different",100*e);
        cm_free(a); cm_free(b); cm_free(all);
        hll_free(h1); hll_free(h2); hll_free(h_all);
    }
    printf("mean relative error: %.2f%%\n",100*err/runs);
}

#define KEYSPACE 20000
#define STREAM_LEN 200000

int main(){
    compare_streams(8);

    // cubing a uniform value piles most of the stream onto small keys,
    // which gives us a few heavy hitters and a long tail
    static uint32_t exact[KEYSPACE];

    CountMin* cm = cm_new_from_error(0.001, 0.01);
    HLL* hll = hll_new(12);
    if (!cm || !hll){
        if (cm){cm_free(cm);}
        if (hll){hll_free(hll);}
        return 1;
    }

    for (int i = 0; i < STREAM_LEN; i++){
        uint64_t key = (uint64_t)(pow(next_uniform(), 3) * KEYSPACE);
        exact[key]++;
        cm_add(cm, key, 1);
        hll_add(hll, key);
    }

    printf("count-min: width=%zu depth=%zu (%zu bytes)\n", cm->width, cm->depth, cm->width * cm->depth * sizeof(uint32_t));
    printf("\nkey  exact  estimate\n");
    for (int k = 0; k < 5; k++){
        printf("%3d  %5u  %5u\n", k, exact[k], cm_estimate(cm, k));
    }

    // the one-sided error means this should always come out 0
    int under = 0;
    for (int k = 0; k < KEYSPACE; k++){
        if (cm_estimate(cm, k) < exact[k]){under++;}
    }
    printf("underestimates: %d\n", under);

    int distinct = 0;
    for (int k = 0; k < KEYSPACE; k++){
        if (exact[k] > 0){distinct++;}
    }
    double est = hll_estimate(hll);
    printf("\ndistinct: exact=%d hll=%.0f (%.2f%% off, %zu bytes)\n",
           distinct, est, 100.0 * fabs(est - distinct) / distinct, hll->m);

    CountMin* cm2 = cm_new(cm->width, cm->depth);
    HLL* h2 = hll_new(hll->p);
    if (cm2 && h2){
        uint64_t key = string_key("hello");
        cm_add(cm2,key,3);
        hll_add(h2,key);
        cm_merge(cm,cm2);
        hll_merge(hll,h2);
        printf("hello: %u, combined distinct: %.0f\n", cm_estimate(cm,key),hll_estimate(hll));
    }
    if (cm2){cm_free(cm2);}
    if (h2){hll_free(h2);}
    cm_free(cm);
    hll_free(hll);
    return 0;
}
