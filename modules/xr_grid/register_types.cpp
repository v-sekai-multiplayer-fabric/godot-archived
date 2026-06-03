#include "register_types.h"

#include "core/object/class_db.h"

#include "src/xr_grid_base_procedural_grid_3d.h"
#include "src/xr_grid_bool_timer.h"
#include "src/xr_grid_capsule_persona.h"
#include "src/xr_grid_entity_packet.h"
#include "src/xr_grid_fabric_manager.h"
#include "src/xr_grid_fabric_transform_sync.h"
#include "src/xr_grid_flatscreen_controller.h"
#include "src/xr_grid_follow_test.h"
#include "src/xr_grid_gpu_trail_3d.h"
#include "src/xr_grid_hand.h"
#include "src/xr_grid_orientation_orb.h"
#include "src/xr_grid_procedural_grid_3d.h"
#include "src/xr_grid_remote_player.h"
#include "src/xr_grid_remote_player_manager.h"
#include "src/xr_grid_simple_sketch.h"
#include "src/xr_grid_sketch_tool.h"
#include "src/xr_grid_stroke_channel.h"
#include "src/xr_grid_strokes.h"
#include "src/xr_grid_swing_twist_codec.h"
#include "src/xr_grid_vsk_version.h"
#include "src/xr_grid_world_grab.h"
#include "src/xr_grid_xr_origin.h"
#include "src/xr_grid_xr_pinch.h"
#include "src/xr_grid_zone_scene_tree.h"
#include "src/xr_grid_zone_server.h"

void initialize_xr_grid_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	ClassDB::register_class<XrGridStrokeChannel>();
	ClassDB::register_class<XrGridBoolTimer>();
	ClassDB::register_class<XrGridSwingTwistCodec>();
	ClassDB::register_class<XrGridEntityPacket>();
	ClassDB::register_class<XrGridVskVersion>();
	ClassDB::register_class<XrGridFabricManager>();
	ClassDB::register_class<XrGridFabricTransformSync>();
	ClassDB::register_class<XrGridOrientationOrb>();
	ClassDB::register_class<XrGridRemotePlayer>();
	ClassDB::register_class<XrGridRemotePlayerManager>();
	ClassDB::register_class<XrGridZoneServer>();
	ClassDB::register_class<XrGridZoneSceneTree>();
	ClassDB::register_class<XrGridWorldGrab>();
	ClassDB::register_class<XrGridXROrigin>();
	ClassDB::register_class<XrGridHand>();
	ClassDB::register_class<XrGridXrPinch>();
	ClassDB::register_class<XrGridFlatscreenController>();
	ClassDB::register_class<XrGridSimpleSketch>();
	ClassDB::register_class<XrGridSketchTool>();
	ClassDB::register_class<XrGridStrokes>();
	ClassDB::register_class<XrGridFollowTest>();
	ClassDB::register_class<XrGridBaseProceduralGrid3D>();
	ClassDB::register_class<XrGridProceduralGrid3D>();
	ClassDB::register_class<XrGridGPUTrail3D>();
	ClassDB::register_class<XrGridCapsulePersona>();
}

void uninitialize_xr_grid_module(ModuleInitializationLevel p_level) {
}
