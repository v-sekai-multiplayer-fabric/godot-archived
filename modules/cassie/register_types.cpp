#include "register_types.h"

#include "core/object/class_db.h"

#include "cassie_path_3d.h"
#include "cassie_surface.h"
#include "cassie_triangulator.h"
#include "intrinsic_triangulation.h"
#include "polygon_triangulation_godot.h"
#include "polygon_triangulation.h"

void initialize_cassie_module(ModuleInitializationLevel p_level) {
	ClassDB::register_class<PolygonTriangulation>();
	ClassDB::register_class<PolygonTriangulationGodot>();
	ClassDB::register_class<CassiePath3D>();
	ClassDB::register_class<IntrinsicTriangulation>();
	ClassDB::register_class<CassieSurface>();
	ClassDB::register_class<CassieTriangulator>();
}

void uninitialize_cassie_module(ModuleInitializationLevel p_level) {
}
