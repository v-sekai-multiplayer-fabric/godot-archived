/**************************************************************************/
/*  xr_grid_capsule_persona.cpp                                            */
/**************************************************************************/

#include "xr_grid_capsule_persona.h"

#include "core/object/class_db.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/material.h"

void XrGridCapsulePersona::_rebuild() {
	Ref<CapsuleMesh> capsule;
	capsule.instantiate();
	capsule->set_height(height);
	capsule->set_radius(radius);
	set_mesh(capsule);

	Ref<StandardMaterial3D> mat;
	mat.instantiate();
	mat->set_albedo(body_color);
	mat->set_shading_mode(BaseMaterial3D::SHADING_MODE_PER_PIXEL);
	set_material_override(mat);
}

void XrGridCapsulePersona::set_height(double p_v) {
	height = MAX(0.1, p_v);
	_rebuild();
}

void XrGridCapsulePersona::set_radius(double p_v) {
	radius = MAX(0.01, p_v);
	_rebuild();
}

void XrGridCapsulePersona::set_body_color(const Color &p_c) {
	body_color = p_c;
	Ref<StandardMaterial3D> mat = get_material_override();
	if (mat.is_valid()) {
		mat->set_albedo(body_color);
	} else {
		_rebuild();
	}
}

void XrGridCapsulePersona::_notification(int p_what) {
	if (p_what == NOTIFICATION_READY) {
		if (get_mesh().is_null()) {
			_rebuild();
		}
	}
}

void XrGridCapsulePersona::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_height", "v"), &XrGridCapsulePersona::set_height);
	ClassDB::bind_method(D_METHOD("get_height"), &XrGridCapsulePersona::get_height);
	ClassDB::bind_method(D_METHOD("set_radius", "v"), &XrGridCapsulePersona::set_radius);
	ClassDB::bind_method(D_METHOD("get_radius"), &XrGridCapsulePersona::get_radius);
	ClassDB::bind_method(D_METHOD("set_body_color", "c"),
			&XrGridCapsulePersona::set_body_color);
	ClassDB::bind_method(D_METHOD("get_body_color"),
			&XrGridCapsulePersona::get_body_color);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "height"),
			"set_height", "get_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "radius"),
			"set_radius", "get_radius");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "body_color"),
			"set_body_color", "get_body_color");
}
