#include <drm_fourcc.h>
#include <math.h>
#include <stdlib.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/util/addon.h>
#include "sway/tilewin.h"
#include "sway/tree/view.h"

struct tw_cairo_buffer {
	struct wlr_buffer base;
	cairo_surface_t *surface;
};

static void buffer_destroy(struct wlr_buffer *wlr_buffer) {
	struct tw_cairo_buffer *buffer = wl_container_of(wlr_buffer, buffer, base);
	cairo_surface_destroy(buffer->surface);
	free(buffer);
}

static bool buffer_begin_data_ptr_access(struct wlr_buffer *wlr_buffer,
		uint32_t flags, void **data, uint32_t *format, size_t *stride) {
	struct tw_cairo_buffer *buffer = wl_container_of(wlr_buffer, buffer, base);
	*data = cairo_image_surface_get_data(buffer->surface);
	*stride = cairo_image_surface_get_stride(buffer->surface);
	*format = DRM_FORMAT_ARGB8888;
	return true;
}

static void buffer_end_data_ptr_access(struct wlr_buffer *wlr_buffer) {
	// nothing to do, the data stays mapped
}

static const struct wlr_buffer_impl buffer_impl = {
	.destroy = buffer_destroy,
	.begin_data_ptr_access = buffer_begin_data_ptr_access,
	.end_data_ptr_access = buffer_end_data_ptr_access,
};

struct wlr_buffer *tw_buffer_from_surface(cairo_surface_t *surface) {
	cairo_surface_flush(surface);
	struct tw_cairo_buffer *buffer = calloc(1, sizeof(*buffer));
	if (!buffer) {
		cairo_surface_destroy(surface);
		return NULL;
	}
	wlr_buffer_init(&buffer->base, &buffer_impl,
		cairo_image_surface_get_width(surface),
		cairo_image_surface_get_height(surface));
	buffer->surface = surface;
	return &buffer->base;
}

/* ---------- buffers kept while they are shown ---------- */

struct kept_buffer {
	struct wlr_addon addon; // on the scene node, gone with it
	struct wlr_buffer *buffer;
};

static void kept_destroy(struct wlr_addon *addon) {
	struct kept_buffer *kept = wl_container_of(addon, kept, addon);
	wlr_addon_finish(&kept->addon);
	if (kept->buffer) {
		wlr_buffer_unlock(kept->buffer);
	}
	free(kept);
}

static const struct wlr_addon_interface kept_impl = {
	.name = "tw_kept_buffer",
	.destroy = kept_destroy,
};

void tw_scene_buffer_show(struct wlr_scene_buffer *node, struct wlr_buffer *buffer) {
	struct wlr_addon *addon = wlr_addon_find(&node->node.addons, NULL, &kept_impl);
	struct kept_buffer *kept = addon ? wl_container_of(addon, kept, addon) : NULL;
	if (!kept && buffer) {
		kept = calloc(1, sizeof(*kept));
		if (kept) {
			wlr_addon_init(&kept->addon, &node->node.addons, NULL, &kept_impl);
		}
	}
	// the new one locked before the old one is let go of: they may be the same
	struct wlr_buffer *old = kept ? kept->buffer : NULL;
	if (kept) {
		kept->buffer = buffer ? wlr_buffer_lock(buffer) : NULL;
	}
	wlr_scene_buffer_set_buffer(node, buffer);
	if (old) {
		wlr_buffer_unlock(old);
	}
}

void tw_scene_buffer_set_surface(struct wlr_scene_buffer *node,
		cairo_surface_t *surface, int width, int height) {
	if (!surface) {
		tw_scene_buffer_show(node, NULL);
		return;
	}
	struct wlr_buffer *buffer = tw_buffer_from_surface(surface);
	if (!buffer) {
		tw_scene_buffer_show(node, NULL);
		return;
	}
	tw_scene_buffer_show(node, buffer);
	wlr_scene_buffer_set_dest_size(node, width, height);
	wlr_buffer_drop(buffer);
}

/* ---------- copies of the buffers of a window ---------- */

struct snapshot {
	struct wlr_scene_tree *parent;
	double scale_x, scale_y;
	double x, y; // offset of the copied tree
	const struct wlr_box *clip; // in the parent's coordinates, or NULL
};

static void snapshot_buffer(struct wlr_scene_buffer *buffer, int sx, int sy, void *data) {
	struct snapshot *s = data;
	if (!buffer->buffer) {
		return;
	}
	int w = buffer->dst_width > 0 ? buffer->dst_width : buffer->buffer->width;
	int h = buffer->dst_height > 0 ? buffer->dst_height : buffer->buffer->height;
	struct wlr_scene_buffer *copy = wlr_scene_buffer_create(s->parent, NULL);
	if (!copy) {
		return;
	}
	double dx = round(s->x + sx * s->scale_x), dy = round(s->y + sy * s->scale_y);
	double dw = fmax(1, round(w * s->scale_x)), dh = fmax(1, round(h * s->scale_y));
	struct wlr_fbox src = buffer->src_box;
	if (wlr_fbox_empty(&src)) {
		src = (struct wlr_fbox){ 0, 0, buffer->buffer->width, buffer->buffer->height };
	}
	if (s->clip) {
		// only what is inside: the part of the source that lands there
		double x0 = fmax(dx, s->clip->x), y0 = fmax(dy, s->clip->y);
		double x1 = fmin(dx + dw, s->clip->x + s->clip->width);
		double y1 = fmin(dy + dh, s->clip->y + s->clip->height);
		if (x1 - x0 < 1 || y1 - y0 < 1) {
			wlr_scene_node_destroy(&copy->node);
			return;
		}
		if (buffer->transform == WL_OUTPUT_TRANSFORM_NORMAL &&
				(x0 != dx || y0 != dy || x1 != dx + dw || y1 != dy + dh)) {
			double fx = src.width / dw, fy = src.height / dh;
			src = (struct wlr_fbox){ src.x + (x0 - dx) * fx, src.y + (y0 - dy) * fy,
				(x1 - x0) * fx, (y1 - y0) * fy };
			dx = x0;
			dy = y0;
			dw = x1 - x0;
			dh = y1 - y0;
		}
	}
	wlr_scene_buffer_set_dest_size(copy, dw, dh);
	wlr_scene_buffer_set_opacity(copy, buffer->opacity);
	wlr_scene_buffer_set_filter_mode(copy, WLR_SCALE_FILTER_BILINEAR);
	wlr_scene_buffer_set_transfer_function(copy, buffer->transfer_function);
	wlr_scene_buffer_set_primaries(copy, buffer->primaries);
	wlr_scene_buffer_set_source_box(copy, &src);
	wlr_scene_buffer_set_transform(copy, buffer->transform);
	wlr_scene_node_set_position(&copy->node, dx, dy);
	wlr_scene_buffer_set_buffer(copy, buffer->buffer);
}

void tw_snapshot_view(struct wlr_scene_tree *parent, struct sway_view *view,
		double scale_x, double scale_y, double x, double y) {
	struct wlr_scene_tree *source = view->saved_surface_tree ?
		view->saved_surface_tree : view->content_tree;
	if (!source) {
		return;
	}
	struct snapshot s = { parent, scale_x, scale_y, x, y, NULL };
	// the source tree's own offset is included by the iterator
	wlr_scene_node_for_each_buffer(&source->node, snapshot_buffer, &s);
}

void tw_snapshot_tree(struct wlr_scene_tree *parent, struct wlr_scene_node *source,
		double scale, double x, double y) {
	struct snapshot s = { parent, scale, scale, x, y, NULL };
	wlr_scene_node_for_each_buffer(source, snapshot_buffer, &s);
}

void tw_snapshot_view_clipped(struct wlr_scene_tree *parent, struct sway_view *view,
		double scale, double x, double y, const struct wlr_box *clip) {
	struct wlr_scene_tree *source = view->saved_surface_tree ?
		view->saved_surface_tree : view->content_tree;
	if (!source) {
		return;
	}
	struct snapshot s = { parent, scale, scale, x, y, clip };
	wlr_scene_node_for_each_buffer(&source->node, snapshot_buffer, &s);
}

void tw_snapshot_tree_clipped(struct wlr_scene_tree *parent, struct wlr_scene_node *source,
		double scale, double x, double y, const struct wlr_box *clip) {
	struct snapshot s = { parent, scale, scale, x, y, clip };
	wlr_scene_node_for_each_buffer(source, snapshot_buffer, &s);
}
