def can_build(env, platform):
    return True

def configure(env):
    pass

def get_doc_classes():
    return [
        "CassiePath3D",
        "CassieSurface",
        "CassieTriangulator",
        "IntrinsicTriangulation",
        "PolygonTriangulation",
        "PolygonTriangulationGodot",
    ]

def get_doc_path():
    return "doc_classes"
