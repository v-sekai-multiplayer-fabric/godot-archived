#include "register_types.h"

#include "core/object/class_db.h"

#include "src/xr_grid_bool_timer.h"
#include "src/xr_grid_entity_packet.h"
#include "src/xr_grid_stroke_channel.h"
#include "src/xr_grid_swing_twist_codec.h"
#include "src/xr_grid_vsk_version.h"

void initialize_xr_grid_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	ClassDB::register_class<XrGridStrokeChannel>();
	ClassDB::register_class<XrGridBoolTimer>();
	ClassDB::register_class<XrGridSwingTwistCodec>();
	ClassDB::register_class<XrGridEntityPacket>();
	ClassDB::register_class<XrGridVskVersion>();
}

void uninitialize_xr_grid_module(ModuleInitializationLevel p_level) {
}
