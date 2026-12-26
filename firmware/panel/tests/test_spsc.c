#include <pthread.h>
#include <sched.h>

#include "spsc.h"
#include "test.h"

#define ITEMS 2000000u

typedef struct {
    uint32_t n, twice, inverse, more[14]; /* 68 bytes, like a link message */
} item;

static spsc q;
static item store[8];

static item make(uint32_t n)
{
    item i = {.n = n, .twice = 2 * n, .inverse = ~n};
    for (int k = 0; k < 14; k++) {
        i.more[k] = n * (uint32_t)(k + 3);
    }
    return i;
}

static bool right(const item *i, uint32_t n)
{
    bool good = i->n == n && i->twice == 2 * n && i->inverse == ~n;
    for (int k = 0; k < 14; k++) {
        good = good && i->more[k] == n * (uint32_t)(k + 3);
    }
    return good;
}

static void test_full_and_empty(void)
{
    item i;
    spsc_init(&q, store, 8, sizeof store[0]);
    for (uint32_t round = 0; round < 100; round++) {
        CHECK(!spsc_take(&q, &i));
        for (uint32_t n = 0; n < 8; n++) {
            i = make(n + round);
            CHECK(spsc_put(&q, &i));
        }
        i = make(99);
        CHECK(!spsc_put(&q, &i));
        for (uint32_t n = 0; n < 8; n++) {
            CHECK(spsc_take(&q, &i));
            CHECK(right(&i, n + round));
        }
    }
}

static void test_counters_roll_over(void)
{
    item i;
    spsc_init(&q, store, 8, sizeof store[0]);
    atomic_store(&q.head, 0xFFFFFFFDu);
    atomic_store(&q.tail, 0xFFFFFFFDu);
    for (uint32_t n = 0; n < 8; n++) {
        i = make(n);
        CHECK(spsc_put(&q, &i));
    }
    CHECK(!spsc_put(&q, &i));
    for (uint32_t n = 0; n < 8; n++) {
        CHECK(spsc_take(&q, &i));
        CHECK(right(&i, n));
    }
    CHECK(!spsc_take(&q, &i));
}

static void *writer(void *unused)
{
    for (uint32_t n = 0; n < ITEMS;) {
        item i = make(n);
        if (spsc_put(&q, &i)) {
            n++;
        } else {
            sched_yield();
        }
    }
    return unused;
}

/* Two threads on two cores of the PC: every item arrives once, whole and in
 * order. A PC orders memory more strictly than the RP2350, so this shows the
 * logic; the acquire and release in spsc.h are what the RP2350 needs. */
static void test_two_threads(void)
{
    pthread_t t;
    spsc_init(&q, store, 8, sizeof store[0]);
    CHECK(pthread_create(&t, NULL, writer, NULL) == 0);
    unsigned wrong = 0;
    for (uint32_t n = 0; n < ITEMS;) {
        item i;
        if (spsc_take(&q, &i)) {
            wrong += !right(&i, n);
            n++;
        } else {
            sched_yield();
        }
    }
    pthread_join(t, NULL);
    CHECK_EQ_I64(wrong, 0);
}

int main(void)
{
    test_full_and_empty();
    test_counters_roll_over();
    test_two_threads();
    return TEST_RESULT();
}
