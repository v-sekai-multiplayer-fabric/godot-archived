#include "register_types.h"

#include "core/object/class_db.h"

#include "src/xr_grid_stroke_channel.h"

void initialize_xr_grid_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	ClassDB::register_class<XrGridStrokeChannel>();
}

void uninitialize_xr_grid_module(ModuleInitializationLevel p_level) {
}
