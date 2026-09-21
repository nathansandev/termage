/* Shared cgo preamble for the termage Go package.
 * Included once per Go file that imports "C"; #cgo directives live only in
 * termage.go (package-wide).
 */
#include <stdint.h>
#include <stdlib.h>
#include "termage.h"

extern int termageGoWrite(uintptr_t user_handle, void *data, size_t size);

/* Cast Handle values in C so Go checkptr does not see uintptr→pointer. */
static void *termage_handle_to_ptr(uintptr_t h)
{
	return (void *)h;
}

static uintptr_t termage_ptr_to_handle(void *p)
{
	return (uintptr_t)p;
}

static int termage_cgo_write(void *user_data, const void *data, size_t size)
{
	return termageGoWrite(termage_ptr_to_handle(user_data), (void *)data, size);
}

static termage_write_fn termage_cgo_write_fn(void)
{
	return termage_cgo_write;
}
