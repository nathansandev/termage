/* Shared cgo declarations for the termage Go package. */
#include <stdint.h>
#include <stdlib.h>
#include "termage.h"

extern int termageGoWrite(uintptr_t user_handle, void *data, size_t size);
extern void termageGoReleaseFrameRef(uintptr_t user_handle);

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

static termage_status termage_cgo_push_frame_copy(
	termage_animation *animation, const uint8_t *pixels, uint32_t width,
	uint32_t height, uint32_t stride, termage_pixel_format format,
	uint64_t pts_ns, uint64_t duration_ns)
{
	termage_frame_view view = TERMAGE_FRAME_VIEW_INIT;

	view.planes[0] = pixels;
	view.strides[0] = (ptrdiff_t)stride;
	view.width = width;
	view.height = height;
	view.plane_count = 1U;
	view.format = format;
	view.pts_ns = pts_ns;
	view.duration_ns = duration_ns;

	return termage_animation_push_frame_copy(animation, &view, pts_ns,
	                                         duration_ns);
}

static void termage_cgo_release_frame_ref(void *user_data)
{
	termageGoReleaseFrameRef(termage_ptr_to_handle(user_data));
}

static termage_status termage_cgo_push_frame_ref(
	termage_animation *animation, const uint8_t *pixels, uint32_t width,
	uint32_t height, uint32_t stride, termage_pixel_format format,
	uint64_t pts_ns, uint64_t duration_ns, void *user_data)
{
	termage_frame_ref ref = TERMAGE_FRAME_REF_INIT;

	ref.struct_size = (uint32_t)sizeof(termage_frame_ref);
	ref.version = TERMAGE_FRAME_REF_VERSION;
	ref.view.struct_size = (uint32_t)sizeof(termage_frame_view);
	ref.view.version = TERMAGE_FRAME_VIEW_VERSION;
	ref.view.planes[0] = pixels;
	ref.view.strides[0] = (ptrdiff_t)stride;
	ref.view.width = width;
	ref.view.height = height;
	ref.view.plane_count = 1U;
	ref.view.format = format;
	ref.view.pts_ns = pts_ns;
	ref.view.duration_ns = duration_ns;
	ref.release = termage_cgo_release_frame_ref;
	ref.release_userdata = user_data;

	return termage_animation_push_frame_ref(animation, &ref);
}
