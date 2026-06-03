/**************************************************************************/
/*  xr_grid_gpu_trail_3d.cpp                                               */
/**************************************************************************/

#include "xr_grid_gpu_trail_3d.h"

#include "core/object/class_db.h"
#include "scene/resources/mesh.h"

void XrGridGPUTrail3D::_refresh_flags() {
	flags = FLAG_NONE;
	if (vertical_texture) {
		flags |= FLAG_VERTICAL_TEXTURE;
	}
	if (use_red_as_alpha) {
		flags |= FLAG_USE_RED_AS_ALPHA;
	}
	if (billboard) {
		flags |= FLAG_BILLBOARD;
	}
	if (dewiggle) {
		flags |= FLAG_DEWIGGLE;
	}
	if (snap_to_transform) {
		flags |= FLAG_SNAP_TO_TRANSFORM;
	}
	if (clip_overlaps) {
		flags |= FLAG_CLIP_OVERLAPS;
	}
	_refresh_draw_pass_param("flags", flags);
}

void XrGridGPUTrail3D::_refresh_draw_pass_param(const String &p_name, const Variant &p_value) {
	Ref<Mesh> dp = get_draw_pass_mesh(0);
	if (dp.is_null()) {
		return;
	}
	Ref<Material> mat = dp->surface_get_material(0);
	if (mat.is_null()) {
		return;
	}
	Ref<ShaderMaterial> sm = mat;
	if (sm.is_valid()) {
		sm->set_shader_parameter(p_name, p_value);
	}
}

void XrGridGPUTrail3D::set_trail_length(int p_v) {
	length = MAX(1, p_v);
	set_amount(length);
	set_lifetime(double(length));
	restart();
}

void XrGridGPUTrail3D::set_texture(const Ref<Texture2D> &p_t) {
	texture = p_t;
	_refresh_draw_pass_param("tex", texture);
}

void XrGridGPUTrail3D::set_color_ramp(const Ref<GradientTexture1D> &p_t) {
	color_ramp = p_t;
	_refresh_draw_pass_param("color_ramp", color_ramp);
}

void XrGridGPUTrail3D::set_curve(const Ref<CurveTexture> &p_t) {
	curve = p_t;
	_refresh_draw_pass_param("curve", curve);
}

void XrGridGPUTrail3D::set_vertical_texture(bool p_v) { vertical_texture = p_v; _refresh_flags(); }
void XrGridGPUTrail3D::set_use_red_as_alpha(bool p_v) { use_red_as_alpha = p_v; _refresh_flags(); }
void XrGridGPUTrail3D::set_billboard(bool p_v) { billboard = p_v; _refresh_flags(); }
void XrGridGPUTrail3D::set_dewiggle(bool p_v) { dewiggle = p_v; _refresh_flags(); }
void XrGridGPUTrail3D::set_clip_overlaps(bool p_v) { clip_overlaps = p_v; _refresh_flags(); }
void XrGridGPUTrail3D::set_snap_to_transform(bool p_v) { snap_to_transform = p_v; _refresh_flags(); }

void XrGridGPUTrail3D::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_READY:
			set_amount(length);
			set_lifetime(double(length));
			set_explosiveness_ratio(1.0);
			set_fixed_fps(0);
			old_pos = get_global_position();
			billboard_transform = get_global_transform();
			set_process(true);
			break;
		case NOTIFICATION_PROCESS:
			if (snap_to_transform) {
				_refresh_draw_pass_param("emmission_transform", get_global_transform());
			}
			old_pos = get_global_position();
			break;
		default:
			break;
	}
}

void XrGridGPUTrail3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_trail_length", "v"), &XrGridGPUTrail3D::set_trail_length);
	ClassDB::bind_method(D_METHOD("get_trail_length"), &XrGridGPUTrail3D::get_trail_length);
	ClassDB::bind_method(D_METHOD("set_texture", "t"), &XrGridGPUTrail3D::set_texture);
	ClassDB::bind_method(D_METHOD("get_texture"), &XrGridGPUTrail3D::get_texture);
	ClassDB::bind_method(D_METHOD("set_color_ramp", "t"), &XrGridGPUTrail3D::set_color_ramp);
	ClassDB::bind_method(D_METHOD("get_color_ramp"), &XrGridGPUTrail3D::get_color_ramp);
	ClassDB::bind_method(D_METHOD("set_curve", "t"), &XrGridGPUTrail3D::set_curve);
	ClassDB::bind_method(D_METHOD("get_curve"), &XrGridGPUTrail3D::get_curve);
	ClassDB::bind_method(D_METHOD("set_vertical_texture", "v"), &XrGridGPUTrail3D::set_vertical_texture);
	ClassDB::bind_method(D_METHOD("get_vertical_texture"), &XrGridGPUTrail3D::get_vertical_texture);
	ClassDB::bind_method(D_METHOD("set_use_red_as_alpha", "v"), &XrGridGPUTrail3D::set_use_red_as_alpha);
	ClassDB::bind_method(D_METHOD("get_use_red_as_alpha"), &XrGridGPUTrail3D::get_use_red_as_alpha);
	ClassDB::bind_method(D_METHOD("set_billboard", "v"), &XrGridGPUTrail3D::set_billboard);
	ClassDB::bind_method(D_METHOD("get_billboard"), &XrGridGPUTrail3D::get_billboard);
	ClassDB::bind_method(D_METHOD("set_dewiggle", "v"), &XrGridGPUTrail3D::set_dewiggle);
	ClassDB::bind_method(D_METHOD("get_dewiggle"), &XrGridGPUTrail3D::get_dewiggle);
	ClassDB::bind_method(D_METHOD("set_clip_overlaps", "v"), &XrGridGPUTrail3D::set_clip_overlaps);
	ClassDB::bind_method(D_METHOD("get_clip_overlaps"), &XrGridGPUTrail3D::get_clip_overlaps);
	ClassDB::bind_method(D_METHOD("set_snap_to_transform", "v"), &XrGridGPUTrail3D::set_snap_to_transform);
	ClassDB::bind_method(D_METHOD("get_snap_to_transform"), &XrGridGPUTrail3D::get_snap_to_transform);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "trail_length"),
			"set_trail_length", "get_trail_length");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "texture",
						 PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"),
			"set_texture", "get_texture");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "color_ramp",
						 PROPERTY_HINT_RESOURCE_TYPE, "GradientTexture1D"),
			"set_color_ramp", "get_color_ramp");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "curve",
						 PROPERTY_HINT_RESOURCE_TYPE, "CurveTexture"),
			"set_curve", "get_curve");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "vertical_texture"),
			"set_vertical_texture", "get_vertical_texture");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_red_as_alpha"),
			"set_use_red_as_alpha", "get_use_red_as_alpha");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "billboard"),
			"set_billboard", "get_billboard");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "dewiggle"),
			"set_dewiggle", "get_dewiggle");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "clip_overlaps"),
			"set_clip_overlaps", "get_clip_overlaps");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "snap_to_transform"),
			"set_snap_to_transform", "get_snap_to_transform");

	ClassDB::bind_method(D_METHOD("get_flags"), &XrGridGPUTrail3D::get_flags);

	BIND_BITFIELD_FLAG(FLAG_VERTICAL_TEXTURE);
	BIND_BITFIELD_FLAG(FLAG_USE_RED_AS_ALPHA);
	BIND_BITFIELD_FLAG(FLAG_BILLBOARD);
	BIND_BITFIELD_FLAG(FLAG_DEWIGGLE);
	BIND_BITFIELD_FLAG(FLAG_SNAP_TO_TRANSFORM);
	BIND_BITFIELD_FLAG(FLAG_CLIP_OVERLAPS);
}
