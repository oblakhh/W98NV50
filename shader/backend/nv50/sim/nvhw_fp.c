/* SPDX-License-Identifier: MIT */
/* Builds the verbatim envytools model nvhw/fp.c (see nvhw/SOURCE) into
 * the test simulator. The copy is kept unmodified; warnings the project's
 * stricter flags raise in it are silenced here instead. */
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "nvhw/fp.c"
