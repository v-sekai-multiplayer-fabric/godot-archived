def can_build(env, platform):
    return True


def configure(env):
    pass


def get_doc_classes():
    return [
        # Stroke transport
        "XrGridStrokeChannel",
        # Utilities
        "XrGridBoolTimer",
        "XrGridSwingTwistCodec",
        "XrGridEntityPacket",
        "XrGridVskVersion",
        # Fabric networking
        "XrGridFabricManager",
        "XrGridFabricTransformSync",
        "XrGridOrientationOrb",
        "XrGridRemotePlayer",
        "XrGridRemotePlayerManager",
        "XrGridZoneServer",
        "XrGridZoneSceneTree",
        # VR input
        "XrGridWorldGrab",
        "XrGridXROrigin",
        "XrGridHand",
        "XrGridXrPinch",
        "XrGridFlatscreenController",
        # Rendering
        "XrGridSimpleSketch",
        "XrGridSketchTool",
        "XrGridStrokes",
        "XrGridFollowTest",
        "XrGridBaseProceduralGrid3D",
        "XrGridProceduralGrid3D",
        "XrGridGPUTrail3D",
        # Avatar
        "XrGridCapsulePersona",
    ]


def get_doc_path():
    return "doc_classes"
