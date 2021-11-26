#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>

/*
Consider 2 problems we might have with a stream of data we can't store:

    Count-Min: "roughly how many times have we seen X?"
    HyperLogLog: "roughly how many DIFFERENT things have we seen?"

    Both trade exactness for a small, fixed amount of memory, which is
    what you want when the stream is billions of events long.

    Everything leans on a decent 64 bit mixing function, so we start
    with that. This is splitmix64: it takes sequential-looking inputs
    and spreads them over the full range.
*/
uint64_t mix64(uint64_t x){
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}


/*
Count-Min sketch

    A table of counters with `depth` rows and `width` columns. Each row
    has its own hash function. To add an item, bump one counter in every
    row. To ask for a count, look at those same counters and take the
    smallest.

    Collisions only ever ADD to a counter, never subtract, so every
    counter is >= the true count. The minimum is the least inflated one,
    which is why we take it. This means we can overestimate but never
    underestimate.

    For error eps (as a fraction of total items) with probability 1-delta:

        width = ceil(e / eps)
        depth = ceil(ln(1 / delta))
*/
typedef struct {
    uint32_t* table;
    size_t width;
    size_t depth;
    uint64_t total;
} CountMin;

CountMin* cm_new(size_t width, size_t depth){
    if (!width || !depth || width > SIZE_MAX/depth || width*depth > SIZE_MAX/sizeof(uint32_t)){return NULL;}
    CountMin* cm = malloc(sizeof(CountMin));
    if (cm == NULL){return NULL;}

    cm->table = calloc(width * depth, sizeof(uint32_t));
    if (cm->table == NULL){
        free(cm);
        return NULL;
    }

    cm->width = width;
    cm->depth = depth;
    cm->total = 0;
    return cm;
}

CountMin* cm_new_from_error(double eps, double delta){
    if (!(eps > 0 && eps < 1 && delta > 0 && delta < 1)){return NULL;}
    double w = ceil(2.718281828 / eps);
    double d = ceil(log(1.0 / delta));
    if (w >= (double)SIZE_MAX || d >= (double)SIZE_MAX){return NULL;}
    return cm_new((size_t)w, (size_t)d);
}

void cm_free(CountMin* cm){
    free(cm->table);
    free(cm);
}

// offset the key by the row index, such that we get a separate hash for each row
size_t cm_index(CountMin* cm, uint64_t key, size_t row){
    uint64_t h = mix64(key + (uint64_t)(row + 1) * 0x9E3779B97F4A7C15ULL);
    return row * cm->width + (h % cm->width);
}

void cm_add(CountMin* cm, uint64_t key, uint32_t amnt){
    for (size_t r = 0; r < cm->depth; r++){
        uint32_t* ptr = &cm->table[cm_index(cm, key, r)];
        // wraparound would give us an underestimate rather than an overestimate
        *ptr = amnt > UINT32_MAX-*ptr ? UINT32_MAX : *ptr+amnt;
    }
    cm->total = amnt > UINT64_MAX-cm->total ? UINT64_MAX : cm->total+amnt;
}

uint32_t cm_estimate(CountMin* cm, uint64_t key){
    uint32_t best = UINT32_MAX;

    for (size_t r = 0; r < cm->depth; r++){
        uint32_t c = cm->table[cm_index(cm, key, r)];
        if (c < best){best = c;}
    }

    return best;
}


/*
HyperLogLog

    Hash every item to 64 random-looking bits. If we see a hash that
    starts with k zero bits, that's a 1 in 2^k event, so having seen
    one suggests we've looked at around 2^k distinct items.

    One such observation is very noisy. So we split items over m = 2^p
    registers (using the first p bits of the hash as the register index),
    and each register remembers the longest run of leading zeros it has
    seen in the REMAINING bits, plus one. Then we average them.

        hash:    0101 | 0001 0110 ...
                  ^^^^   ^^^
                  index  two leading zeros, so rank = 3

    A plain average is dragged around by outliers, so the estimate uses a
    harmonic mean:

        E = alpha * m^2 / sum(2^-M[j])

    When most registers are still empty the estimate is poor, and we fall
    back to "linear counting", which treats empty registers as empty
    buckets in a hash table.
*/
typedef struct {
    uint8_t* regs;
    int p;
    size_t m;
} HLL;

HLL* hll_new(int p){
    if (p < 4 || p > 16){return NULL;}

    HLL* h = malloc(sizeof(HLL));
    if (h == NULL){return NULL;}

    h->p = p;
    h->m = (size_t)1 << p;
    h->regs = calloc(h->m, sizeof(uint8_t));
    if (h->regs == NULL){
        free(h);
        return NULL;
    }

    return h;
}

void hll_free(HLL* h){
    free(h->regs);
    free(h);
}

void hll_add(HLL* h, uint64_t key){
    uint64_t hash = mix64(key);
    size_t idx = hash >> (64 - h->p);
    uint64_t rest = hash << h->p; // remove the bits used to index our register

    int rank = 1;
    while (rank <= 64 - h->p && !(rest & (1ULL << 63))){
        rest <<= 1;
        rank++;
    }
    // could use clz here, but for the sake of explaining this we'll just count them

    if (rank > h->regs[idx]){h->regs[idx] = rank;}
}

double hll_estimate(HLL* h){
    double m = (double)h->m;
    double alpha = 0.7213 / (1.0 + 1.079 / m); // approximation, fine for m >= 128

    double sum = 0;
    size_t zeros = 0;

    for (size_t i = 0; i < h->m; i++){
        sum += ldexp(1.0, -h->regs[i]); // 2^-M[i]
        if (h->regs[i] == 0){zeros++;}
    }

    double est = alpha * m * m / sum;

    if (est <= 2.5 * m && zeros > 0){
        est = m * log(m / (double)zeros);
    }
    // large range correction omitted, only matters near 2^32 with 32 bit hashes
    // and we're hashing to 64.

    return est;
}


/*
    We need the same dimensions AND hashes on both maps, as each cell
    must represent the same subset of keys. We don't need the keys themselves.
*/
int cm_merge(CountMin* cm, CountMin* o){
    if (cm->width != o->width || cm->depth != o->depth){return 0;}
    for (size_t i=0; i<cm->width*cm->depth; i++){
        uint32_t amnt = o->table[i];
        cm->table[i] = amnt > UINT32_MAX-cm->table[i] ? UINT32_MAX : cm->table[i]+amnt;
    }
    cm->total = o->total > UINT64_MAX-cm->total ? UINT64_MAX : cm->total+o->total;
    return 1;
}

int hll_merge(HLL* h, HLL* o){
    if (h->p != o->p){return 0;}
    for (size_t i=0; i<h->m; i++){
        if (o->regs[i] > h->regs[i]){h->regs[i] = o->regs[i];}
    }
    return 1;
}

uint64_t string_key(const char* str){
    uint64_t h = 14695981039346656037ULL;
    while (*str){
        h ^= (unsigned char)*str++;
        h *= 1099511628211ULL;
    }
    return h; // the sketches will mix this again
}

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
