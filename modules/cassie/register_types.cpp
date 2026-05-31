#include "register_types.h"

#include "core/object/class_db.h"

#include "cassie_beautifier.h"
#include "cassie_beautifier_params.h"
#include "cassie_path_3d.h"
#include "cassie_surface.h"
#include "cassie_triangulator.h"
#include "constraints/cassie_constraint.h"
#include "constraints/cassie_intersection_constraint.h"
#include "constraints/cassie_mirror_plane_constraint.h"
#include "constraints/cassie_surface_constraint.h"
#include "intrinsic_triangulation.h"
#include "polygon_triangulation_godot.h"
#include "polygon_triangulation.h"
#include "sketch/cassie_curvenet.h"
#include "sketch/cassie_curvenet_extractor.h"
#include "sketch/cassie_curvenet_knot.h"
#include "sketch/cassie_final_stroke.h"
#include "sketch/cassie_input_stroke.h"
#include "sketch/cassie_profile_mover.h"
#include "sketch/cassie_surface_patch.h"
#include "solver/cassie_constraint_solver.h"

void initialize_cassie_module(ModuleInitializationLevel p_level) {
	ClassDB::register_class<PolygonTriangulation>();
	ClassDB::register_class<PolygonTriangulationGodot>();
	ClassDB::register_class<CassiePath3D>();
	ClassDB::register_class<IntrinsicTriangulation>();
	ClassDB::register_class<CassieSurface>();
	ClassDB::register_class<CassieTriangulator>();
	ClassDB::register_class<CassieInputStroke>();
	ClassDB::register_class<CassieConstraint>();
	ClassDB::register_class<CassieIntersectionConstraint>();
	ClassDB::register_class<CassieMirrorPlaneConstraint>();
	ClassDB::register_class<CassieSurfaceConstraint>();
	ClassDB::register_class<CassieFinalStroke>();
	ClassDB::register_class<CassieSurfacePatch>();
	ClassDB::register_class<CassieCurvenetKnot>();
	ClassDB::register_class<CassieCurvenet>();
	ClassDB::register_class<CassieCurvenetExtractor>();
	ClassDB::register_class<CassieProfileMover>();
	ClassDB::register_class<CassieSolverParams>();
	ClassDB::register_class<CassieConstraintSolver>();
	ClassDB::register_class<CassieBeautifierParams>();
	ClassDB::register_class<CassieSketchContext>();
	ClassDB::register_class<CassieBeautifier>();
}

void uninitialize_cassie_module(ModuleInitializationLevel p_level) {
}
