# Stream Sketches

Imagine we have a stream of data that we can't reasonably store, but still want to get some info about it. There are two questions I'm interested in for now: (1) how many of a given element have we seen, and (2) how many distinct elements have we seen? These are the problems we'll use Count-Min and HyperLogLog for.

## Using The Project

```
gcc -o sketch sketch.c main.c -lm
./sketch
```

It pushes 200,000 skewed events through both sketches and compares against exact counts, which we can afford to keep here because the key space is small.

## Making The Project

Consider how we'd do the first of these normally. We could make a map of the elements and their respective counts, but now we need an entry for every distinct element we see. Do we really need the actual count, or just a good approximation of it?

We can instead allocate a 2D array of ints, such that each row is indexed by a different hash of the element. If 2 elements hash to the same cell then we have the sum of their counts in that cell (and possibly others). Notably, no cell we increment for X can have a value less than the count of X. As such we want to return the smallest of these values. We still have error, but we know which direction the error is in.

For distinct counting the trick is less obvious. A hash with a long run of leading zeros is rare, so the longest run we've seen hints at how many hashes we've looked at. It's very noisy by itself, so we split the stream across many registers and combine them with a harmonic mean.

Both need a good hash function, since their guarantees assume keys land uniformly. We use splitmix64 for now.

### What's not here yet

Counters are capped at their max value now, so technically the lower bound on the estimate is min(actual count, UINT32_MAX). Merging only works on sketches of the same dimensions. For strings we hash the chars first, then use that number as our key.
We also try 8 streams of varying lengths and compare the merged tables/registers with the ones from the whole stream. The reported mean error is empirical, not a check of the theoretical probability bound.
