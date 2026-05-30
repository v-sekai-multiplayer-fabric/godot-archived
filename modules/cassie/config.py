def can_build(env, platform):
    return True

def configure(env):
    pass

def get_doc_classes():
    return [
        "CassieConstraint",
        "CassieFinalStroke",
        "CassieInputStroke",
        "CassieIntersectionConstraint",
        "CassieMirrorPlaneConstraint",
        "CassiePath3D",
        "CassieSurface",
        "CassieSurfaceConstraint",
        "CassieTriangulator",
        "IntrinsicTriangulation",
        "PolygonTriangulation",
        "PolygonTriangulationGodot",
    ]

def get_doc_path():
    return "doc_classes"
