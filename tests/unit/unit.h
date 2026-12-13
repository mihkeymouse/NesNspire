/* tests/unit: one small program a test file, run by tests/unit/run.sh.
 *
 * A test file is tests/unit/NAME_test.c or NAME_test.cpp. Its first lines may say what it is built with:
 *     // unit-sources: src/ndless/pacer.c src/...     (compiled and linked with it; the file may also #include
 *                                                     a source to reach its static functions)
 *     // unit-flags: -Isrc/ndless -DSOMETHING ...     (added to the compiler's line; -lz and the like too)
 *     // unit-plain-sources: src/InfoNES_Mapper.cpp    (C++ sources compiled without the sanitizers and with
 *                                                     -fno-toplevel-reorder: the mapper's variables, which
 *                                                     a state file keeps as one block between two marks)
 * It calls CHECK() for every fact and ends main with `return unit_done();`. run.sh builds each with the address
 * and undefined-behaviour sanitizers, runs it from the repository's root, and fails if any fails. A test needs no
 * game file: what it reads, it makes. */
#ifndef TESTS_UNIT_H
#define TESTS_UNIT_H

#include <stdio.h>
#include <string.h>

static int unit_checks, unit_failed;

#define CHECK(cond) \
  do { \
    ++unit_checks; \
    if (!(cond)) { \
      ++unit_failed; \
      fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
    } \
  } while (0)

/* The same with the two numbers printed when they differ. */
#define CHECK_EQ(a, b) \
  do { \
    long long unit_a = (long long)(a), unit_b = (long long)(b); \
    ++unit_checks; \
    if (unit_a != unit_b) { \
      ++unit_failed; \
      fprintf(stderr, "%s:%d: %s is %lld, %s is %lld\n", __FILE__, __LINE__, #a, unit_a, #b, unit_b); \
    } \
  } while (0)

#define CHECK_STR(a, b) \
  do { \
    const char *unit_a = (a), *unit_b = (b); \
    ++unit_checks; \
    if (!unit_a || !unit_b || strcmp(unit_a, unit_b) != 0) { \
      ++unit_failed; \
      fprintf(stderr, "%s:%d: %s is \"%s\", not \"%s\"\n", __FILE__, __LINE__, #a, unit_a ? unit_a : "(null)", \
              unit_b ? unit_b : "(null)"); \
    } \
  } while (0)

static int unit_done(void) {
  if (unit_failed)
    fprintf(stderr, "%d of %d checks failed\n", unit_failed, unit_checks);
  else
    printf("%d checks\n", unit_checks);
  return unit_failed ? 1 : 0;
}

#endif
