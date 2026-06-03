/**************************************************************************/
/*  xr_grid_hand.cpp                                                       */
/**************************************************************************/

#include "xr_grid_hand.h"

#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/object/class_db.h"
#include "scene/resources/mesh.h"

void XrGridHand::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_READY:
			set_process(true);
			break;
		case NOTIFICATION_PROCESS: {
			Node *st_node = sketch_tool_path.is_empty()
					? get_node_or_null(NodePath("SketchTool"))
					: get_node_or_null(sketch_tool_path);
			if (st_node == nullptr) {
				return;
			}
			const double trigger = get_float("trigger");
			const bool active = trigger > 0.05;
			if (st_node->has_method("set_active")) {
				st_node->call("set_active", active);
			} else {
				st_node->set("active", active);
			}
			if (active) {
				const double pressure = trigger * max_pressure_size;
				if (st_node->has_method("set_pressure")) {
					st_node->call("set_pressure", pressure);
				} else {
					st_node->set("pressure", pressure);
				}
			}
		} break;
		default:
			break;
	}
}

void XrGridHand::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_sketch_tool_path", "path"),
			&XrGridHand::set_sketch_tool_path);
	ClassDB::bind_method(D_METHOD("get_sketch_tool_path"),
			&XrGridHand::get_sketch_tool_path);
	ClassDB::bind_method(D_METHOD("set_save_path", "p"),
			&XrGridHand::set_save_path);
	ClassDB::bind_method(D_METHOD("get_save_path"),
			&XrGridHand::get_save_path);
	ClassDB::bind_method(D_METHOD("set_max_pressure_size", "v"),
			&XrGridHand::set_max_pressure_size);
	ClassDB::bind_method(D_METHOD("get_max_pressure_size"),
			&XrGridHand::get_max_pressure_size);

	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "sketch_tool_path"),
			"set_sketch_tool_path", "get_sketch_tool_path");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "save_path"),
			"set_save_path", "get_save_path");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_pressure_size"),
			"set_max_pressure_size", "get_max_pressure_size");
}
